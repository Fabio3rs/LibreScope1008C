// OscilloscopeController: Replay of recordings (LSREC, session manifests, AMR, Scope CSV/DRC) and replay exports.
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/dsp/measurements.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <QSignalBlocker>
#include <QFutureWatcher>
#include <QPromise>
#include <QUrl>
#include <QtConcurrentRun>
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/storage/scope_csv.hpp"
#include <QJsonDocument>
#include <QJsonArray>
#include "hantek/service/socket_name.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/service/ipc_limits.hpp"
#include "hantek/protocol/packets.hpp"
#include <QLocale>
#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include "hantek/storage/scope_set.hpp"
#include <cmath>
#include <filesystem>
#include <tuple>
#include "hantek/core/amr_parser.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/automotive/catalog.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"

#include "hantek/presentation/replay_frames.hpp"

namespace hantek::presentation {

bool OscilloscopeController::loadScopeCsvFile(const QString& path) {
    const QUrl url(path);
    const auto local = url.isLocalFile() ? url.toLocalFile() : path;
    auto capture = storage::read_scope_csv(QFileInfo(local).filesystemFilePath());
    if (!capture) {
        using storage::ScopeCsvError;
        switch (capture.error()) {
        case ScopeCsvError::OpenFailed:
            replay_.position = tr("Não foi possível abrir o CSV.");
            break;
        case ScopeCsvError::InvalidHeader:
            replay_.position = tr("Cabeçalho inválido. Selecione um CSV nativo do Scope.exe.");
            break;
        case ScopeCsvError::InvalidSample:
            replay_.position = tr("O CSV contém uma amostra inválida.");
            break;
        case ScopeCsvError::SampleCountMismatch:
            replay_.position = tr("A contagem de amostras do CSV difere de #SIZE.");
            break;
        case ScopeCsvError::ReadFailed:
            replay_.position = tr("Falha durante a leitura do CSV.");
            break;
        case ScopeCsvError::TooFewSamples:
            replay_.position = tr("O CSV de compatibilidade requer pelo menos duas amostras.");
            break;
        case ScopeCsvError::IncompatibleScale:
            replay_.position = tr("Amostra ou escala fora da faixa do Scope.exe.");
            break;
        case ScopeCsvError::IncompatibleClock:
            replay_.position = tr("Base de tempo fora da tabela do Scope.exe.");
            break;
        }
        emit replayPositionChanged();
        return false;
    }
    if (mode_ != 1) set_mode(1);
    else stop();
    replay_.stop.request_stop();
    cancel_replay_index();
    replay_.reader.reset();
    replay_.index.reset();
    replay_.gap_neighbor.reset();
    replay_.drc.reset();
    replay_.scope_csv_loaded = true;
    current_amr_file_ = QFileInfo(local).fileName();
    emit currentAmrFileChanged(current_amr_file_);
    for (int ch = 0; ch < 8; ++ch) {
        channels_[ch].active = ch == 0;
        emit channelConfigChanged(ch);
    }
    core::SampleBatch batch;
    batch.source = core::SignalSource::RecordingReplay;
    batch.time_quality = core::TimeQuality::Unknown;
    batch.channels[0] = std::move(capture->samples);
    local_history_last_.reset(); // each loaded CSV starts a new local history
    update_channel_measurements(batch);
    refresh_automotive_analysis(batch);
    replay_.position = tr("CSV Scope.exe · %1 amostras · Tempo desconhecido").arg(batch.channels[0].size());
    emit replayPositionChanged();
    emit replayOverviewChanged();
    emit dataUpdated();
    emit measurementsUpdated();
    return true;
}

bool OscilloscopeController::loadScopeDrcFile(const QString& path) {
    const QUrl url(path);
    const auto local = url.isLocalFile() ? url.toLocalFile() : path;
    if (local.isEmpty()) return false;
    if (mode_ != 1) set_mode(1);
    else stop();
    cancel_replay_index();
    const auto cancel = std::make_shared<std::atomic<bool>>(false);
    replay_.index_cancel = cancel;
    replay_.position = tr("Indexando DRC");
    emit replayPositionChanged();
    using Index = std::shared_ptr<storage::IndexedScopeDrcSession>;
    auto* watcher = new QFutureWatcher<Index>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel, local] {
        auto index = watcher->result();
        watcher->deleteLater();
        if (cancel != replay_.index_cancel) return;
        replay_.index_cancel.reset();
        if (!index) {
            replay_.position = tr("Falha ao abrir o segmento DRC.");
            emit replayPositionChanged();
            return;
        }
        auto first = index->read_display_frame(0, 1'048'576);
        if (!first) {
            replay_.position = tr("Falha ao ler o primeiro quadro DRC.");
            emit replayPositionChanged();
            return;
        }
        replay_.stop.request_stop();
        replay_.reader.reset();
        replay_.index.reset();
        replay_.drc = std::move(index);
        replay_.path = local;
        replay_.pending = replay_.eof = false;
        replay_.gap_neighbor.reset();
        replay_.scope_csv_loaded = false;
        display_sample_rate_hz_ = 0.0;
        current_amr_file_ = QFileInfo(local).fileName();
        emit currentAmrFileChanged(current_amr_file_);
        emit replayOverviewChanged();
        show_scope_drc_frame(std::move(*first));
    });
    watcher->setFuture(QtConcurrent::run([cancel, source = QFileInfo(local).filesystemFilePath()]() -> Index {
        if (cancel->load()) return {};
        auto index = storage::IndexedScopeDrcSession::open(source, cancel.get());
        return index && !cancel->load() ? std::make_shared<storage::IndexedScopeDrcSession>(std::move(*index)) : Index{};
    }));
    return true;
}

void OscilloscopeController::show_scope_drc_frame(core::SampleBatch batch) {
    const bool gap = batch.has_gap_before();
    replay_.block = batch.sequence_id;
    for (std::size_t ch = 0; ch < channels_.size(); ++ch) {
        channels_[ch].active = !batch.channels[ch].empty();
        stats_[ch] = batch.calculate_statistics(ch);
    }
    refresh_automotive_analysis(batch);
    show_replay_frame_in_history(batch);
    {
        std::lock_guard lock(data_mutex_);
        latest_batch_ = std::move(batch);
    }
    refresh_replay_analysis();
    replay_.position = tr("DRC · Quadro %1 · Tempo desconhecido").arg(replay_.block);
    if (gap) replay_.position += tr(" · Lacuna antes deste quadro");
    if (replay_.drc->has_terminal_gap() && replay_.block == replay_.drc->frame_count())
        replay_.position += tr(" · Lacuna após o último quadro legível");
    if (replay_.drc->damaged_segment_count())
        replay_.position += tr(" · Segmentos com erro de leitura: %1").arg(replay_.drc->damaged_segment_count());
    for (int ch = 0; ch < 8; ++ch) emit channelConfigChanged(ch);
    emit replayPositionChanged();
    emit dataUpdated();
    emit measurementsUpdated();
}

bool OscilloscopeController::loadLsrecFile(const QString& path) {
    const QString local = QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : path;
    auto reader = std::make_shared<recording::CaptureReader>();
    if (auto opened = reader->open(service::argument_path(local.toUtf8().toStdString())); !opened) {
        replay_.position = tr("Falha ao abrir captura: %1").arg(QString::fromLatin1(recording::to_string(opened.error()).data()));
        emit replayPositionChanged();
        return false;
    }
    if (mode_ != 1) set_mode(1);
    else stop();
    cancel_replay_index();
    replay_.index.reset();
    replay_.reader = std::move(reader);
    begin_replay(local, replay_.reader->header().active_channels_mask);
    return true;
}

void OscilloscopeController::cancel_replay_index() {
    if (replay_.index_cancel) replay_.index_cancel->store(true);
    replay_.index_cancel.reset();
}

bool OscilloscopeController::loadReplayManifest(const QString& path) {
    const QUrl url(path);
    const auto local = url.isLocalFile() ? url.toLocalFile() : path;
    if (local.isEmpty()) return false;
    if (mode_ != 1) set_mode(1);
    else stop();
    cancel_replay_index();
    const auto cancel = std::make_shared<std::atomic<bool>>(false);
    replay_.index_cancel = cancel;
    replay_.position = tr("Indexando sessão");
    emit replayPositionChanged();
    const auto index = std::make_shared<recording::IndexedCaptureReader>(
        recording::IndexedCaptureReader::EnvelopeMode::Overview);
    struct Overview {
        core::DeviceError error = core::DeviceError::None;
        int channel = 0;
        QVariantList bins;
    };
    auto* watcher = new QFutureWatcher<Overview>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, index, cancel, local] {
        auto overview = watcher->result();
        watcher->deleteLater();
        if (cancel != replay_.index_cancel) return;
        replay_.index_cancel.reset();
        if (overview.error != core::DeviceError::None) {
            replay_.position = tr("Falha ao abrir sessão: %1").arg(QString::fromLatin1(core::to_string(overview.error).data()));
            if (overview.error != core::DeviceError::OperationCancelled) {
                replay_.position += " | " + tr("Para reconstruir o manifesto, use librescope_recovery --rebuild-manifest.");
            }
            emit replayPositionChanged();
            return;
        }
        stop();
        replay_.reader.reset();
        replay_.index = index;
        replay_.overview = std::move(overview.bins);
        replay_.overview_channel = overview.channel;
        begin_replay(local, index->channel_mask());
    });
    watcher->setFuture(QtConcurrent::run([index, cancel, source = QFileInfo(local).filesystemFilePath()] {
        const auto opened = index->open_session(source, cancel.get());
        Overview result;
        if (!opened) {
            result.error = opened.error();
            return result;
        }
        const auto mask = index->channel_mask(0, 1);
        if (!mask) return result;
        const auto channel = std::countr_zero(mask);
        result.channel = channel + 1;
        std::vector<float> minimum, maximum;
        std::vector<bool> gaps;
        std::vector<size_t> targets;
        index->get_session_envelope(channel, minimum, maximum, 256, &gaps, &targets);
        result.bins.reserve(static_cast<qsizetype>(minimum.size()));
        for (size_t i = 0; i < minimum.size(); ++i) {
            QVariantList bin{QVariant{}, QVariant{}, static_cast<bool>(gaps[i]),
                             QVariant::fromValue(static_cast<qulonglong>(targets[i]))};
            if (std::isfinite(minimum[i]) && std::isfinite(maximum[i])) {
                bin[0] = minimum[i];
                bin[1] = maximum[i];
            }
            result.bins.append(QVariant::fromValue(std::move(bin)));
        }
        return result;
    }));
    return true;
}

void OscilloscopeController::begin_replay(const QString& local, uint8_t mask) {
    replay_.scope_csv_loaded = false;
    replay_.drc.reset();
    replay_.stop.request_stop();
    replay_.stop = std::stop_source{};
    replay_.block = 0;
    replay_.cache_bytes = 0;
    if (!replay_export_busy()) {
        replay_.export_status.clear();
        emit replayExportChanged();
    }
    replay_.path = local;
    replay_.pending = replay_.eof = false;
    replay_.gap_neighbor.reset();
    replay_.position = tr("Lendo captura");
    { std::lock_guard lock(data_mutex_); latest_batch_ = {}; local_history_last_.reset(); }
    stats_ = {};
    current_amr_file_ = QFileInfo(local).fileName();
    emit currentAmrFileChanged(current_amr_file_);
    for (int ch = 0; ch < 8; ++ch) {
        channels_[ch].active = (mask & (1 << ch)) != 0;
        emit channelConfigChanged(ch);
    }
    refresh_replay_analysis();
    emit replayPositionChanged();
    emit replayOverviewChanged();
    emit dataUpdated();
    emit measurementsUpdated();
    advance_replay();
}

QString OscilloscopeController::gap_neighbor_action() const {
    if (!replay_.gap_neighbor) return {};
    if (!replay_.gap_neighbor->showing_before) return tr("Antes da lacuna");
    return replay_.eof ? tr("Fim da captura") : tr("Após a lacuna");
}

void OscilloscopeController::showGapNeighbor() {
    if (!replay_.gap_neighbor || replay_.pending || replay_indexing()) return;
    if (is_running_) stop();
    {
        std::lock_guard lock(data_mutex_);
        std::swap(latest_batch_, replay_.gap_neighbor->batch);
    }
    std::swap(stats_, replay_.gap_neighbor->stats);
    replay_.position.swap(replay_.gap_neighbor->position);
    replay_.gap_neighbor->showing_before = !replay_.gap_neighbor->showing_before;
    refresh_automotive_analysis(latest_batch_);
    refresh_replay_analysis();
    emit replayPositionChanged();
    emit dataUpdated();
    emit measurementsUpdated();
}

int OscilloscopeController::replay_block_count() const {
    if (replay_.drc)
        return static_cast<int>(std::min(replay_.drc->frame_count(), static_cast<size_t>(std::numeric_limits<int>::max())));
    if (!replay_.index) return 0;
    return static_cast<int>(std::min(replay_.index->total_blocks(), static_cast<size_t>(std::numeric_limits<int>::max())));
}

double OscilloscopeController::replay_duration_seconds() const {
    return replay_.index ? replay_.index->total_duration_seconds() : 0.0;
}

int OscilloscopeController::replay_block_number() const {
    const auto displayed = replay_.block > 0 && replay_.gap_neighbor && replay_.gap_neighbor->showing_before
        ? replay_.block - 1 : replay_.block;
    return static_cast<int>(std::min(displayed, static_cast<size_t>(replay_block_count())));
}

bool OscilloscopeController::seekReplayBlock(int number) {
    if (replay_.index_cancel || replay_.pending || number < 1 || number > replay_block_count()) return false;
    if (replay_.drc) {
        auto frame = replay_.drc->read_display_frame(static_cast<size_t>(number - 1), 1'048'576);
        if (!frame) {
            replay_.position = tr("Falha ao ler o quadro DRC %1.").arg(number);
            emit replayPositionChanged();
            return false;
        }
        show_scope_drc_frame(std::move(*frame));
        return true;
    }
    stop();
    replay_.block = static_cast<size_t>(number - 1);
    replay_.eof = false;
    { std::lock_guard lock(data_mutex_); latest_batch_ = {}; local_history_last_.reset(); }
    stats_ = {};
    advance_replay();
    return true;
}

bool OscilloscopeController::seekReplayTime(double seconds) {
    if (!replay_.index || replay_.index_cancel || replay_.pending) return false;
    const auto block = replay_.index->seek_by_elapsed_seconds(seconds);
    if (!block || *block >= static_cast<size_t>(replay_block_count())) return false;
    return seekReplayBlock(static_cast<int>(*block + 1));
}

bool OscilloscopeController::seekReplayOverviewBin(int bin) {
    if (!replay_.index || bin < 0 || bin >= replay_.overview.size()) return false;
    const auto target = replay_.overview[bin].toList().value(3).toULongLong();
    if (target >= static_cast<size_t>(std::numeric_limits<int>::max())) return false;
    return seekReplayBlock(static_cast<int>(target + 1));
}

void OscilloscopeController::advance_replay() {
    if (!can_export_replay() || replay_.index_cancel || replay_.pending || replay_.eof) return;
    if (replay_.gap_neighbor) {
        replay_.gap_neighbor.reset();
        emit replayPositionChanged();
    }
    const auto reader = replay_.reader;
    const auto index = replay_.index;
    const auto block = replay_.block;
    replay_.pending = true;
    auto* watcher = new QFutureWatcher<std::shared_ptr<ReplayFrame>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, reader, index] {
        const auto frame = watcher->result();
        watcher->deleteLater();
        if (reader != replay_.reader || index != replay_.index) return;
        replay_.pending = false;
        if (frame->cache_bytes) replay_.cache_bytes = *frame->cache_bytes;
        replay_.gap_neighbor.reset();
        if (frame->previous) {
            replay_.gap_neighbor = std::move(frame->previous);
        } else if (!index && frame->batch && !frame->gap.isEmpty()) {
            std::lock_guard lock(data_mutex_);
            if (latest_batch_.max_voltage_sample_count()) {
                replay_.gap_neighbor.emplace(GapNeighbor{std::move(latest_batch_), stats_,
                    replay_.position.section(" | ", 0, 0) + " | " + frame->gap});
            }
        }
        if (frame->batch) {
            auto& batch = *frame->batch;
            replay_.position = tr("Bloco %1").arg(batch.sequence_id);
            if (index) ++replay_.block;
            if (reader && recording::has_extended_capture_header(reader->header().version) &&
                reader->header().sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16) &&
                !(reader->header().reserved_flags & recording::HAS_CHANNEL_RANGES) &&
                !reader->transform_extension())
                replay_.position += tr(" (escala nominal presumida ±20 V)");
            stats_ = frame->stats;
            show_replay_frame_in_history(batch);
            { std::lock_guard lock(data_mutex_); latest_batch_ = std::move(batch); }
        } else {
            // Indexed reads leave the cursor on the failed block so Step can retry it.
            replay_.eof = !index || frame->error.isEmpty();
            stop();
            if (!frame->error.isEmpty() || frame->batch.error() != recording::ReadError::EndOfFile) {
                std::lock_guard lock(data_mutex_);
                latest_batch_ = {}; local_history_last_.reset();
                stats_ = {};
            }
            replay_.position = frame->batch.error() == recording::ReadError::EndOfFile ? tr("Fim da captura") :
                QString::fromLatin1(recording::to_string(frame->batch.error()).data());
        }
        if (!frame->gap.isEmpty()) replay_.position += " | " + frame->gap;
        if (frame->terminal_gap) replay_.position += " | " + tr("Lacuna no fim da sessão");
        if (!frame->gap.isEmpty() || frame->terminal_gap)
            replay_.position += " | " + tr("Duração da lacuna desconhecida");
        if (!frame->error.isEmpty()) replay_.position = frame->error;
        refresh_automotive_analysis(latest_batch_);
        refresh_replay_analysis();
        emit replayPositionChanged();
        emit dataUpdated();
        emit measurementsUpdated();
    });
    watcher->setFuture(QtConcurrent::run([reader, index, block, stop = replay_.stop.get_token()] {
        return std::make_shared<ReplayFrame>(read_replay_frame(reader, index, block, stop));
    }));
}

bool OscilloscopeController::loadAmrFile(const QString& filePath) {
    const QUrl url(filePath);
    std::filesystem::path path = QFileInfo(url.isLocalFile() ? url.toLocalFile() : filePath).filesystemFilePath();
    if (path.is_relative() && !std::filesystem::exists(path)) {
        const auto app_dir = QFileInfo(QCoreApplication::applicationDirPath()).filesystemFilePath();
        for (const auto& directory : {std::filesystem::path(".."), std::filesystem::path("../.."),
                                      app_dir, app_dir / ".."}) {
            const auto candidate = directory / path;
            if (std::filesystem::exists(candidate)) {
                path = candidate.lexically_normal();
                break;
            }
        }
    }

    auto doc = core::AmrParser::parse_file(path);
    if (!doc.has_value()) {
        return false;
    }

    if (mode_ == 2) detach_service();
    else stop();
    replay_.stop.request_stop();
    cancel_replay_index();
    replay_.reader.reset();
    replay_.index.reset();
    replay_.drc.reset();
    emit replayOverviewChanged();
    replay_.gap_neighbor.reset();
    replay_.position.clear();
    emit replayPositionChanged();
    auto load_res = sim_device_->load_amr_file(path);
    if (!load_res.has_value()) {
        return false;
    }

    sim_device_->use_synthetic_mode(false);
    sim_device_->set_loop_playback(true);
    replay_.scope_csv_loaded = false;
    replay_.position = tr("Replay AMR em loop | Tempo inferido");
    emit replayPositionChanged();

    mode_ = 1;
    current_amr_file_ = QFileInfo(path).fileName();
    emit modeChanged(mode_);
    emit currentAmrFileChanged(current_amr_file_);

    for (size_t i = 0; i < 8; ++i) {
        bool active = (i < doc->channel_count);
        channels_[i].active = active;
        emit channelConfigChanged(static_cast<int>(i));
    }

    start();
    return true;
}

bool OscilloscopeController::exportReplayCsv(const QString& filePath, const QString& timeReference,
                                             bool displayedBlockOnly) {
    const bool is_drc = bool(replay_.drc);
    if ((!can_export_replay() && !is_drc) || replay_indexing() ||
        replay_export_busy() || filePath.isEmpty()) return false;
    if (is_drc && (displayedBlockOnly || !timeReference.isEmpty())) return false;
    auto reference = recording::TimeReference::RelativeSeconds;
    if (timeReference == "sample") reference = recording::TimeReference::SampleIndex;
    else if (timeReference == "absolute") reference = recording::TimeReference::AbsoluteTimestamp;
    else if (!timeReference.isEmpty()) return false;
    const bool is_manifest = bool(replay_.index);
    recording::ExportOptions options;
    options.time_reference = reference;
    if (displayedBlockOnly) {
        const auto number = replay_block_number();
        if (!is_manifest || replay_indexing() || replay_.pending || is_running_ ||
            analysis_window_points_ == 0 || number < 1) return false;
        const auto entry = replay_.index->index_entry(static_cast<size_t>(number - 1));
        options.start_sample = entry.global_sample_offset;
        options.sample_count = entry.points_per_channel;
        if (options.time_reference == recording::TimeReference::RelativeSeconds && !sample_timing_available())
            options.time_reference = recording::TimeReference::SampleIndex;
    } else {
        // Bounded streaming batch measured on both NTFS and ext4.
        options.chunk_samples = 16'384;
    }
    const auto source = QFileInfo(replay_.path).filesystemFilePath();
    const QUrl url(filePath);
    const auto output = QFileInfo(url.isLocalFile() ? url.toLocalFile() : filePath).filesystemFilePath();
    const auto block_index = displayedBlockOnly ? replay_.index : nullptr;
    replay_.export_cancel = std::make_shared<std::atomic<bool>>(false);
    replay_.export_status = block_index ? tr("Escrevendo CSV (0%)") : tr("Indexando para exportação");
    emit replayExportChanged();
    using ReplayExportResult = std::expected<recording::ExportSummary, core::DeviceError>;
    auto* watcher = new QFutureWatcher<ReplayExportResult>(this);
    connect(watcher, &QFutureWatcherBase::progressValueChanged, this, [this](int progress) {
        if (progress <= 0 || !replay_.export_cancel || replay_.export_cancel->load()) return;
        replay_.export_status = tr("Escrevendo CSV (%1%)").arg(progress - 1);
        emit replayExportChanged();
    });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const auto result = watcher->result();
        watcher->deleteLater();
        replay_.export_cancel.reset();
        if (!result && result.error() == core::DeviceError::OperationCancelled) {
            replay_.export_status = tr("Exportação cancelada");
        } else if (!result) {
            replay_.export_status = tr("Exportação interrompida: %1")
                .arg(QString::fromLatin1(core::to_string(result.error()).data()));
        } else if (result->gaps_recorded == 1) {
            replay_.export_status = tr("Captura exportada com uma lacuna");
        } else if (result->gaps_recorded > 1) {
            replay_.export_status = tr("Captura exportada com %1 lacunas").arg(result->gaps_recorded);
        } else {
            replay_.export_status = tr("Captura exportada");
        }
        if (result && result->host_time_regressions) {
            replay_.export_status += tr(" | Retrocessos no tempo do host (%1)").arg(result->host_time_regressions);
        }
        emit replayExportChanged();
    });
    watcher->setFuture(QtConcurrent::run([source, output, options, is_manifest, is_drc, block_index, cancel = replay_.export_cancel]
                                       (QPromise<ReplayExportResult>& promise) mutable {
        promise.setProgressRange(0, 100);
        if (is_drc) {
            const auto result = storage::export_scope_drc_csv(source, output, true, cancel.get(),
                [&](std::size_t frames_written, std::size_t total_frames) {
                    promise.setProgressValue(1 + static_cast<int>(100.0 * frames_written / total_frames));
                });
            if (!result) {
                const auto error = result.error();
                promise.addResult(std::unexpected(
                    error == storage::ScopeDrcError::Cancelled ? core::DeviceError::OperationCancelled :
                    error == storage::ScopeDrcError::UnsupportedProbe ? core::DeviceError::NotSupported :
                    core::DeviceError::IoError));
            } else {
                recording::ExportSummary summary;
                summary.gaps_recorded = result->gaps;
                promise.addResult(std::move(summary));
            }
            return;
        }
        std::optional<recording::IndexedCaptureReader> standalone;
        auto* reader = block_index.get();
        if (!reader) {
            reader = &standalone.emplace(recording::IndexedCaptureReader::EnvelopeMode::Skip);
            reader->set_cache_memory_limit(0);
            const auto opened = is_manifest ? reader->open_session(source, cancel.get())
                                            : reader->open_file(source, cancel.get());
            if (!opened) {
                promise.addResult(std::unexpected(opened.error()));
                return;
            }
        }
        promise.setProgressValue(1);
        recording::StreamingExporter exporter;
        if (!block_index && options.time_reference == recording::TimeReference::RelativeSeconds &&
            reader->total_duration_seconds() <= 0)
            options.time_reference = recording::TimeReference::SampleIndex;
        const auto result = exporter.export_to_file(*reader, output, options, [&](const recording::ExportProgress& progress) {
            const auto percent = static_cast<int>(100 * std::clamp(progress.progress_fraction, 0.0, 0.99));
            promise.setProgressValue(percent + 1);
            return !cancel->load();
        }, cancel.get());
        promise.addResult(result);
    }));
    return true;
}

void OscilloscopeController::cancelReplayExport() {
    if (!replay_.export_cancel || replay_.export_cancel->exchange(true)) return;
    replay_.export_status = tr("Cancelando exportação");
    emit replayExportChanged();
}

bool OscilloscopeController::exportCsv(const QString& filePath) {
    core::SampleBatch batch;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        batch = latest_batch_;
    }

    const auto n_points = batch.max_voltage_sample_count();
    if (n_points == 0) return false;

    const QUrl url(filePath);
    const auto local = url.isLocalFile() ? url.toLocalFile() : filePath;
    std::ofstream out(QFileInfo(local).filesystemFilePath());
    if (!out) return false;

    out << "SampleIndex";
    for (size_t ch = 0; ch < 8; ++ch) {
        if (batch.has_voltage_samples(ch)) {
            const auto u = core::to_string(batch.transforms[ch].unit);
            out << ",CH" << (ch + 1) << "_" << (u.empty() ? "Value" : u);
        }
    }
    out << "\n";

    for (size_t i = 0; i < n_points; ++i) {
        out << i;
        for (size_t ch = 0; ch < 8; ++ch) {
            if (batch.has_voltage_samples(ch)) {
                out << ",";
                if (i < batch.channels[ch].size()) out << batch.channels[ch][i];
            }
        }
        out << "\n";
    }
    out.close();
    return out.good();
}

} // namespace hantek::presentation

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

namespace hantek::presentation {

bool OscilloscopeController::loadScopeCsvFile(const QString& path) {
    const QUrl url(path);
    const auto local = url.isLocalFile() ? url.toLocalFile() : path;
    auto capture = storage::read_scope_csv(QFileInfo(local).filesystemFilePath());
    if (!capture) {
        using storage::ScopeCsvError;
        switch (capture.error()) {
        case ScopeCsvError::OpenFailed:
            replay_position_ = tr("Não foi possível abrir o CSV.");
            break;
        case ScopeCsvError::InvalidHeader:
            replay_position_ = tr("Cabeçalho inválido. Selecione um CSV nativo do Scope.exe.");
            break;
        case ScopeCsvError::InvalidSample:
            replay_position_ = tr("O CSV contém uma amostra inválida.");
            break;
        case ScopeCsvError::SampleCountMismatch:
            replay_position_ = tr("A contagem de amostras do CSV difere de #SIZE.");
            break;
        case ScopeCsvError::ReadFailed:
            replay_position_ = tr("Falha durante a leitura do CSV.");
            break;
        case ScopeCsvError::TooFewSamples:
            replay_position_ = tr("O CSV de compatibilidade requer pelo menos duas amostras.");
            break;
        case ScopeCsvError::IncompatibleScale:
            replay_position_ = tr("Amostra ou escala fora da faixa do Scope.exe.");
            break;
        case ScopeCsvError::IncompatibleClock:
            replay_position_ = tr("Base de tempo fora da tabela do Scope.exe.");
            break;
        }
        emit replayPositionChanged();
        return false;
    }
    if (mode_ != 1) set_mode(1);
    else stop();
    replay_stop_.request_stop();
    cancel_replay_index();
    replay_reader_.reset();
    replay_index_.reset();
    gap_neighbor_.reset();
    replay_drc_.reset();
    scope_csv_loaded_ = true;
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
    replay_position_ = tr("CSV Scope.exe · %1 amostras · Tempo desconhecido").arg(batch.channels[0].size());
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
    replay_index_cancel_ = cancel;
    replay_position_ = tr("Indexando DRC");
    emit replayPositionChanged();
    using Index = std::shared_ptr<storage::IndexedScopeDrcSession>;
    auto* watcher = new QFutureWatcher<Index>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel, local] {
        auto index = watcher->result();
        watcher->deleteLater();
        if (cancel != replay_index_cancel_) return;
        replay_index_cancel_.reset();
        if (!index) {
            replay_position_ = tr("Falha ao abrir o segmento DRC.");
            emit replayPositionChanged();
            return;
        }
        auto first = index->read_display_frame(0, 1'048'576);
        if (!first) {
            replay_position_ = tr("Falha ao ler o primeiro quadro DRC.");
            emit replayPositionChanged();
            return;
        }
        replay_stop_.request_stop();
        replay_reader_.reset();
        replay_index_.reset();
        replay_drc_ = std::move(index);
        replay_path_ = local;
        replay_pending_ = replay_eof_ = false;
        gap_neighbor_.reset();
        scope_csv_loaded_ = false;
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
    replay_block_ = batch.sequence_id;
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
    replay_position_ = tr("DRC · Quadro %1 · Tempo desconhecido").arg(replay_block_);
    if (gap) replay_position_ += tr(" · Lacuna antes deste quadro");
    if (replay_drc_->has_terminal_gap() && replay_block_ == replay_drc_->frame_count())
        replay_position_ += tr(" · Lacuna após o último quadro legível");
    if (replay_drc_->damaged_segment_count())
        replay_position_ += tr(" · Segmentos com erro de leitura: %1").arg(replay_drc_->damaged_segment_count());
    for (int ch = 0; ch < 8; ++ch) emit channelConfigChanged(ch);
    emit replayPositionChanged();
    emit dataUpdated();
    emit measurementsUpdated();
}

bool OscilloscopeController::loadLsrecFile(const QString& path) {
    const QString local = QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : path;
    auto reader = std::make_shared<recording::CaptureReader>();
    if (auto opened = reader->open(service::argument_path(local.toUtf8().toStdString())); !opened) {
        replay_position_ = tr("Falha ao abrir captura: %1").arg(QString::fromLatin1(recording::to_string(opened.error()).data()));
        emit replayPositionChanged();
        return false;
    }
    if (mode_ != 1) set_mode(1);
    else stop();
    cancel_replay_index();
    replay_index_.reset();
    replay_reader_ = std::move(reader);
    begin_replay(local, replay_reader_->header().active_channels_mask);
    return true;
}

void OscilloscopeController::cancel_replay_index() {
    if (replay_index_cancel_) replay_index_cancel_->store(true);
    replay_index_cancel_.reset();
}

bool OscilloscopeController::loadReplayManifest(const QString& path) {
    const QUrl url(path);
    const auto local = url.isLocalFile() ? url.toLocalFile() : path;
    if (local.isEmpty()) return false;
    if (mode_ != 1) set_mode(1);
    else stop();
    cancel_replay_index();
    const auto cancel = std::make_shared<std::atomic<bool>>(false);
    replay_index_cancel_ = cancel;
    replay_position_ = tr("Indexando sessão");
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
        if (cancel != replay_index_cancel_) return;
        replay_index_cancel_.reset();
        if (overview.error != core::DeviceError::None) {
            replay_position_ = tr("Falha ao abrir sessão: %1").arg(QString::fromLatin1(core::to_string(overview.error).data()));
            if (overview.error != core::DeviceError::OperationCancelled) {
                replay_position_ += " | " + tr("Para reconstruir o manifesto, use librescope_recovery --rebuild-manifest.");
            }
            emit replayPositionChanged();
            return;
        }
        stop();
        replay_reader_.reset();
        replay_index_ = index;
        replay_overview_ = std::move(overview.bins);
        replay_overview_channel_ = overview.channel;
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
    scope_csv_loaded_ = false;
    replay_drc_.reset();
    replay_stop_.request_stop();
    replay_stop_ = std::stop_source{};
    replay_block_ = 0;
    replay_cache_bytes_ = 0;
    if (!replay_export_busy()) {
        replay_export_status_.clear();
        emit replayExportChanged();
    }
    replay_path_ = local;
    replay_pending_ = replay_eof_ = false;
    gap_neighbor_.reset();
    replay_position_ = tr("Lendo captura");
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
    if (!gap_neighbor_) return {};
    if (!gap_neighbor_->showing_before) return tr("Antes da lacuna");
    return replay_eof_ ? tr("Fim da captura") : tr("Após a lacuna");
}

void OscilloscopeController::showGapNeighbor() {
    if (!gap_neighbor_ || replay_pending_ || replay_indexing()) return;
    if (is_running_) stop();
    {
        std::lock_guard lock(data_mutex_);
        std::swap(latest_batch_, gap_neighbor_->batch);
    }
    std::swap(stats_, gap_neighbor_->stats);
    replay_position_.swap(gap_neighbor_->position);
    gap_neighbor_->showing_before = !gap_neighbor_->showing_before;
    refresh_automotive_analysis(latest_batch_);
    refresh_replay_analysis();
    emit replayPositionChanged();
    emit dataUpdated();
    emit measurementsUpdated();
}

int OscilloscopeController::replay_block_count() const {
    if (replay_drc_)
        return static_cast<int>(std::min(replay_drc_->frame_count(), static_cast<size_t>(std::numeric_limits<int>::max())));
    if (!replay_index_) return 0;
    return static_cast<int>(std::min(replay_index_->total_blocks(), static_cast<size_t>(std::numeric_limits<int>::max())));
}

double OscilloscopeController::replay_duration_seconds() const {
    return replay_index_ ? replay_index_->total_duration_seconds() : 0.0;
}

int OscilloscopeController::replay_block_number() const {
    const auto displayed = replay_block_ > 0 && gap_neighbor_ && gap_neighbor_->showing_before
        ? replay_block_ - 1 : replay_block_;
    return static_cast<int>(std::min(displayed, static_cast<size_t>(replay_block_count())));
}

bool OscilloscopeController::seekReplayBlock(int number) {
    if (replay_index_cancel_ || replay_pending_ || number < 1 || number > replay_block_count()) return false;
    if (replay_drc_) {
        auto frame = replay_drc_->read_display_frame(static_cast<size_t>(number - 1), 1'048'576);
        if (!frame) {
            replay_position_ = tr("Falha ao ler o quadro DRC %1.").arg(number);
            emit replayPositionChanged();
            return false;
        }
        show_scope_drc_frame(std::move(*frame));
        return true;
    }
    stop();
    replay_block_ = static_cast<size_t>(number - 1);
    replay_eof_ = false;
    { std::lock_guard lock(data_mutex_); latest_batch_ = {}; local_history_last_.reset(); }
    stats_ = {};
    advance_replay();
    return true;
}

bool OscilloscopeController::seekReplayTime(double seconds) {
    if (!replay_index_ || replay_index_cancel_ || replay_pending_) return false;
    const auto block = replay_index_->seek_by_elapsed_seconds(seconds);
    if (!block || *block >= static_cast<size_t>(replay_block_count())) return false;
    return seekReplayBlock(static_cast<int>(*block + 1));
}

bool OscilloscopeController::seekReplayOverviewBin(int bin) {
    if (!replay_index_ || bin < 0 || bin >= replay_overview_.size()) return false;
    const auto target = replay_overview_[bin].toList().value(3).toULongLong();
    if (target >= static_cast<size_t>(std::numeric_limits<int>::max())) return false;
    return seekReplayBlock(static_cast<int>(target + 1));
}

void OscilloscopeController::advance_replay() {
    if (!can_export_replay() || replay_index_cancel_ || replay_pending_ || replay_eof_) return;
    if (gap_neighbor_) {
        gap_neighbor_.reset();
        emit replayPositionChanged();
    }
    struct Frame {
        std::expected<core::SampleBatch, recording::ReadError> batch;
        std::array<core::ChannelStatistics, 8> stats{};
        std::optional<GapNeighbor> previous;
        QString gap;
        QString error;
        bool terminal_gap = false;
        std::optional<size_t> cache_bytes;
    };
    const auto reader = replay_reader_;
    const auto index = replay_index_;
    const auto block = replay_block_;
    replay_pending_ = true;
    auto* watcher = new QFutureWatcher<std::shared_ptr<Frame>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, reader, index] {
        const auto frame = watcher->result();
        watcher->deleteLater();
        if (reader != replay_reader_ || index != replay_index_) return;
        replay_pending_ = false;
        if (frame->cache_bytes) replay_cache_bytes_ = *frame->cache_bytes;
        gap_neighbor_.reset();
        if (frame->previous) {
            gap_neighbor_ = std::move(frame->previous);
        } else if (!index && frame->batch && !frame->gap.isEmpty()) {
            std::lock_guard lock(data_mutex_);
            if (latest_batch_.max_voltage_sample_count()) {
                gap_neighbor_.emplace(GapNeighbor{std::move(latest_batch_), stats_,
                    replay_position_.section(" | ", 0, 0) + " | " + frame->gap});
            }
        }
        if (frame->batch) {
            auto& batch = *frame->batch;
            replay_position_ = tr("Bloco %1").arg(batch.sequence_id);
            if (index) ++replay_block_;
            if (reader && recording::has_extended_capture_header(reader->header().version) &&
                reader->header().sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16) &&
                !(reader->header().reserved_flags & recording::HAS_CHANNEL_RANGES) &&
                !reader->transform_extension())
                replay_position_ += tr(" (escala nominal presumida ±20 V)");
            stats_ = frame->stats;
            show_replay_frame_in_history(batch);
            { std::lock_guard lock(data_mutex_); latest_batch_ = std::move(batch); }
        } else {
            // Indexed reads leave the cursor on the failed block so Step can retry it.
            replay_eof_ = !index || frame->error.isEmpty();
            stop();
            if (!frame->error.isEmpty() || frame->batch.error() != recording::ReadError::EndOfFile) {
                std::lock_guard lock(data_mutex_);
                latest_batch_ = {}; local_history_last_.reset();
                stats_ = {};
            }
            replay_position_ = frame->batch.error() == recording::ReadError::EndOfFile ? tr("Fim da captura") :
                QString::fromLatin1(recording::to_string(frame->batch.error()).data());
        }
        if (!frame->gap.isEmpty()) replay_position_ += " | " + frame->gap;
        if (frame->terminal_gap) replay_position_ += " | " + tr("Lacuna no fim da sessão");
        if (!frame->gap.isEmpty() || frame->terminal_gap)
            replay_position_ += " | " + tr("Duração da lacuna desconhecida");
        if (!frame->error.isEmpty()) replay_position_ = frame->error;
        refresh_automotive_analysis(latest_batch_);
        refresh_replay_analysis();
        emit replayPositionChanged();
        emit dataUpdated();
        emit measurementsUpdated();
    });
    watcher->setFuture(QtConcurrent::run([reader, index, block, stop = replay_stop_.get_token()] {
        auto frame = std::make_shared<Frame>();
        const auto prepare = [](core::SampleBatch& batch, std::array<core::ChannelStatistics, 8>& stats) {
            batch.source = core::SignalSource::RecordingReplay;
            for (size_t ch = 0; ch < 8; ++ch) {
                if (!batch.raw_channels[ch].empty() && batch.channels[ch].empty())
                    core::convert_adc_to_physical(batch.raw_channels[ch], batch.transforms[ch], batch.channels[ch]);
                stats[ch] = batch.calculate_statistics(ch);
            }
        };
        if (index) {
            frame->batch = std::unexpected(recording::ReadError::EndOfFile);
            const auto blocks = index->total_blocks();
            if (block < blocks) {
                const auto& entry = index->index_entry(block);
                if (entry.gap_before) frame->gap = tr("Lacuna antes da sequência %1").arg(entry.seq_id);
                auto batch = index->read_block(block);
                if (batch) {
                    frame->batch = std::move(*batch);
                    if (entry.gap_before && block > 0 && !stop.stop_requested()) {
                        if (auto previous = index->read_block(block - 1)) {
                            const auto position = tr("Bloco %1 | %2").arg(previous->sequence_id).arg(frame->gap);
                            auto& neighbor = frame->previous.emplace(GapNeighbor{std::move(*previous), {}, position});
                            prepare(neighbor.batch, neighbor.stats);
                        }
                    }
                } else {
                    frame->error = tr("Falha ao ler sessão na sequência %1: %2")
                        .arg(entry.seq_id)
                        .arg(QString::fromLatin1(core::to_string(batch.error()).data()));
                }
                frame->cache_bytes = index->cache_memory_bytes();
                if (block + 1 == blocks)
                    frame->terminal_gap = index->has_terminal_gap_at_end();
            } else if (index->has_terminal_gap_at_end()) {
                frame->terminal_gap = true;
            }
        } else frame->batch = reader->read_next_recovering([&](const recording::CaptureGap& gap) {
            frame->terminal_gap = !gap.resumed_sequence;
            QString cause;
            using recording::ReadError;
            switch (gap.reason) {
            case ReadError::ChecksumMismatch: cause = tr("CRC inválido"); break;
            case ReadError::AcquisitionError: cause = tr("falha de aquisição"); break;
            case ReadError::PayloadTruncated: cause = tr("bloco incompleto"); break;
            case ReadError::InvalidBlock: cause = tr("bloco inválido"); break;
            case ReadError::ExtraData: cause = tr("dados inesperados"); break;
            case ReadError::SequenceGap: cause = tr("sequência interrompida"); break;
            default: cause = QString::fromLatin1(recording::to_string(gap.reason).data()); break;
            }
            frame->gap = tr("Lacuna (%1), esperada %2, retomada %3 (bytes %4–%5)").arg(cause)
                .arg(gap.expected_sequence ? QString::number(*gap.expected_sequence) : QStringLiteral("?"))
                .arg(gap.resumed_sequence ? QString::number(*gap.resumed_sequence) : tr("indisponível"))
                .arg(gap.begin_offset).arg(gap.end_offset);
        }, stop);
        if (frame->batch) prepare(*frame->batch, frame->stats);
        return frame;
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
    replay_stop_.request_stop();
    cancel_replay_index();
    replay_reader_.reset();
    replay_index_.reset();
    replay_drc_.reset();
    emit replayOverviewChanged();
    gap_neighbor_.reset();
    replay_position_.clear();
    emit replayPositionChanged();
    auto load_res = sim_device_->load_amr_file(path);
    if (!load_res.has_value()) {
        return false;
    }

    sim_device_->use_synthetic_mode(false);
    sim_device_->set_loop_playback(true);
    scope_csv_loaded_ = false;
    replay_position_ = tr("Replay AMR em loop | Tempo inferido");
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
    const bool is_drc = bool(replay_drc_);
    if ((!can_export_replay() && !is_drc) || replay_indexing() ||
        replay_export_busy() || filePath.isEmpty()) return false;
    if (is_drc && (displayedBlockOnly || !timeReference.isEmpty())) return false;
    auto reference = recording::TimeReference::RelativeSeconds;
    if (timeReference == "sample") reference = recording::TimeReference::SampleIndex;
    else if (timeReference == "absolute") reference = recording::TimeReference::AbsoluteTimestamp;
    else if (!timeReference.isEmpty()) return false;
    const bool is_manifest = bool(replay_index_);
    recording::ExportOptions options;
    options.time_reference = reference;
    if (displayedBlockOnly) {
        const auto number = replay_block_number();
        if (!is_manifest || replay_indexing() || replay_pending_ || is_running_ ||
            analysis_window_points_ == 0 || number < 1) return false;
        const auto entry = replay_index_->index_entry(static_cast<size_t>(number - 1));
        options.start_sample = entry.global_sample_offset;
        options.sample_count = entry.points_per_channel;
        if (options.time_reference == recording::TimeReference::RelativeSeconds && !sample_timing_available())
            options.time_reference = recording::TimeReference::SampleIndex;
    } else {
        // Bounded streaming batch measured on both NTFS and ext4.
        options.chunk_samples = 16'384;
    }
    const auto source = QFileInfo(replay_path_).filesystemFilePath();
    const QUrl url(filePath);
    const auto output = QFileInfo(url.isLocalFile() ? url.toLocalFile() : filePath).filesystemFilePath();
    const auto block_index = displayedBlockOnly ? replay_index_ : nullptr;
    replay_export_cancel_ = std::make_shared<std::atomic<bool>>(false);
    replay_export_status_ = block_index ? tr("Escrevendo CSV (0%)") : tr("Indexando para exportação");
    emit replayExportChanged();
    using ReplayExportResult = std::expected<recording::ExportSummary, core::DeviceError>;
    auto* watcher = new QFutureWatcher<ReplayExportResult>(this);
    connect(watcher, &QFutureWatcherBase::progressValueChanged, this, [this](int progress) {
        if (progress <= 0 || !replay_export_cancel_ || replay_export_cancel_->load()) return;
        replay_export_status_ = tr("Escrevendo CSV (%1%)").arg(progress - 1);
        emit replayExportChanged();
    });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const auto result = watcher->result();
        watcher->deleteLater();
        replay_export_cancel_.reset();
        if (!result && result.error() == core::DeviceError::OperationCancelled) {
            replay_export_status_ = tr("Exportação cancelada");
        } else if (!result) {
            replay_export_status_ = tr("Exportação interrompida: %1")
                .arg(QString::fromLatin1(core::to_string(result.error()).data()));
        } else if (result->gaps_recorded == 1) {
            replay_export_status_ = tr("Captura exportada com uma lacuna");
        } else if (result->gaps_recorded > 1) {
            replay_export_status_ = tr("Captura exportada com %1 lacunas").arg(result->gaps_recorded);
        } else {
            replay_export_status_ = tr("Captura exportada");
        }
        if (result && result->host_time_regressions) {
            replay_export_status_ += tr(" | Retrocessos no tempo do host (%1)").arg(result->host_time_regressions);
        }
        emit replayExportChanged();
    });
    watcher->setFuture(QtConcurrent::run([source, output, options, is_manifest, is_drc, block_index, cancel = replay_export_cancel_]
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
    if (!replay_export_cancel_ || replay_export_cancel_->exchange(true)) return;
    replay_export_status_ = tr("Cancelando exportação");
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

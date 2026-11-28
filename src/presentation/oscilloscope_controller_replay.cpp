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
        emit replay_.positionChanged();
        return false;
    }
    if (mode_ != 1) set_mode(1);
    else stop();
    replay_.stop.request_stop();
    replay_.cancel_indexing();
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
    emit replay_.positionChanged();
    emit replay_.overviewChanged();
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
    replay_.index_drc(local, [this, local](core::SampleBatch first) {
        display_sample_rate_hz_ = 0.0;
        current_amr_file_ = QFileInfo(local).fileName();
        emit currentAmrFileChanged(current_amr_file_);
        show_scope_drc_frame(std::move(first));
    });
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
    emit replay_.positionChanged();
    emit dataUpdated();
    emit measurementsUpdated();
}

bool OscilloscopeController::loadLsrecFile(const QString& path) {
    const QString local = QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : path;
    auto reader = std::make_shared<recording::CaptureReader>();
    if (auto opened = reader->open(service::argument_path(local.toUtf8().toStdString())); !opened) {
        replay_.position = tr("Falha ao abrir captura: %1").arg(QString::fromLatin1(recording::to_string(opened.error()).data()));
        emit replay_.positionChanged();
        return false;
    }
    if (mode_ != 1) set_mode(1);
    else stop();
    replay_.cancel_indexing();
    replay_.index.reset();
    replay_.reader = std::move(reader);
    begin_replay(local, replay_.reader->header().active_channels_mask);
    return true;
}


bool OscilloscopeController::loadReplayManifest(const QString& path) {
    const QUrl url(path);
    const auto local = url.isLocalFile() ? url.toLocalFile() : path;
    if (local.isEmpty()) return false;
    if (mode_ != 1) set_mode(1);
    else stop();
    replay_.index_manifest(local, [this, local] {
        stop();
        begin_replay(local, replay_.index->channel_mask());
    });
    return true;
}

void OscilloscopeController::begin_replay(const QString& local, uint8_t mask) {
    replay_.scope_csv_loaded = false;
    replay_.drc.reset();
    replay_.stop.request_stop();
    replay_.stop = std::stop_source{};
    replay_.block = 0;
    replay_.cache_bytes = 0;
    if (!replay_.export_busy()) {
        replay_.export_status.clear();
        emit replay_.exportChanged();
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
    emit replay_.positionChanged();
    emit replay_.overviewChanged();
    emit dataUpdated();
    emit measurementsUpdated();
    advance_replay();
}


void OscilloscopeController::showGapNeighbor() {
    if (!replay_.gap_neighbor || replay_.pending || replay_.indexing()) return;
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
    emit replay_.positionChanged();
    emit dataUpdated();
    emit measurementsUpdated();
}




bool OscilloscopeController::seekReplayBlock(int number) {
    if (replay_.index_cancel || replay_.pending || number < 1 || number > replay_.block_count()) return false;
    if (replay_.drc) {
        auto frame = replay_.drc->read_display_frame(static_cast<size_t>(number - 1), 1'048'576);
        if (!frame) {
            replay_.position = tr("Falha ao ler o quadro DRC %1.").arg(number);
            emit replay_.positionChanged();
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
    if (!block || *block >= static_cast<size_t>(replay_.block_count())) return false;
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
        emit replay_.positionChanged();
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
        emit replay_.positionChanged();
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
    replay_.cancel_indexing();
    replay_.reader.reset();
    replay_.index.reset();
    replay_.drc.reset();
    emit replay_.overviewChanged();
    replay_.gap_neighbor.reset();
    replay_.position.clear();
    emit replay_.positionChanged();
    auto load_res = sim_device_->load_amr_file(path);
    if (!load_res.has_value()) {
        return false;
    }

    sim_device_->use_synthetic_mode(false);
    sim_device_->set_loop_playback(true);
    replay_.scope_csv_loaded = false;
    replay_.position = tr("Replay AMR em loop | Tempo inferido");
    emit replay_.positionChanged();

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

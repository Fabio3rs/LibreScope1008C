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

















// The display the replay drives: the batch, statistics and channels shown.
void OscilloscopeController::wire_replay() {
    replay_.set_export_context([this] {
        return ReplaySession::ExportContext{mode_ == 1, is_running_, analysis_window_points_ != 0,
                                            sample_timing_available()};
    });
    ReplaySession::Display display;
    display.replay_mode = [this] { return mode_ == 1; };
    display.enter = [this] {
        if (mode_ != 1) {
            set_mode(1);
        } else {
            stop();
        }
    };
    display.halt = [this] { stop(); };
    display.stepping = [this] { return is_running_; };
    display.name_source = [this](const QString& name) {
        current_amr_file_ = name;
        emit currentAmrFileChanged(current_amr_file_);
    };
    display.show_channels = [this](uint8_t mask) {
        for (int ch = 0; ch < ANALOG_CHANNEL_COUNT; ++ch) {
            channels_[ch].active = (mask & (1U << ch)) != 0;
            emit channelConfigChanged(ch);
        }
    };
    display.clear = [this] {
        {
            std::scoped_lock lock(data_mutex_);
            latest_batch_ = {};
            local_history_last_.reset();
        }
        stats_ = {};
    };
    display.show = [this](core::SampleBatch batch, const ReplaySession::Display::Statistics& statistics) {
        stats_ = statistics;
        show_replay_frame_in_history(batch);
        std::scoped_lock lock(data_mutex_);
        latest_batch_ = std::move(batch);
    };
    display.take = [this]() -> std::optional<ReplayNeighbor> {
        std::scoped_lock lock(data_mutex_);
        if (!latest_batch_.max_voltage_sample_count()) {
            return std::nullopt;
        }
        return ReplayNeighbor{std::move(latest_batch_), stats_, {}, false};
    };
    display.swap = [this](ReplayNeighbor& other) {
        {
            std::scoped_lock lock(data_mutex_);
            std::swap(latest_batch_, other.batch);
        }
        std::swap(stats_, other.stats);
    };
    display.show_csv = [this](const core::SampleBatch& batch) {
        local_history_last_.reset();
        update_channel_measurements(batch);
        refresh_automotive_analysis(batch);
    };
    display.reset_rate = [this] { display_sample_rate_hz_ = 0.0; };
    display.refresh = [this](bool automotive) {
        if (automotive) {
            refresh_automotive_analysis(latest_batch_);
        }
        refresh_replay_analysis();
    };
    display.notify = [this] {
        emit dataUpdated();
        emit measurementsUpdated();
    };
    replay_.set_display(std::move(display));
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

    if (mode_ == 2) {
        detach_service();
    } else {
        stop();
    }
    replay_.reset_for_amr();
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

    for (size_t i = 0; i < channels_.size(); ++i) {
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
        std::scoped_lock lock(data_mutex_);
        batch = latest_batch_;
    }

    const auto n_points = batch.max_voltage_sample_count();
    if (n_points == 0) {
        return false;
    }

    const QUrl url(filePath);
    const auto local = url.isLocalFile() ? url.toLocalFile() : filePath;
    std::ofstream out(QFileInfo(local).filesystemFilePath());
    if (!out) {
        return false;
    }

    out << "SampleIndex";
    for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
        if (batch.has_voltage_samples(ch)) {
            const auto u = core::to_string(batch.transforms[ch].unit);
            out << ",CH" << (ch + 1) << "_" << (u.empty() ? "Value" : u);
        }
    }
    out << "\n";

    for (size_t i = 0; i < n_points; ++i) {
        out << i;
        for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
            if (batch.has_voltage_samples(ch)) {
                out << ",";
                if (i < batch.channels[ch].size()) {
                    out << batch.channels[ch][i];
                }
            }
        }
        out << "\n";
    }
    out.close();
    return out.good();
}

} // namespace hantek::presentation

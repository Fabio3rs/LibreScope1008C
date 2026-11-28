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

static const std::array<QColor, 8> OFFICIAL_CHANNEL_COLORS = {
    QColor(0xFF, 0xE6, 0x00), // CH1: Amarelo
    QColor(0x00, 0xE5, 0xFF), // CH2: Ciano
    QColor(0xFF, 0x00, 0x7F), // CH3: Magenta
    QColor(0x00, 0xE6, 0x76), // CH4: Verde
    QColor(0xFF, 0x91, 0x00), // CH5: Laranja
    QColor(0x29, 0x79, 0xFF), // CH6: Azul Elétrico
    QColor(0xD5, 0x00, 0xF9), // CH7: Violeta
    QColor(0xEC, 0xEF, 0xF1)  // CH8: Prata / Branco
};

static const QStringList TIMEBASE_LABELS = {
    "2.4 MSa/s (500 ns/div)",
    "800 kSa/s (1.25 µs/div)",
    "400 kSa/s (2.5 µs/div)",
    "200 kSa/s (5 µs/div)",
    "80 kSa/s (12.5 µs/div)",
    "40 kSa/s (25 µs/div)",
    "20 kSa/s (50 µs/div)",
    "8 kSa/s (125 µs/div)",
    "4 kSa/s (250 µs/div)",
    "2 kSa/s (500 µs/div)"
};

OscilloscopeController::OscilloscopeController(QObject* parent)
    : QObject(parent)
{
    for (size_t i = 0; i < 8; ++i) {
        channels_[i].active = (i < 4); // Primeiros 4 canais ativos por padrão
        channels_[i].volt_div = 1.0;
        channels_[i].offset_volts = 0.0;
        channels_[i].color = OFFICIAL_CHANNEL_COLORS[i];
        channels_[i].probe_type = calibration::ProbeType::Voltage1X;
        channels_[i].profile = calibration::CalibrationProfile::make_nominal(
            static_cast<uint8_t>(i), core::VoltageRange::Range_20V);
        channels_[i].inverted = false;
    }

    sim_device_ = std::make_unique<backends::SimulatedDevice>();
    (void)sim_device_->open();

    sim_device_->set_data_callback([this](const core::SampleBatch& batch) {
        std::lock_guard<std::mutex> lock(data_mutex_);
        latest_batch_ = batch;
    });

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &OscilloscopeController::on_timer_tick);

    service_.setReadBufferSize(service::max_reply_bytes);
    connect(&service_, &QLocalSocket::connected, this, [this] {
        preview_revision_.clear();
        service_request({{"op", "latest"}});
        timer_->start(150);
    });
    connect(&service_, &QLocalSocket::readyRead, this, &OscilloscopeController::service_reply);
    service_reply_timer_ = new QTimer(this);
    service_reply_timer_->setSingleShot(true);
    service_reply_timer_->setInterval(5000);
    connect(service_reply_timer_, &QTimer::timeout, this, [this] {
        fail_service_connection(tr("Tempo limite de resposta do serviço. Estado remoto desconhecido."));
    });
    connect(&service_, &QLocalSocket::errorOccurred, this, [this] {
        if (mode_ == 2) fail_service_connection(service_.errorString());
    });
    connect(&service_, &QLocalSocket::disconnected, this, [this] {
        if (mode_ == 2) fail_service_connection(tr("Serviço desconectado. Estado remoto desconhecido."));
    });
    start();
}

OscilloscopeController::~OscilloscopeController() {
    replay_stop_.request_stop();
    cancel_replay_index();
    if (replay_export_cancel_) replay_export_cancel_->store(true);
    if (mode_ == 2) detach_service();
    else stop();
}

void OscilloscopeController::start() {
    if (replay_index_cancel_ || scope_csv_loaded_ || replay_drc_) return;
    if (can_export_replay()) {
        if (gap_neighbor_ && gap_neighbor_->showing_before) showGapNeighbor();
        if (replay_eof_) {
            if (replay_index_) {
                replay_block_ = 0;
                replay_eof_ = false;
            } else if (!loadLsrecFile(replay_path_)) return;
        }
        is_running_ = true;
        timer_->start(100);
        emit runningChanged(true);
        advance_replay();
        return;
    }
    if (mode_ == 2) {
        if (!service_ready()) {
            if (service_.state() == QLocalSocket::UnconnectedState) {
                service_status_ = tr("Conectando ao serviço");
                emit serviceChanged();
                const auto name = qEnvironmentVariable("LIBRESCOPE_ENDPOINT", "librescope");
                const auto endpoint = service::socket_name(name);
                if (endpoint.isEmpty()) {
                    service_status_ = tr("Private local socket directory or endpoint name unavailable");
                    emit serviceChanged();
                    return;
                }
                service_.connectToServer(endpoint);
            }
        } else {
            request_service_acquisition("start");
        }
        return;
    }
    if (!sim_device_) return;
    if (!sim_device_->is_acquiring()) {
        sync_synthetic_channels();
        (void)sim_device_->start_acquisition(core::AcquisitionMode::Triggered);
    }
    is_running_ = true;
    timer_->start(33); // ~30 FPS refresh rate
    emit runningChanged(true);
}

void OscilloscopeController::stop() {
    if (mode_ == 2) { service_request({{"op", "stop"}}); return; }
    if (sim_device_ && sim_device_->is_acquiring()) {
        (void)sim_device_->stop_acquisition();
    }
    is_running_ = false;
    timer_->stop();
    emit runningChanged(false);
}

void OscilloscopeController::fail_service_connection(const QString& reason) {
    detach_service();
    service_status_ = service_error_ = reason;
    service_config_ = {};
    clear_service_samples();
    generator_state_origin_ = "unknown";
    emit serviceChanged();
    emit generatorStateChanged();
}

void OscilloscopeController::clear_service_samples() {
    preview_revision_.clear();
    display_sample_rate_hz_ = 0.0;
    {
        std::lock_guard lock(data_mutex_);
        latest_batch_ = {}; local_history_last_.reset();
        service_display_ = {};
        service_analysis_has_transforms_ = false;
        service_display_positions_ = {};
        service_source_span_ = {};
    }
    stats_ = {};
    refresh_replay_analysis();
    if (!diagnostic_text_.isEmpty()) {
        diagnostic_text_.clear();
        emit diagnosticTextChanged(diagnostic_text_);
    }
    emit dataUpdated();
    emit measurementsUpdated();
}

void OscilloscopeController::detach_service() {
    timer_->stop();
    service_reply_timer_->stop();
    pending_ = {}; deferred_.clear(); service_error_.clear();
    service_capture_generation_.clear();
    {
        const QSignalBlocker blocker(&service_);
        service_.abort();
    }
    is_running_ = false;
    if (generator_request_pending_) {
        generator_request_pending_ = false;
        generator_state_origin_ = "unknown";
        generator_last_error_ = tr("Operação do gerador interrompida. Estado remoto desconhecido.");
        emit generatorStateChanged();
    }
    emit runningChanged(false);
}

void OscilloscopeController::configureService(const QString& device, int channels, int rate) {
    service_request({{"op", "configure"}, {"device", device}, {"channels", channels},
                     {"rate", rate}, {"storage", "volts"}, {"mode", "triggered"}});
}

double OscilloscopeController::usbChannelRate(const QString& mode, int rate, int mask) const {
    if (mask < 1 || mask > 255 || rate < 0 || size_t(rate) >= core::selectable_sample_rates.size()) return 0;
    const auto acquisition = mode == "scan" ? core::AcquisitionMode::Scan :
        mode == "roll" ? core::AcquisitionMode::Roll : core::AcquisitionMode::Triggered;
    const auto code = core::selectable_sample_rates[rate];
    if (!protocol::supports_usb_rate(acquisition, code)) return 0;
    return service::configured_channel_rate_hz("usb", acquisition, code, std::popcount(static_cast<unsigned>(mask)));
}

QVariantList OscilloscopeController::serviceRateOptions(const QString& device, const QString& mode, int preTrigger) const {
    const bool usb = device == "usb";
    const auto acquisition = mode == "scan" ? core::AcquisitionMode::Scan :
        mode == "roll" ? core::AcquisitionMode::Roll : core::AcquisitionMode::Triggered;
    QVariantList options;
    if (preTrigger < 0)
        preTrigger = device == service_device_ && mode == service_mode() ? service_config_.value("pre_trigger_percent").toInt(50) : 50;
    for (size_t i = 0; i < core::selectable_sample_rates.size(); ++i) {
        const auto code = core::selectable_sample_rates[i];
        if (usb ? !protocol::supports_usb_rate(acquisition, code)
                : (mode == "scan" || code == core::SampleRateCode::Rate_Roll)) continue;
        if (i == 0 && usb && preTrigger != 50) continue;
        const bool words = usb && mode != "triggered";
        const double hz = words ? protocol::continuous_word_rate_hz(acquisition, code) :
            usb ? protocol::triggered_aggregate_rate_hz(code) : core::aggregate_sample_rate_hz(code);
        const double scale = words ? 1 : hz >= 1e6 ? 1e6 : hz >= 1000 ? 1000 : 1;
        const QString unit = words ? tr(" palavras/s") : scale == 1e6 ? " MSa/s" : scale == 1000 ? " kSa/s" : " Sa/s";
        options.append(QVariantMap{{"id", static_cast<int>(i)}, {"hz", hz},
            {"label", QLocale().toString(hz / scale, 'g', 6) + unit}});
    }
    return options;
}

void OscilloscopeController::configureServiceMask(const QString& device, int mask, int rate, const QString& mode,
                                                 const QJsonObject& settings) {
    if (mask < 1 || mask > 255 || service_config_.isEmpty()) return;
    const auto selected_mode = mode.isEmpty() ? (device == service_device_ ? service_mode() : QString("triggered")) : mode;
    QJsonObject config = device == service_device_ ? service_config_ :
        QJsonObject{{"mode", "triggered"}, {"storage", "volts"}};
    config["op"] = "configure";
    config["device"] = device;
    config["mode"] = selected_mode;
    if (device == "usb" && (config.contains("channel_ranges") || settings.contains("channel_ranges"))) {
        auto ranges = settings.value("channel_ranges").toObject(config.value("channel_ranges").toObject());
        for (int ch = 1; ch <= 8; ++ch) {
            const auto key = QString::number(ch);
            if (!(mask & (1 << (ch - 1))) || ranges.value(key) == "20V") ranges.remove(key);
        }
        config["channel_ranges"] = ranges;
    }
    if (device != "usb") config.remove("channel_ranges");
    if (device == "usb" && settings.contains("storage")) config["storage"] = settings.value("storage");
    if (device == "usb" && selected_mode == "triggered") {
        for (const auto field : {"trigger", "trigger_edge", "trigger_channel", "trigger_level_volts", "pre_trigger_percent"})
            if (settings.contains(field)) config[field] = settings.value(field);
    }
    const int source = config.value("trigger_channel").toInt();
    if (selected_mode != "triggered" || source < 1 || source > 8 || !(mask & (1 << (source - 1))))
        config.remove("trigger_channel");
    if (selected_mode != "triggered") {
        config.remove("trigger");
        config.remove("trigger_edge");
        config.remove("trigger_level_volts");
        config.remove("pre_trigger_percent");
    }
    config["channel_mask"] = mask;
    config["rate"] = rate;
    service_request(config);
}

void OscilloscopeController::request_service_acquisition(const QString& op) {
    QJsonObject request{{"op", op}};
    if (recording_segment_mib_ > 0)
        request["rotate_bytes"] = qint64(recording_segment_mib_) * 1024 * 1024;
    if (recording_segment_seconds_ > 0)
        request["rotate_seconds"] = recording_segment_seconds_;
    if (recording_disk_reserve_mib_ >= 0)
        request["disk_reserve_bytes"] = qint64(recording_disk_reserve_mib_) * 1024 * 1024;
    if (recording_sync_on_close_) request["sync_on_close"] = true;
    if (recording_flush_ms_ > 0) request["flush_ms"] = recording_flush_ms_;
    service_request(request);
}

void OscilloscopeController::service_request(const QJsonObject& request) {
    if (!service_ready()) return;
    const auto op = request.value("op").toString();
    if (!pending_.isEmpty()) {
        if (op == "latest") return;
        if (!deferred_.isEmpty() && op == "configure" && deferred_.last().value("op") == op)
            deferred_.removeLast();
        const auto& last = deferred_.isEmpty() ? pending_ : deferred_.last();
        if (last != request) deferred_.append(request);
        return;
    }
    if (op == "configure" && !request.contains("_preset") && request.value("device") == service_device_) {
        auto settings = request;
        settings.remove("op");
        settings.remove("device");
        auto confirmed = service_config_;
        if (service_device_ != "usb") confirmed.remove("channel_ranges");
        if (settings == confirmed) return;
    }
    if (op != "latest") service_error_.clear();
    auto message = request;
    message.remove("_preset");
    message.remove("_procedure");
    if (op == "latest") {
        message["include_analysis_samples"] = true;
        const bool roll = service_mode() == "roll";
        const int points = roll && fft_enabled_ && fft_size_ > 4096 ? fft_size_ : 0;
        if (roll) message["analysis_blocks"] = points ? service::max_analysis_blocks : 4;
        if (points) message["analysis_points"] = points;
        if (requested_analysis_points_ != points) {
            requested_analysis_points_ = points;
            preview_revision_.clear();
        }
        message["include_preview_positions"] = true;
        if (!preview_revision_.isEmpty()) message["if_preview_revision"] = preview_revision_;
    }
    message["v"] = 1;
    pending_ = request;
    service_reply_timer_->start();
    service_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

bool OscilloscopeController::request_service_generator(const QJsonObject& request) {
    if (generator_request_pending_) return false;
    if (!service_ready()) {
        generator_last_error_ = tr("Serviço desconectado");
        emit generatorStateChanged();
        return false;
    }
    generator_request_pending_ = true;
    generator_last_error_.clear();
    service_request(request);
    emit generatorStateChanged();
    return true;
}

void OscilloscopeController::service_reply() {
    if (!service_.canReadLine()) {
        if (service_.bytesAvailable() >= static_cast<qint64>(service::max_reply_bytes))
            fail_service_connection(tr("Resposta inválida do serviço"));
        return;
    }
    service_reply_timer_->stop();
    const auto reply = QJsonDocument::fromJson(service_.readLine()).object();
    const bool generator_reply = pending_.value("op").toString().startsWith("generator_");
    const auto discard_deferred_acquisition = [this] {
        for (qsizetype i = 0; i < deferred_.size();) {
            const auto op = deferred_.at(i).value("op").toString();
            if (op == "configure") break;
            if (op == "start" || op == "arm_single") deferred_.removeAt(i);
            else ++i;
        }
    };
    if (reply.value("v").toInt() != 1 || !reply.value("ok").toBool()) {
        if (pending_.value("op") == "configure") discard_deferred_acquisition();
        service_error_ = reply.value("error").toString(tr("Resposta inválida do serviço"));
        service_status_ = service_error_;
        if (pending_.value("op") == "configure_history") emit historyTelemetryChanged();
        if (generator_reply) {
            generator_last_error_ = service_error_;
            generator_state_origin_ = "unknown";
        }
    } else {
        const auto generation = reply.value("capture_generation").toString();
        if (!generation.isEmpty() && generation != service_capture_generation_) {
            service_capture_generation_ = generation;
            clear_service_samples();
        }
        const QString state = reply.value("state").toString();
        if (!state.isEmpty()) {
            const bool producing = state == "recording" || state == "acquiring";
            const int interval = producing ? 50 : 150;
            if (timer_->interval() != interval) timer_->setInterval(interval);
        }
        const auto detail = reply.value("error").toString();
        service_status_ = !detail.isEmpty() ? detail : (service_error_.isEmpty() ? state : service_error_);
        QString gap;
        if (reply.value("recovering_usb").toBool()) gap = tr("Leitura interrompida. Aguardando dados do USB…");
        else if (reply.contains("gap_pending_sequence"))
            gap = tr("Leitura interrompida na sequência %1, sem retomada.").arg(reply.value("gap_pending_sequence").toString());
        else if (reply.contains("gap_expected_sequence"))
            gap = tr("Lacuna: esperada sequência %1, retomada em %2").arg(reply.value("gap_expected_sequence").toString(),
                reply.value("gap_resumed_sequence").toString());
        const auto opcode = reply.value("gap_usb_opcode").toInt(-1);
        const auto direction = reply.value("gap_usb_direction").toString();
        if (!gap.isEmpty() && opcode >= 0 && opcode <= 255 && (direction == "IN" || direction == "OUT"))
            gap += tr(" · USB 0x%1 %2").arg(QString::number(opcode, 16).toUpper(), direction);
        if (!gap.isEmpty() && !reply.contains("gap_pending_sequence")) {
            bool valid_recovery_time = false;
            const auto recovery_ns = reply.value("gap_host_recovery_ns").toString().toULongLong(&valid_recovery_time);
            if (valid_recovery_time)
                gap += tr(" · retomada USB em %L1 ms (host)").arg(recovery_ns / 1'000'000.0, 0, 'f', 1);
        }
        if (gap != replay_position_) {
            if (reply.contains("gap_pending_sequence")) clear_service_samples();
            replay_position_ = gap;
            emit replayPositionChanged();
        }
        if (reply.contains("history_bytes")) {
            const auto reported = std::tuple{
                reply.value("history_retained_bytes").toString(reply.value("history_bytes").toString()).toLongLong(),
                reply.value("history_budget_bytes").toString().toLongLong(),
                reply.value("history_blocks").toString().toInt(),
                reply.value("history_duration_sec").toDouble()};
            auto current = std::tie(history_used_bytes_, history_budget_bytes_, history_blocks_count_, history_duration_sec_);
            if (current != reported || pending_.value("op") == "configure_history") {
                current = reported;
                emit historyTelemetryChanged();
            }
        }
        service_device_ = reply.value("device").toString();
        recording_manifest_ = reply.value("manifest").toString();
        const int old_mask = service_channel_mask();
        const auto old_trigger = std::tuple{trigger_channel(), trigger_level(), trigger_slope()};
        int mask = reply.value("channel_mask").toInt();
        const int count = reply.value("channels").toInt();
        if (!mask && count >= 1 && count <= 8) mask = (1 << count) - 1;
        service_config_ = {{"channel_mask", mask}, {"rate", reply.value("rate")},
                           {"mode", reply.value("mode")}, {"storage", reply.value("storage")}};
        for (const auto field : {"trigger", "trigger_edge", "trigger_channel", "trigger_level_volts", "pre_trigger_percent", "channel_ranges"})
            if (reply.contains(field)) service_config_[field] = reply.value(field);
        if (old_trigger != std::tuple{trigger_channel(), trigger_level(), trigger_slope()})
            emit triggerConfigChanged();
        service_hidden_mask_ &= mask;
        for (int ch = 0; ch < 8; ++ch)
            if ((old_mask ^ mask) & (1 << ch)) emit channelConfigChanged(ch);
        const bool active = state == "starting" || state == "recording" || state == "stopping" || state == "acquiring" || state == "armed";
        if (active != is_running_) { is_running_ = active; emit runningChanged(active); }
        const auto acq = reply.value("acquisition_state").toString();
        if (!acq.isEmpty() && acq != acquisition_state_) {
            acquisition_state_ = acq;
            emit acquisitionStateChanged(acquisition_state_);
        }
        const bool rec = reply.value("recording").toBool();
        if (rec != is_recording_) {
            is_recording_ = rec;
            emit recordingChanged(is_recording_);
        }
        if (reply.contains("generator_running")) {
            const bool gen_run = reply.value("generator_running").toBool();
            const bool gen_cfg = reply.value("generator_configured").toBool();
            const QString gen_orig = reply.value("generator_state_origin").toString();
            const QString gen_err = reply.value("generator_error").toString();
            bool changed = false;
            if (generator_running_ != gen_run) {
                generator_running_ = gen_run;
                changed = true;
            }
            if (generator_configured_ != gen_cfg) {
                generator_configured_ = gen_cfg;
                changed = true;
            }
            if (generator_state_origin_ != gen_orig) {
                generator_state_origin_ = gen_orig;
                changed = true;
            }
            if (generator_last_error_ != gen_err) {
                generator_last_error_ = gen_err;
                changed = true;
            }
            const bool uncertain = reply.value("generator_output_uncertain").toBool();
            if (generator_output_uncertain_ != uncertain) {
                generator_output_uncertain_ = uncertain;
                changed = true;
            }
            const int backend_points = reply.value("generator_points").toInt();
            const double backend_step_us = gen_cfg ? reply.value("generator_period_us").toDouble() : 0;
            if (generator_backend_points_ != backend_points || generator_backend_step_us_ != backend_step_us) {
                generator_backend_points_ = backend_points;
                generator_backend_step_us_ = backend_step_us;
                changed = true;
            }
            if (changed) emit generatorStateChanged();
        }
        if (reply.contains("readback_pattern")) {
            const auto points = reply.value("readback_pattern").toArray();
            const bool valid = !points.isEmpty() &&
                points.size() <= static_cast<qsizetype>(generator::DigitalPatternModel::kMaxPoints) &&
                points.size() == reply.value("readback_points").toInt(-1) &&
                std::all_of(points.cbegin(), points.cend(), [](const QJsonValue& value) {
                    const int byte = value.toInt(-1);
                    return byte >= 0 && byte <= 255;
                });
            if (valid) {
                {
                    std::lock_guard lock(generator_mutex_);
                    generator_pattern_.set_point_count(static_cast<size_t>(points.size()));
                    for (qsizetype i = 0; i < points.size(); ++i)
                        generator_pattern_.set_point_mask(static_cast<size_t>(i),
                            static_cast<uint8_t>(points.at(i).toInt()));
                }
                emit generatorPatternChanged();
            } else {
                generator_state_origin_ = "unknown";
                generator_last_error_ = tr("Tabela de retorno do gerador inválida");
                emit generatorStateChanged();
            }
        }
        if (reply.contains("readback_supported")) {
            generator_readback_supported_ = reply.value("readback_supported").toBool();
            emit generatorStateChanged();
        }
        if (const auto preset = pending_.value("_preset").toString(); !preset.isEmpty()) {
            if (reply.value("device") == pending_.value("device") && reply.value("mode") == pending_.value("mode") &&
                reply.value("rate") == pending_.value("rate") && reply.value("channel_mask") == pending_.value("channel_mask") &&
                reply.value("storage") == pending_.value("storage") &&
                reply.value("channel_probes").toObject() == pending_.value("channel_probes").toObject() &&
                reply.value("channel_inverts").toObject() == pending_.value("channel_inverts").toObject() &&
                std::ranges::all_of(std::array{"channel_ranges", "trigger", "trigger_edge", "trigger_channel",
                                     "trigger_level_volts", "pre_trigger_percent"}, [&](const char* field) {
                    return !pending_.contains(field) || reply.value(field) == pending_.value(field);
                }) && apply_confirmed_preset(preset)) {
                active_procedure_id_ = pending_.value("_procedure").toString();
            } else {
                service_status_ = service_error_ = tr("O serviço não confirmou a configuração do preset");
                discard_deferred_acquisition();
            }
        }
        const auto data = reply.value("latest").toArray();
        if (data.size() == 8 && !reply.contains("gap_pending_sequence")) {
            preview_revision_ = reply.value("preview_revision").toString();
            core::SampleBatch batch;
            std::array<std::vector<float>, 8> display;
            std::array<std::vector<double>, 8> positions;
            std::array<double, 8> source_spans{};
            const bool positioned = reply.contains("preview_sample_indices") || reply.contains("preview_source_points");
            const auto indexes = reply.value("preview_sample_indices").toArray();
            const auto source_points = reply.value("preview_source_points").toArray();
            if (positioned && (indexes.size() != 8 || source_points.size() != 8)) {
                fail_service_connection(tr("Resposta inválida do serviço"));
                return;
            }
            batch.sequence_id = reply.value("sequence").toString().toULongLong();
            batch.timestamp_seconds = reply.value("time").toDouble();
            batch.sample_rate_hz = reply.value("sample_rate_hz").toDouble();
            const auto source = reply.value("signal_source").toInt(-1);
            if (source >= 0 && source <= static_cast<int>(core::SignalSource::MathChannel))
                batch.source = static_cast<core::SignalSource>(source);
            else if (service_device_ == "sim") batch.source = core::SignalSource::Simulated;
            else if (service_device_ == "replay") batch.source = core::SignalSource::RecordingReplay;
            display_sample_rate_hz_ = reply.contains("display_sample_rate_hz") ?
                                      reply.value("display_sample_rate_hz").toDouble() : 0.0;
            for (int ch = 0; ch < 8; ++ch) {
                const auto values = data[ch].toArray();
                if (values.size() > 512) { fail_service_connection(tr("Resposta inválida do serviço")); return; }
                for (const auto value : values)
                    display[ch].push_back(static_cast<float>(
                        value.toDouble(std::numeric_limits<double>::quiet_NaN())));
                if (!positioned) continue;
                const auto offsets = indexes[ch].toArray();
                const auto points = source_points[ch].toInt(-1);
                if (!indexes[ch].isArray() || offsets.size() != values.size() || points < offsets.size() ||
                    points > static_cast<int>(service::Preview::measurement_points)) {
                    fail_service_connection(tr("Resposta inválida do serviço"));
                    return;
                }
                if (points > 0 && batch.sample_rate_hz > 0.0)
                    source_spans[ch] = double(std::max(1, points - 1)) / batch.sample_rate_hz;
                positions[ch].reserve(offsets.size());
                int previous = -1;
                for (const auto offset : offsets) {
                    const int sample = offset.toInt(-1);
                    if (sample < 0 || sample < previous || sample >= points) {
                        fail_service_connection(tr("Resposta inválida do serviço"));
                        return;
                    }
                    positions[ch].push_back(points > 1 ? double(sample) / (points - 1) : 0.0);
                    previous = sample;
                }
            }
            const auto analysis = reply.value("analysis_f32le").toArray();
            const auto units = reply.value("analysis_units").toArray();
            const auto transforms = reply.value("analysis_transforms").toArray();
            const bool has_analysis = reply.contains("analysis_f32le");
            if (has_analysis && (analysis.size() != 8 || units.size() != 8)) {
                fail_service_connection(tr("Resposta inválida do serviço"));
                return;
            }
            if (has_analysis) {
                const auto timeQuality = reply.value("analysis_time_quality").toInt(
                    static_cast<int>(core::TimeQuality::InterpolatedOrInferred));
                batch.time_quality = timeQuality >= 0 && timeQuality <= static_cast<int>(core::TimeQuality::Unknown)
                    ? static_cast<core::TimeQuality>(timeQuality) : core::TimeQuality::Unknown;
                bool hostTimeValid = false;
                const auto hostTime = reply.value("analysis_host_time_ns").toString().toULongLong(&hostTimeValid);
                if (hostTimeValid) batch.host_timestamp_ns = hostTime;
                if (reply.value("analysis_time").isDouble())
                    batch.timestamp_seconds = reply.value("analysis_time").toDouble();
                bool firstSequenceValid = false;
                const auto firstSequence = reply.value("analysis_first_sequence").toString().toULongLong(&firstSequenceValid);
                if (firstSequenceValid && firstSequence <= batch.sequence_id)
                    batch.sequence_id = firstSequence;
                batch.session_id = reply.value("analysis_session_id").toString().toStdString();
                batch.configuration_segment_id = reply.value("analysis_configuration_segment").toString().toUInt();
                batch.has_discontinuity = reply.value("analysis_gap_before").toBool();
                if (batch.has_discontinuity)
                    batch.gap_duration_ns = reply.value("analysis_gap_duration_ns").toString().toULongLong();
                for (int ch = 0; ch < 8; ++ch) {
                    const int unit = units[ch].toInt(-1);
                    if (!analysis[ch].isString() || unit < 0 ||
                        unit > static_cast<int>(core::PhysicalUnit::VoltsSquared)) {
                        fail_service_connection(tr("Resposta inválida do serviço"));
                        return;
                    }
                    const auto encoded = analysis[ch].toString().toLatin1();
                    const auto bytes = QByteArray::fromBase64Encoding(encoded, QByteArray::AbortOnBase64DecodingErrors);
                    if (!bytes || bytes.decoded.size() % 4 || bytes.decoded.size() > static_cast<qsizetype>(service::Preview::measurement_points * 4)) {
                        fail_service_connection(tr("Resposta inválida do serviço"));
                        return;
                    }
                    auto& channel = batch.channels[ch];
                    static_assert(sizeof(float) == sizeof(uint32_t));
                    channel.resize(bytes.decoded.size() / sizeof(float));
                    if (!channel.empty()) {
                        std::memcpy(channel.data(), bytes.decoded.constData(), bytes.decoded.size());
                    }
                    if constexpr (std::endian::native != std::endian::little) {
                        for (auto& sample : channel) {
                            sample = std::bit_cast<float>(std::byteswap(std::bit_cast<uint32_t>(sample)));
                        }
                    }
                    auto& transform = batch.transforms[ch];
                    transform.unit = static_cast<core::PhysicalUnit>(unit);
                    if (transforms.size() != 8) continue;
                    const auto metadata = transforms.at(ch).toObject();
                    transform.probe_attenuation = metadata.value("probe_attenuation").toDouble(transform.probe_attenuation);
                    transform.cal_gain = metadata.value("cal_gain").toDouble(transform.cal_gain);
                    transform.cal_zero = metadata.value("cal_zero").toDouble(transform.cal_zero);
                    transform.v_per_lsb = metadata.value("v_per_lsb").toDouble(transform.v_per_lsb);
                    transform.cal_offset = metadata.value("cal_offset").toDouble(transform.cal_offset);
                    transform.inverted = metadata.value("inverted").toBool(transform.inverted);
                    batch.channel_skew_ns[ch] = metadata.value("channel_skew_ns").toDouble();
                }
            }
            {
                std::lock_guard lock(data_mutex_);
                service_display_ = std::move(display);
                service_analysis_has_transforms_ = has_analysis && transforms.size() == 8;
                service_display_positions_ = std::move(positions);
                service_source_span_ = source_spans;
            }
            const auto measurements = reply.value("measurements").toArray();
            if (has_analysis) {
                update_channel_measurements(batch);
                refresh_automotive_analysis(batch);
            } else if (measurements.size() == 8) {
                for (int ch = 0; ch < 8; ++ch) {
                    const auto m = measurements[ch].toObject();
                    const auto unavailable = std::numeric_limits<float>::quiet_NaN();
                    auto value = [&](const char* field) { return static_cast<float>(m.value(field).toDouble(unavailable)); };
                    const bool valid = !m.isEmpty();
                    const int unit = m.value("unit").toInt(-1);
                    if (unit >= 0 && unit <= static_cast<int>(core::PhysicalUnit::VoltsSquared))
                        batch.transforms[ch].unit = static_cast<core::PhysicalUnit>(unit);
                    const float freq = value("frequency");
                    const bool freq_valid = valid && std::isfinite(freq) && freq > 0.0f;
                    core::ChannelStatistics s{};
                    s.min_volts = value("min");
                    s.max_volts = value("max");
                    s.vpp_volts = m.value("vpp").toDouble(unavailable);
                    s.mean_volts = value("mean");
                    s.rms_volts = value("rms");
                    s.vamp_volts = s.top_volts = s.base_volts = s.mid_volts = unavailable;
                    s.estimated_freq_hz = freq;
                    s.valid = valid;
                    s.freq_valid = freq_valid;
                    stats_[ch] = s;
                }
            } else {
                stats_ = {};
            }
            if (!has_analysis) {
                { std::lock_guard lock(data_mutex_); latest_batch_ = std::move(batch); }
                refresh_replay_analysis();
            }
            emit dataUpdated();
            emit measurementsUpdated();
        }
    }
    emit serviceChanged();
    pending_ = {};
    if (generator_reply) {
        generator_request_pending_ = false;
        emit generatorStateChanged();
    }
    while (pending_.isEmpty() && !deferred_.isEmpty())
        service_request(deferred_.takeFirst());
}

void OscilloscopeController::single() {
    if (replay_index_cancel_ || scope_csv_loaded_ || replay_drc_) return;
    if (mode_ == 2) {
        request_service_acquisition("arm_single");
        return;
    }
    if (can_export_replay()) {
        stop();
        if (gap_neighbor_ && gap_neighbor_->showing_before) showGapNeighbor();
        else advance_replay();
        return;
    }
    if (sim_device_) {
        sync_synthetic_channels();
        sim_device_->set_single_shot(true);
        (void)sim_device_->start_acquisition(core::AcquisitionMode::Triggered);
        is_running_ = true;
        acquisition_state_ = "armed";
        emit runningChanged(true);
        emit acquisitionStateChanged(acquisition_state_);
    }
}

void OscilloscopeController::cancelAcquisition() {
    if (mode_ == 2) {
        service_request({{"op", "cancel"}});
    } else {
        stop();
    }
    acquisition_state_ = "ready";
    emit acquisitionStateChanged(acquisition_state_);
}

void OscilloscopeController::set_mode(int mode) {
    if (mode_ == mode || mode < 0 || mode > 2) return;
    if (mode_ == 2) detach_service();
    else stop();
    {
        std::lock_guard lock(data_mutex_);
        latest_batch_ = {}; local_history_last_.reset();
        service_display_ = {};
        service_analysis_has_transforms_ = false;
        service_display_positions_ = {};
        service_source_span_ = {};
    }
    mode_ = mode;
    scope_csv_loaded_ = false;
    generator_output_uncertain_ = false;
    generator_backend_points_ = 0;
    generator_backend_step_us_ = 0;
    generator_state_origin_ = "unknown";
    emit generatorStateChanged();
    display_sample_rate_hz_ = 0.0;
    refresh_replay_analysis();
    replay_stop_.request_stop();
    cancel_replay_index();
    replay_reader_.reset();
    replay_index_.reset();
    replay_drc_.reset();
    emit replayOverviewChanged();
    gap_neighbor_.reset();
    replay_position_.clear();
    emit replayPositionChanged();
    service_config_ = {};
    service_hidden_mask_ = 0;
    emit triggerConfigChanged();
    for (int ch = 0; ch < 8; ++ch) emit channelConfigChanged(ch);

    if (mode_ == 0) {
        // Sintético
        sim_device_->use_synthetic_mode(true);
        current_preset_name_ = "Padrão (Senoides Sintéticas)";
        current_amr_file_ = "";
        emit currentPresetNameChanged(current_preset_name_);
        emit currentAmrFileChanged(current_amr_file_);
        start();
    } else if (mode_ == 1) {
        // Modo Replay (aguarda arquivo)
    } else if (mode_ == 2) {
        start(); // attach to the existing session; only an explicit start begins recording
    }

    emit modeChanged(mode_);
}

void OscilloscopeController::set_timebase_index(int index) {
    if (index < 0 || index >= TIMEBASE_LABELS.size()) return;
    timebase_index_ = index;
    if (sim_device_ && mode_ != 2) {
        auto rate = core::selectable_sample_rates[index];
        (void)sim_device_->configure_sample_rate(rate);
    }
    emit timebaseIndexChanged(timebase_index_);
}

QString OscilloscopeController::timebase_string() const {
    if (timebase_index_ >= 0 && timebase_index_ < TIMEBASE_LABELS.size()) {
        return TIMEBASE_LABELS[timebase_index_];
    }
    return "Desconhecido";
}

int OscilloscopeController::trigger_channel() const {
    if (mode_ != 2) return trigger_channel_;
    const auto mask = static_cast<unsigned>(service_channel_mask());
    if (!mask || !service_config_.contains("trigger")) return -1;
    return service_config_.value("trigger_channel").toInt(std::countr_zero(mask) + 1) - 1;
}

double OscilloscopeController::trigger_level() const {
    return mode_ == 2 ? service_config_.value("trigger_level_volts").toDouble() : trigger_level_;
}

int OscilloscopeController::trigger_slope() const {
    return mode_ == 2 ? int(service_config_.value("trigger_edge") == "falling") : trigger_slope_;
}

void OscilloscopeController::set_trigger_channel(int ch) {
    if (mode_ != 2 && ch >= 0 && ch < 8 && ch != trigger_channel_) {
        trigger_channel_ = ch;
        emit triggerConfigChanged();
    }
}

void OscilloscopeController::set_trigger_level(double level) {
    if (mode_ == 2 || !std::isfinite(level) || level == trigger_level_) return;
    trigger_level_ = level;
    emit triggerConfigChanged();
}

void OscilloscopeController::set_trigger_slope(int slope) {
    if (mode_ == 2 || slope == trigger_slope_) return;
    trigger_slope_ = slope;
    emit triggerConfigChanged();
}

bool OscilloscopeController::isChannelActive(int ch) const {
    if (mode_ == 2 && ch >= 0 && ch < 8)
        return (service_channel_mask() & ~service_hidden_mask_ & (1 << ch)) != 0;
    if (ch >= 0 && ch < 8) return channels_[ch].active;
    return false;
}

void OscilloscopeController::setChannelActive(int ch, bool active) {
    if (mode_ == 2) {
        if (ch >= 0 && ch < 8 && (service_channel_mask() & (1 << ch)) && isChannelActive(ch) != active) {
            if (active) service_hidden_mask_ &= ~(1 << ch);
            else service_hidden_mask_ |= 1 << ch;
            emit channelConfigChanged(ch);
        }
        return;
    }
    if (ch >= 0 && ch < 8 && channels_[ch].active != active) {
        channels_[ch].active = active;
        sync_synthetic_channels();
        emit channelConfigChanged(ch);
    }
}

void OscilloscopeController::sync_synthetic_channels() {
    if (mode_ != 0 || !sim_device_) return;
    uint8_t mask = 0;
    for (size_t ch = 0; ch < channels_.size(); ++ch)
        if (channels_[ch].active) mask |= 1u << ch;
    sim_device_->set_enabled_channels(mask);
}

double OscilloscopeController::getChannelVoltDiv(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].volt_div;
    return 1.0;
}

void OscilloscopeController::setChannelVoltDiv(int ch, double voltDiv) {
    if (ch >= 0 && ch < 8 && std::isfinite(voltDiv) && voltDiv > 0.0) {
        channels_[ch].volt_div = voltDiv;
        emit channelConfigChanged(ch);
    }
}

double OscilloscopeController::getChannelOffset(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].offset_volts;
    return 0.0;
}

void OscilloscopeController::setChannelOffset(int ch, double offset) {
    if (ch >= 0 && ch < 8 && std::isfinite(offset)) {
        channels_[ch].offset_volts = offset;
        emit channelConfigChanged(ch);
    }
}

QString OscilloscopeController::getChannelProbe(int ch) const {
    if (ch >= 0 && ch < 8) return QString::fromStdString(channels_[ch].profile.probe.name);
    return "1X (Direta)";
}

void OscilloscopeController::setChannelProbe(int ch, const QString& probeName) {
    if (ch < 0 || ch >= 8) return;
    auto ptype = calibration::probe_type_from_string(probeName.toStdString());
    if (!ptype) return;
    auto spec = calibration::get_standard_probe(*ptype);
    channels_[ch].probe_type = *ptype;
    channels_[ch].profile.probe = spec;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch].probe_attenuation = spec.scale_factor;
            latest_batch_.transforms[ch].unit = spec.unit;
        }
    }
    emit channelConfigChanged(ch);
    emit triggerConfigChanged();
}

bool OscilloscopeController::isChannelInverted(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].inverted;
    return false;
}

void OscilloscopeController::setChannelInverted(int ch, bool inverted) {
    if (ch < 0 || ch >= 8 || channels_[ch].inverted == inverted) return;
    channels_[ch].inverted = inverted;
    channels_[ch].profile.inverted = inverted;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch].inverted = inverted;
        }
    }
    emit channelConfigChanged(ch);
    emit triggerConfigChanged();
}

QString OscilloscopeController::getChannelUnit(int ch) const {
    if (ch >= 0 && ch < 8) {
        std::lock_guard lock(data_mutex_);
        const bool use_batch_unit = (mode_ == 2 && stats_[ch].valid) ||
            (latest_batch_.source == core::SignalSource::RecordingReplay && latest_batch_.has_voltage_samples(ch));
        const auto unit = use_batch_unit
            ? latest_batch_.transforms[ch].unit : channels_[ch].profile.probe.unit;
        const auto symbol = core::to_string(unit);
        return QString::fromUtf8(symbol.data(), symbol.size());
    }
    return "V";
}

QVariantList OscilloscopeController::getAvailableProbes() const {
    QVariantList list;
    for (const auto& probe : calibration::standard_probes()) {
        QJsonObject obj;
        obj["name"] = QString::fromStdString(probe.name);
        obj["type"] = QString::fromLatin1(calibration::to_string(probe.type).data());
        obj["scale"] = probe.scale_factor;
        obj["unit"] = QString::fromUtf8(core::to_string(probe.unit).data());
        obj["is_current_clamp"] = probe.is_current_clamp;
        list.append(obj);
    }
    return list;
}

void OscilloscopeController::tareChannel(int ch) {
    if (ch < 0 || ch >= 8) return;
    const float current_mean = stats_[ch].mean_volts;
    channels_[ch].profile.user_zero_offset -= current_mean;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch].cal_offset -= current_mean;
        }
    }
    emit channelConfigChanged(ch);
}

QJsonObject OscilloscopeController::getChannelCalibrationProfile(int ch) const {
    if (ch < 0 || ch >= 8) return {};
    auto j11 = channels_[ch].profile.to_json();
    return QJsonDocument::fromJson(QByteArray::fromStdString(j11.dump())).object();
}

bool OscilloscopeController::applyChannelCalibrationProfile(int ch, const QJsonObject& profileJson) {
    if (ch < 0 || ch >= 8) return false;
    std::string err;
    const auto j11 = json11::Json::parse(QJsonDocument(profileJson).toJson(QJsonDocument::Compact).toStdString(), err);
    if (!err.empty() || !j11.is_object()) return false;
    auto parsed = calibration::CalibrationProfile::from_json(j11);
    if (!parsed) return false;

    channels_[ch].profile = *parsed;
    channels_[ch].inverted = parsed->inverted;
    channels_[ch].probe_type = parsed->probe.type;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch] = parsed->to_transform();
        }
    }
    emit channelConfigChanged(ch);
    emit triggerConfigChanged();
    return true;
}

void OscilloscopeController::setChannelCustomProbe(int ch, const QString& name, double scale, const QString& unit, double userOffset) {
    if (ch < 0 || ch >= 8 || scale <= 0.0) return;
    calibration::ProbeSpec spec;
    spec.type = calibration::ProbeType::Custom;
    spec.name = name.toStdString();
    spec.scale_factor = static_cast<float>(scale);
    spec.unit = (unit == "A" || unit == "mA") ? core::PhysicalUnit::Amperes : core::PhysicalUnit::Volts;
    spec.is_current_clamp = (unit == "A" || unit == "mA");
    spec.max_physical_range = 1000.0f;

    channels_[ch].profile.probe = spec;
    channels_[ch].profile.user_zero_offset = static_cast<float>(userOffset);
    channels_[ch].probe_type = calibration::ProbeType::Custom;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch].probe_attenuation = spec.scale_factor;
            latest_batch_.transforms[ch].unit = spec.unit;
            latest_batch_.transforms[ch].cal_offset = static_cast<float>(userOffset);
        }
    }
    emit channelConfigChanged(ch);
    emit triggerConfigChanged();
}

QColor OscilloscopeController::getChannelColor(int ch) const {
    if (ch < 0 || ch >= 8) return QColor(Qt::white);

    // Paletas temáticas adaptativas para bancada ensolarada ou alto contraste
    if (theme_ == "light") {
        static const std::array<QColor, 8> light_palette = {
            QColor("#B45309"), QColor("#0284C7"), QColor("#BE185D"), QColor("#15803D"),
            QColor("#C2410C"), QColor("#1D4ED8"), QColor("#7E22CE"), QColor("#334155")
        };
        return light_palette[ch];
    }
    if (theme_ == "high_contrast") {
        static const std::array<QColor, 8> hc_palette = {
            QColor("#FFFF00"), QColor("#00FFFF"), QColor("#FF00FF"), QColor("#00FF00"),
            QColor("#FF8000"), QColor("#0080FF"), QColor("#C000FF"), QColor("#FFFFFF")
        };
        return hc_palette[ch];
    }
    return channels_[ch].color;
}

QString OscilloscopeController::getMeasurement(int ch, const QString& param) const {
    if (ch < 0 || ch >= 8) return "---";
    const auto& s = stats_[ch];
    if (!s.valid) return "---";
    const QString unit = getChannelUnit(ch);
    const QString p = param.toLower();

    const QLocale loc = (language_ == "en-US") ? QLocale(QLocale::English, QLocale::UnitedStates)
                                               : (language_ == "es-ES" ? QLocale(QLocale::Spanish, QLocale::Spain)
                                                                       : QLocale(QLocale::Portuguese, QLocale::Brazil));

    auto format_time = [&loc](float t_sec) -> QString {
        if (t_sec <= 0.0f) return loc.toString(0.0, 'f', 1) + " s";
        if (t_sec >= 1.0f) return loc.toString(t_sec, 'f', 3) + " s";
        if (t_sec >= 1e-3f) return loc.toString(t_sec * 1e3f, 'f', 3) + " ms";
        if (t_sec >= 1e-6f) return loc.toString(t_sec * 1e6f, 'f', 3) + " us";
        return loc.toString(t_sec * 1e9f, 'f', 1) + " ns";
    };

    auto format_freq = [&loc](float f_hz) -> QString {
        if (f_hz >= 1e6f) return loc.toString(f_hz / 1e6f, 'f', 3) + " MHz";
        if (f_hz >= 1e3f) return loc.toString(f_hz / 1e3f, 'f', 3) + " kHz";
        return loc.toString(f_hz, 'f', 1) + " Hz";
    };

    // 12 Medidas de Nível / Tensão
    const auto format_level = [&loc, &unit](double value) -> QString {
        return std::isfinite(value) ? loc.toString(value, 'f', 2) + " " + unit : "---";
    };
    if (p == "vpp") return format_level(s.vpp_volts);
    if (p == "vmax") return format_level(s.max_volts);
    if (p == "vmin") return format_level(s.min_volts);
    if (p == "vmean") return format_level(s.mean_volts);
    if (p == "vamp") return format_level(s.vamp_volts);
    if (p == "vtop") return format_level(s.top_volts);
    if (p == "vbase") return format_level(s.base_volts);
    if (p == "vmid") return format_level(s.mid_volts);
    if (p == "vrms") return format_level(s.rms_volts);
    if (p == "vcrms" || p == "crms" || p == "cycle_rms") {
        return s.cycle_rms_valid ? loc.toString(s.cycle_rms_volts, 'f', 2) + " " + unit : "---";
    }
    if (p == "overshoot" || p == "+overshoot") {
        return s.overshoot_valid ? loc.toString(s.overshoot_percent, 'f', 1) + " %" : "---";
    }
    if (p == "preshoot" || p == "-overshoot") {
        return s.overshoot_valid ? loc.toString(s.preshoot_percent, 'f', 1) + " %" : "---";
    }

    // 8 Medidas Temporais
    if (p == "freq" || p == "frequency") {
        return s.freq_valid ? format_freq(s.estimated_freq_hz) : "---";
    }
    if (p == "period") {
        return s.freq_valid ? format_time(s.period_sec) : "---";
    }
    if (p == "rise" || p == "rise_time" || p == "risetime") {
        return s.rise_valid ? format_time(s.rise_time_sec) : "---";
    }
    if (p == "fall" || p == "fall_time" || p == "falltime") {
        return s.fall_valid ? format_time(s.fall_time_sec) : "---";
    }
    if (p == "pos_width" || p == "+width" || p == "pwidth") {
        return s.pulse_valid ? format_time(s.pos_width_sec) : "---";
    }
    if (p == "neg_width" || p == "-width" || p == "nwidth") {
        return s.pulse_valid ? format_time(s.neg_width_sec) : "---";
    }
    if (p == "pos_duty" || p == "+duty" || p == "duty") {
        return s.pulse_valid ? loc.toString(s.pos_duty_cycle, 'f', 1) + " %" : "---";
    }
    if (p == "neg_duty" || p == "-duty") {
        return s.pulse_valid ? loc.toString(s.neg_duty_cycle, 'f', 1) + " %" : "---";
    }

    return "---";
}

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

bool OscilloscopeController::request_service_preset(const QString& presetId, const QString& procedureId) {
    const auto preset = automotive::PresetDatabase::find_by_id(presetId.toStdString());
    if (!preset || !service_ready() || service_config_.isEmpty()) return false;

    const auto rate = std::ranges::find(core::selectable_sample_rates, preset->sample_rate);
    if (rate == core::selectable_sample_rates.end()) return false;
    const auto mode = preset->acquisition_mode == core::AcquisitionMode::Roll ? "roll" :
                      preset->acquisition_mode == core::AcquisitionMode::Scan ? "scan" : "triggered";
    int mask = 0;
    QJsonObject ranges, probes, inverts;
    for (size_t ch = 0; ch < preset->channel_configs.size() && ch < 8; ++ch) {
        const auto& cfg = preset->channel_configs[ch];
        if (!cfg.enabled) continue;
        mask |= 1 << ch;
        const auto key = QString::number(ch + 1);
        if (cfg.range == core::VoltageRange::Range_400mV) ranges[key] = "400mV";
        if (cfg.range == core::VoltageRange::Range_2V5) ranges[key] = "2.5V";
        if (cfg.probe_type != calibration::ProbeType::Voltage1X)
            probes[key] = QString::fromLatin1(calibration::to_string(cfg.probe_type).data());
        if (cfg.inverted) inverts[key] = true;
    }
    if (!mask) return false;

    QJsonObject request{{"op", "configure"}, {"device", service_device_}, {"mode", mode},
        {"storage", service_config_.value("storage")}, {"rate", static_cast<int>(rate - core::selectable_sample_rates.begin())},
        {"channel_mask", mask}, {"channel_probes", probes}, {"channel_inverts", inverts},
        {"_preset", presetId}, {"_procedure", procedureId}};
    if (service_device_ == "usb") {
        request["channel_ranges"] = ranges;
        if (preset->acquisition_mode == core::AcquisitionMode::Triggered) {
            const auto& trigger = preset->trigger;
            request["trigger"] = trigger.auto_trigger ? "auto" : "normal";
            request["trigger_edge"] = trigger.slope == core::TriggerSlope::Rising ? "rising" : "falling";
            request["trigger_channel"] = trigger.channel + 1;
            request["trigger_level_volts"] = trigger.level_volts;
            request["pre_trigger_percent"] = trigger.pre_trigger_percent;
        }
    }
    service_request(request);
    return true; // queued; confirmed state is committed by service_reply()
}

bool OscilloscopeController::applyPreset(const QString& presetId) {
    return mode_ == 2 ? request_service_preset(presetId) : apply_confirmed_preset(presetId);
}

bool OscilloscopeController::apply_confirmed_preset(const QString& presetId) {
    auto p = automotive::PresetDatabase::find_by_id(presetId.toStdString());
    if (!p.has_value()) return false;

    // 1. Snapshot para rollback transacional em caso de erro
    const auto backup_channels = channels_;
    const auto backup_timebase = timebase_index_;
    const auto backup_trig_ch = trigger_channel_;
    const auto backup_trig_lvl = trigger_level_;
    const auto backup_trig_slope = trigger_slope_;
    const auto backup_preset_name = current_preset_name_;
    const auto backup_diag = diagnostic_text_;

    try {
        // Service acquisition controls come from the acknowledged remote settings.
        // Preserve the local simulator and replay settings when changing a service preset.
        if (mode_ != 2) {
            // 2. Aplicar configurações de canais individuais
            const size_t preset_ch_count = p->channel_configs.size();
            for (size_t i = 0; i < 8; ++i) {
                if (i < preset_ch_count) {
                    const auto& cfg = p->channel_configs[i];
                    channels_[i].active = cfg.enabled;
                    channels_[i].volt_div = cfg.volt_div;
                    channels_[i].offset_volts = cfg.offset_volts;
                    channels_[i].probe_type = cfg.probe_type;
                    channels_[i].inverted = cfg.inverted;
                    channels_[i].profile.probe = calibration::get_standard_probe(cfg.probe_type);

                    // Atualizar escala e unidade do canal no lote sob mutex
                    {
                        std::lock_guard<std::mutex> lock(data_mutex_);
                        if (latest_batch_.source != core::SignalSource::RecordingReplay) {
                            latest_batch_.transforms[i].probe_attenuation = channels_[i].profile.probe.scale_factor;
                            latest_batch_.transforms[i].unit = channels_[i].profile.probe.unit;
                        }
                    }
                } else {
                    channels_[i].active = false;
                }
                emit channelConfigChanged(static_cast<int>(i));
            }

            // 3. Aplicar taxa de amostragem / base de tempo
            int target_tb_index = 3; // 200 kSa/s default
            for (size_t tb = 0; tb < core::selectable_sample_rates.size(); ++tb) {
                if (core::selectable_sample_rates[tb] == p->sample_rate) {
                    target_tb_index = static_cast<int>(tb);
                    break;
                }
            }
            set_timebase_index(target_tb_index);

            // 4. Aplicar trigger
            trigger_channel_ = p->trigger.channel;
            trigger_level_ = p->trigger.level_volts;
            trigger_slope_ = (p->trigger.slope == core::TriggerSlope::Rising) ? 0 : 1;
            emit triggerConfigChanged();

            // 5. Configurar hardware ou simulador
            if (sim_device_) {
                (void)sim_device_->configure_sample_rate(p->sample_rate);
                for (size_t i = 0; i < 8; ++i) {
                    core::ChannelConfig ch_cfg;
                    ch_cfg.enabled = channels_[i].active;
                    ch_cfg.range = (i < preset_ch_count) ? p->channel_configs[i].range : core::VoltageRange::Range_20V;
                    ch_cfg.probe_attenuation = channels_[i].profile.probe.scale_factor;
                    ch_cfg.offset_volts = static_cast<float>(channels_[i].offset_volts);
                    (void)sim_device_->configure_channel(static_cast<uint8_t>(i), ch_cfg);
                }
            }
        }

        // 6. Separar sobreposição de referência (G25/G26) sem interromper aquisição viva
        if (!p->reference_wfm_path.empty()) {
            auto resolved_path = automotive::PresetDatabase::resolve_reference_path(p->reference_wfm_path);
            if (resolved_path.has_value()) {
                loadReferenceAmr(QString::fromStdString(*resolved_path), 0);
            } else {
                clearReference();
            }
        } else {
            clearReference();
        }

        // 7. Atualizar identificadores e diagnóstico
        current_preset_name_ = QString::fromStdString(p->name);
        diagnostic_text_ = QString::fromStdString(p->description + "\n\nProcedimento: " + p->help_procedure);
        emit currentPresetNameChanged(current_preset_name_);
        emit diagnosticTextChanged(diagnostic_text_);

        return true;
    } catch (...) {
        // Rollback transacional
        channels_ = backup_channels;
        timebase_index_ = backup_timebase;
        trigger_channel_ = backup_trig_ch;
        trigger_level_ = backup_trig_lvl;
        trigger_slope_ = backup_trig_slope;
        current_preset_name_ = backup_preset_name;
        diagnostic_text_ = backup_diag;
        for (int i = 0; i < 8; ++i) emit channelConfigChanged(i);
        emit timebaseIndexChanged(timebase_index_);
        emit triggerConfigChanged();
        emit currentPresetNameChanged(current_preset_name_);
        emit diagnosticTextChanged(diagnostic_text_);
        return false;
    }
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

QVariantList OscilloscopeController::getPresetCategories() const {
    return QVariantList{
        "Todas as Categorias",
        "Ignição (Primária & Secundária)",
        "Atuadores e Injetores",
        "Sensores do Motor",
        "Redes de Comunicação (CAN/LIN)",
        "Carga e Partida"
    };
}

QVariantList OscilloscopeController::getPresetsForCategory(int categoryIndex) const {
    QVariantList list;
    const auto& presets = automotive::PresetDatabase::get_all_presets();

    for (const auto& p : presets) {
        bool match = (categoryIndex == 0);
        if (categoryIndex == 1 && p.category == automotive::DiagnosticCategory::Ignition) match = true;
        if (categoryIndex == 2 && p.category == automotive::DiagnosticCategory::Actuators) match = true;
        if (categoryIndex == 3 && p.category == automotive::DiagnosticCategory::Sensors) match = true;
        if (categoryIndex == 4 && p.category == automotive::DiagnosticCategory::CommunicationBus) match = true;
        if (categoryIndex == 5 && p.category == automotive::DiagnosticCategory::ChargingStarting) match = true;

        if (match) {
            QVariantMap item;
            item["id"] = QString::fromStdString(p.id);
            item["name"] = QString::fromStdString(p.name);
            item["description"] = QString::fromStdString(p.description);
            item["help_procedure"] = QString::fromStdString(p.help_procedure);
            item["channel_count"] = static_cast<int>(p.recommended_channels);
            QStringList rec_meas;
            for (const auto& m : p.recommended_measurements) {
                rec_meas.append(QString::fromStdString(m));
            }
            item["recommended_measurements"] = rec_meas;
            list.append(item);
        }
    }
    return list;
}

std::pair<std::vector<float>, std::vector<double>> OscilloscopeController::get_channel_trace_copy(size_t ch) const {
    std::lock_guard lock(data_mutex_);
    if (ch >= 8) return {};
    if (mode_ == 2) return {service_display_[ch], service_display_positions_[ch]};
    return {latest_batch_.channels[ch], {}};
}

std::vector<float> OscilloscopeController::get_channel_data_copy(size_t ch) const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    if (ch < 8 && ch < latest_batch_.channels.size()) {
        return mode_ == 2 ? service_display_[ch] : latest_batch_.channels[ch];
    }
    return {};
}

std::vector<float> OscilloscopeController::get_ref_data_copy() const {
    std::lock_guard lock(ref_mutex_);
    return latest_ref_.samples;
}

std::vector<float> OscilloscopeController::get_math_data_copy() const {
    std::lock_guard lock(math_mutex_);
    return latest_math_.samples;
}

std::vector<dsp::XyPoint> OscilloscopeController::get_xy_data_copy() const {
    std::lock_guard lock(xy_mutex_);
    return latest_xy_.points;
}

double OscilloscopeController::get_sample_rate() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return latest_batch_.sample_rate_hz;
}

bool OscilloscopeController::sample_timing_available() const {
    std::lock_guard lock(data_mutex_);
    return latest_batch_.is_sample_rate_valid();
}

bool OscilloscopeController::sample_timing_inferred() const {
    std::lock_guard lock(data_mutex_);
    return latest_batch_.time_quality == core::TimeQuality::InterpolatedOrInferred ||
           latest_batch_.time_quality == core::TimeQuality::HostMonotonic;
}

int OscilloscopeController::sample_count() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    for (size_t ch = 0; ch < 8; ++ch) {
        if ((mode_ == 2 ? !service_display_[ch].empty() : latest_batch_.is_channel_active(ch))) {
            return static_cast<int>((mode_ == 2 ? service_display_[ch].size() : latest_batch_.sample_count(ch)));
        }
    }
    return 0;
}

double OscilloscopeController::time_span_seconds() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    for (size_t ch = 0; ch < 8; ++ch) {
        if ((mode_ == 2 ? !service_display_[ch].empty() : latest_batch_.is_channel_active(ch))) {
            return channel_time_span_locked(ch);
        }
    }
    return 0.0;
}

int OscilloscopeController::getChannelSampleCount(int ch) const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    if (ch >= 0 && ch < 8) {
        return static_cast<int>((mode_ == 2 ? service_display_[ch].size() : latest_batch_.sample_count(static_cast<size_t>(ch))));
    }
    return 0;
}

double OscilloscopeController::getChannelTimeSpan(int ch) const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return ch >= 0 && ch < 8 ? channel_time_span_locked(static_cast<size_t>(ch)) : 0.0;
}

double OscilloscopeController::channel_time_span_locked(size_t ch) const {
    if (mode_ == 2 && service_source_span_[ch] > 0.0) return service_source_span_[ch];
    const double rate = display_sample_rate_hz_ > 0.0 ? display_sample_rate_hz_ : latest_batch_.sample_rate_hz;
    if (rate <= 0.0) return 0.0;
    const size_t count = mode_ == 2 ? service_display_[ch].size() : latest_batch_.sample_count(ch);
    if (count > 1) {
        return static_cast<double>(count - 1) / rate;
    } else if (count == 1) {
        return 1.0 / rate;
    }
    return 0.0;
}

void OscilloscopeController::on_timer_tick() {
    if (can_export_replay()) { advance_replay(); return; }
    if (mode_ == 2) { service_request({{"op", "latest"}}); return; }
    core::SampleBatch batch;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        batch = latest_batch_;
    }

    if (batch.empty()) return;

    update_channel_measurements(batch);

    refresh_automotive_analysis(batch);

    emit dataUpdated();
    emit measurementsUpdated();
}

void OscilloscopeController::set_history_budget_bytes(qint64 bytes) {
    if (bytes < 0 || bytes > 512LL * 1024 * 1024) return;
    if (mode_ == 2) {
        service_request({{"op", "configure_history"}, {"history_bytes", static_cast<double>(bytes)}});
        return;
    }
    if (history_budget_bytes_ == bytes) return;
    history_budget_bytes_ = bytes;
    local_history_.reset(static_cast<size_t>(bytes));
    emit historyTelemetryChanged();
}

void OscilloscopeController::sync_local_history_telemetry() {
    const auto h = local_history_.status();
    history_budget_bytes_ = h.budget;
    history_used_bytes_ = h.retained_bytes;
    history_blocks_count_ = static_cast<int>(h.blocks);
    history_duration_sec_ = h.retained_duration_sec;
}

void OscilloscopeController::show_replay_frame_in_history(const core::SampleBatch& batch) {
    // A replay keeps its history in the capture file; the local history holds only the
    // displayed frame, and the next live batch starts a new history.
    const auto previous = std::tuple{history_budget_bytes_, history_used_bytes_, history_blocks_count_,
                                     history_duration_sec_};
    local_history_.reset(local_history_.status().budget);
    local_history_.publish(batch);
    local_history_last_.reset();
    sync_local_history_telemetry();
    if (previous != std::tie(history_budget_bytes_, history_used_bytes_, history_blocks_count_,
                             history_duration_sec_))
        emit historyTelemetryChanged();
}

void OscilloscopeController::update_channel_measurements(const core::SampleBatch& batch) {
    {
        std::lock_guard lock(data_mutex_);
        latest_batch_ = batch;
    }
    const auto previous = std::tuple{history_budget_bytes_, history_used_bytes_, history_blocks_count_,
                                     history_duration_sec_, analysis_window_points_};
    if (mode_ != 2) {
        // Compare with the last batch published to history, never with latest_batch_:
        // the timer copies latest_batch_, so that comparison always restarted.
        const auto step = classify_local_history_step(local_history_last_, batch);
        if (step == LocalHistoryStep::Restart) local_history_.reset(local_history_.status().budget);
        if (step != LocalHistoryStep::Repeat) {
            local_history_.publish(batch);
            local_history_last_ = LocalHistoryOrigin{batch.source, batch.session_id, batch.sequence_id};
        }
        sync_local_history_telemetry();
    }
    analysis_window_points_ = static_cast<int>(batch.max_voltage_sample_count());
    if (previous != std::tie(history_budget_bytes_, history_used_bytes_, history_blocks_count_,
                             history_duration_sec_, analysis_window_points_))
        emit historyTelemetryChanged();

    for (size_t ch = 0; ch < 8; ++ch) {
        stats_[ch] = batch.calculate_statistics(ch);
    }
    trigger_fft_calculation(true);
    trigger_math_calculation();
    trigger_xy_calculation();
    trigger_cursor_calculation();
}

void OscilloscopeController::refresh_automotive_analysis(const core::SampleBatch& batch) {
    const auto& id = active_procedure_id_;
    if (id.isEmpty()) {
        analyze_ignition(batch.channels[0], batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0);
        return;
    }

    QVariantMap result;
    if (id.startsWith("PROC_IGN_SEC_") || id == "PROC_IGN_PRI_SEC") {
        auto polarity = automotive::IgnitionPolarity::Auto;
        if (id.endsWith("_DIS_POS")) polarity = automotive::IgnitionPolarity::Positive;
        if (id.endsWith("_DIS_NEG")) polarity = automotive::IgnitionPolarity::Negative;
        const int channel = id == "PROC_IGN_PRI_SEC" ? 1 : 0;
        result = runIgnitionAnalysis(channel, static_cast<int>(polarity));
    } else if (id == "PROC_SEN_CKP_IND" || id == "PROC_SEN_CKP_HALL") {
        result = runCrankshaftAnalysis(0);
    } else if (id == "PROC_ACT_INJ_VI" || id == "PROC_ACT_INJ_SP_V") {
        result = runInjectorAnalysis(0, id == "PROC_ACT_INJ_VI" ? 1 : -1);
    } else {
        return;
    }

    if (!result.contains("report")) {
        const auto status = result.value("quality_assessment").toString();
        if (status != diagnostic_text_) {
            diagnostic_text_ = status;
            emit diagnosticTextChanged(diagnostic_text_);
        }
    }
}

void OscilloscopeController::analyze_ignition(const std::vector<float>& ch1_samples, double sample_rate) {
    if (ch1_samples.empty() || !std::isfinite(sample_rate) || sample_rate <= 0.0) {
        if (!diagnostic_text_.isEmpty()) {
            diagnostic_text_.clear();
            emit diagnosticTextChanged(diagnostic_text_);
        }
        return;
    }

    const double dt = 1.0 / sample_rate;
    // G10: A análise de ignição consome grandezas físicas e tempo conhecido,
    // completamente desacoplada do V/div da apresentação visual.
    auto ign_res = automotive::IgnitionAnalyzer::analyze_secondary(ch1_samples, dt);
    QString new_text;
    if (ign_res.valid) {
        new_text = QString::fromStdString(ign_res.format_diagnosis(1));
    }
    // G10: Atualiza e invalida se o sinal deixar de permitir análise (não retém diagnóstico antigo obsoleto)
    if (new_text != diagnostic_text_) {
        diagnostic_text_ = new_text;
        emit diagnosticTextChanged(diagnostic_text_);
    }
}

void OscilloscopeController::set_fft_enabled(bool enabled) {
    if (fft_enabled_ != enabled) {
        fft_enabled_ = enabled;
        emit fftEnabledChanged(enabled);
        trigger_fft_calculation();
    }
}

void OscilloscopeController::set_fft_channel(int ch) {
    if (fft_channel_ != ch && ch >= 0 && ch < 8) {
        fft_channel_ = ch;
        emit fftChannelChanged(ch);
        trigger_fft_calculation();
    }
}

void OscilloscopeController::set_fft_window(int win) {
    if (fft_window_ != win && win >= 0 && win <= 5) {
        fft_window_ = win;
        emit fftWindowChanged(win);
        trigger_fft_calculation();
    }
}

void OscilloscopeController::set_fft_scale(int sc) {
    if (fft_scale_ != sc && sc >= 0 && sc <= 3) {
        fft_scale_ = sc;
        emit fftScaleChanged(sc);
        trigger_fft_calculation();
    }
}

void OscilloscopeController::set_fft_size(int sz) {
    if (fft_size_ != sz && dsp::FftProcessor::valid_configured_size(sz)) {
        fft_size_ = sz;
        emit fftSizeChanged(sz);
        trigger_fft_calculation();
    }
}

double OscilloscopeController::fft_peak_frequency() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.peak_frequency;
}

double OscilloscopeController::fft_peak_magnitude() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.peak_magnitude;
}

double OscilloscopeController::fft_frequency_step() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.frequency_step;
}

double OscilloscopeController::fft_nyquist_frequency() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.nyquist_frequency;
}

double OscilloscopeController::fft_window_duration() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.window_duration;
}

bool OscilloscopeController::fft_valid() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.valid;
}

QVariantList OscilloscopeController::getFftMagnitudes() const {
    std::lock_guard lock(fft_mutex_);
    QVariantList list;
    list.reserve(static_cast<qsizetype>(latest_fft_.magnitudes.size()));
    for (double v : latest_fft_.magnitudes) {
        list.append(v);
    }
    return list;
}

QVariantList OscilloscopeController::getFftEnvelope(int columns) const {
    std::lock_guard lock(fft_mutex_);
    const auto& bins = latest_fft_.magnitudes;
    if (columns <= 0 || bins.size() < 2) return {};
    const auto buckets = std::min(bins.size(), static_cast<size_t>(std::min(columns, 4096)));
    if (fft_envelope_buckets_ == buckets && !fft_envelope_cache_.isEmpty())
        return fft_envelope_cache_;
    QVariantList points;
    points.reserve(static_cast<qsizetype>(2 * buckets + 2));
    const auto append = [&](size_t index) {
        const double x = static_cast<double>(index) / static_cast<double>(bins.size() - 1);
        points.append(QPointF(x, bins[index]));
    };
    append(0);
    for (size_t bucket = 0; bucket < buckets; ++bucket) {
        const auto begin = bins.begin() + bucket * bins.size() / buckets;
        const auto end = bins.begin() + (bucket + 1) * bins.size() / buckets;
        const auto [minimum, maximum] = std::minmax_element(begin, end);
        const auto [first, last] = std::minmax(minimum, maximum);
        if (first != bins.begin() && first != bins.end() - 1) append(first - bins.begin());
        if (last != first && last != bins.end() - 1) append(last - bins.begin());
    }
    append(bins.size() - 1);
    fft_envelope_buckets_ = buckets;
    fft_envelope_cache_ = std::move(points);
    return fft_envelope_cache_;
}

QVariantList OscilloscopeController::getFftPhases() const {
    std::lock_guard lock(fft_mutex_);
    QVariantList list;
    list.reserve(static_cast<qsizetype>(latest_fft_.phases.size()));
    for (double v : latest_fft_.phases) {
        list.append(v);
    }
    return list;
}

QVariantList OscilloscopeController::getFftFrequencies() const {
    std::lock_guard lock(fft_mutex_);
    QVariantList list;
    const size_t n = latest_fft_.magnitudes.size();
    list.reserve(static_cast<qsizetype>(n));
    for (size_t i = 0; i < n; ++i) {
        list.append(static_cast<double>(i) * latest_fft_.frequency_step);
    }
    return list;
}

void OscilloscopeController::refresh_replay_analysis() {
    int points;
    {
        std::lock_guard lock(data_mutex_);
        points = static_cast<int>(latest_batch_.max_voltage_sample_count());
    }
    if (analysis_window_points_ != points) {
        analysis_window_points_ = points;
        emit historyTelemetryChanged();
    }
    {
        std::lock_guard lock(fft_mutex_);
        latest_fft_ = {};
    }
    emit fftResultUpdated();
    trigger_fft_calculation();
    trigger_math_calculation();
    trigger_xy_calculation();
    trigger_cursor_calculation();
}

QString OscilloscopeController::fft_status_text() const {
    if (!fft_enabled_) return tr("FFT desativada.");
    if (fft_valid()) return {};
    {
        std::lock_guard lock(data_mutex_);
        if (fft_channel_ < 0 || fft_channel_ >= 8 || !latest_batch_.has_voltage_samples(fft_channel_))
            return tr("Canal selecionado sem amostras para FFT.");
        if (!latest_batch_.is_sample_rate_valid())
            return tr("Taxa de amostragem indisponível para FFT.");
        const auto count = latest_batch_.channels[fft_channel_].size();
        if (count < 16)
            return tr("FFT requer pelo menos 16 amostras. Trecho atual: %1.").arg(count);
    }
    if (fft_pending_) return tr("Calculando FFT…");
    return tr("Trecho atual sem espectro válido.");
}

void OscilloscopeController::trigger_fft_calculation(bool new_samples) {
    const auto request = ++fft_request_;
    if (!new_samples) {
        ++fft_configuration_revision_;
        bool invalidated = false;
        {
            std::lock_guard lock(fft_mutex_);
            invalidated = latest_fft_.valid;
            latest_fft_ = {};
        }
        if (invalidated) emit fftResultUpdated();
    }
    if (!fft_enabled_) {
        if (!new_samples) emit fftStatusChanged();
        return;
    }

    const size_t sz = static_cast<size_t>(fft_size_ > 0 ? fft_size_ : 1024);
    std::vector<float> samples;
    double rate = 0.0;
    {
        std::lock_guard lock(data_mutex_);
        if (fft_channel_ >= 0 && fft_channel_ < 8 && latest_batch_.has_voltage_samples(fft_channel_) &&
            latest_batch_.is_sample_rate_valid()) {
            const auto& channel = latest_batch_.channels[fft_channel_];
            if (channel.size() >= 16) {
                if (fft_pending_) return;
                samples.assign(channel.begin(), channel.begin() + std::min(channel.size(), sz));
                rate = latest_batch_.sample_rate_hz;
            }
        }
    }

    if (samples.size() < 16 || rate <= 0.0) {
        ++fft_configuration_revision_;
        {
            std::lock_guard lock(fft_mutex_);
            latest_fft_ = {};
        }
        emit fftResultUpdated();
        emit fftStatusChanged();
        return;
    }

    const auto win = static_cast<dsp::FftWindowType>(std::clamp(fft_window_, 0, 5));
    const auto sc = static_cast<dsp::FftScaleType>(std::clamp(fft_scale_, 0, 3));
    const auto configuration = fft_configuration_revision_;
    fft_pending_ = true;
    auto* watcher = new QFutureWatcher<dsp::FftResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request, configuration] {
        watcher->deleteLater();
        fft_pending_ = false;
        if (fft_enabled_ && configuration == fft_configuration_revision_) {
            {
                std::lock_guard lock(fft_mutex_);
                latest_fft_ = watcher->result();
                fft_envelope_cache_.clear();
            }
            emit fftResultUpdated();
            emit fftStatusChanged();
        }
        if (fft_enabled_ && request != fft_request_) trigger_fft_calculation(true);
    });
    watcher->setFuture(QtConcurrent::run([s = std::move(samples), rate, win, sc, sz] {
        return dsp::FftProcessor::compute(s, rate, win, sc, sz);
    }));
    if (!fft_valid()) emit fftStatusChanged();
}

void OscilloscopeController::set_math_enabled(bool enabled) {
    if (math_enabled_ != enabled) {
        math_enabled_ = enabled;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_operator(int op) {
    if (math_operator_ != op && op >= 0 && op <= 4) {
        math_operator_ = op;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_channel_a(int ch) {
    if (math_channel_a_ != ch && ch >= 0 && ch < 8) {
        math_channel_a_ = ch;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_channel_b(int ch) {
    if (math_channel_b_ != ch && ch >= 0 && ch < 8) {
        math_channel_b_ = ch;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_scalar_b(double val) {
    if (math_scalar_b_ != val) {
        math_scalar_b_ = val;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_use_scalar_b(bool use) {
    if (math_use_scalar_b_ != use) {
        math_use_scalar_b_ = use;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

QString OscilloscopeController::math_unit() const {
    std::lock_guard lock(math_mutex_);
    return QString::fromUtf8(core::to_string(latest_math_.unit).data());
}

QString OscilloscopeController::math_status() const {
    std::lock_guard lock(math_mutex_);
    if (!latest_math_.error_message.empty()) {
        return QString::fromStdString(latest_math_.error_message);
    }
    return QString::fromUtf8(dsp::to_string(latest_math_.status).data());
}

bool OscilloscopeController::math_valid() const {
    std::lock_guard lock(math_mutex_);
    return latest_math_.valid;
}

QList<double> OscilloscopeController::getMathSamples() const {
    std::lock_guard lock(math_mutex_);
    QList<double> list;
    list.reserve(static_cast<qsizetype>(latest_math_.samples.size()));
    for (float v : latest_math_.samples) {
        list.append(static_cast<double>(v));
    }
    return list;
}

QString OscilloscopeController::getMathMeasurement(const QString& param) const {
    std::lock_guard lock(math_mutex_);
    if (!latest_math_.valid) return "---";
    const auto& s = latest_math_.statistics;
    const QString unit = QString::fromUtf8(core::to_string(latest_math_.unit).data());
    const QString p = param.toLower();

    auto format_time = [](float t_sec) -> QString {
        if (t_sec <= 0.0f) return "0.0 s";
        if (t_sec >= 1.0f) return QString::number(t_sec, 'f', 3) + " s";
        if (t_sec >= 1e-3f) return QString::number(t_sec * 1e3f, 'f', 3) + " ms";
        if (t_sec >= 1e-6f) return QString::number(t_sec * 1e6f, 'f', 3) + " us";
        return QString::number(t_sec * 1e9f, 'f', 1) + " ns";
    };

    auto format_freq = [](float f_hz) -> QString {
        if (f_hz >= 1e6f) return QString::number(f_hz / 1e6f, 'f', 3) + " MHz";
        if (f_hz >= 1e3f) return QString::number(f_hz / 1e3f, 'f', 3) + " kHz";
        return QString::number(f_hz, 'f', 1) + " Hz";
    };

    // 12 Medidas de Nível
    if (p == "vpp" || p == "pp") return QString::number(s.vpp_volts, 'f', 2) + " " + unit;
    if (p == "vmax" || p == "max") return QString::number(s.max_volts, 'f', 2) + " " + unit;
    if (p == "vmin" || p == "min") return QString::number(s.min_volts, 'f', 2) + " " + unit;
    if (p == "vmean" || p == "mean") return QString::number(s.mean_volts, 'f', 2) + " " + unit;
    if (p == "vamp" || p == "amp") return QString::number(s.vamp_volts, 'f', 2) + " " + unit;
    if (p == "vtop" || p == "top") return QString::number(s.top_volts, 'f', 2) + " " + unit;
    if (p == "vbase" || p == "base") return QString::number(s.base_volts, 'f', 2) + " " + unit;
    if (p == "vmid" || p == "mid") return QString::number(s.mid_volts, 'f', 2) + " " + unit;
    if (p == "vrms" || p == "rms") return QString::number(s.rms_volts, 'f', 2) + " " + unit;
    if (p == "vcrms" || p == "crms" || p == "cycle_rms") {
        return s.cycle_rms_valid ? QString::number(s.cycle_rms_volts, 'f', 2) + " " + unit : "---";
    }
    if (p == "overshoot" || p == "+overshoot") {
        return s.overshoot_valid ? QString::number(s.overshoot_percent, 'f', 1) + " %" : "---";
    }
    if (p == "preshoot" || p == "-overshoot") {
        return s.overshoot_valid ? QString::number(s.preshoot_percent, 'f', 1) + " %" : "---";
    }

    // 8 Medidas Temporais
    if (p == "freq" || p == "frequency") {
        return s.freq_valid ? format_freq(s.estimated_freq_hz) : "---";
    }
    if (p == "period") {
        return s.freq_valid ? format_time(s.period_sec) : "---";
    }
    if (p == "rise" || p == "rise_time" || p == "risetime") {
        return s.rise_valid ? format_time(s.rise_time_sec) : "---";
    }
    if (p == "fall" || p == "fall_time" || p == "falltime") {
        return s.fall_valid ? format_time(s.fall_time_sec) : "---";
    }
    if (p == "pos_width" || p == "+width" || p == "pwidth") {
        return s.pulse_valid ? format_time(s.pos_width_sec) : "---";
    }
    if (p == "neg_width" || p == "-width" || p == "nwidth") {
        return s.pulse_valid ? format_time(s.neg_width_sec) : "---";
    }
    if (p == "pos_duty" || p == "+duty" || p == "duty") {
        return s.pulse_valid ? QString::number(s.pos_duty_cycle, 'f', 1) + " %" : "---";
    }
    if (p == "neg_duty" || p == "-duty") {
        return s.pulse_valid ? QString::number(s.neg_duty_cycle, 'f', 1) + " %" : "---";
    }

    return "---";
}

void OscilloscopeController::trigger_math_calculation() {
    if (!math_enabled_) return;

    std::vector<float> samples_a, samples_b;
    double rate_a = 0.0, rate_b = 0.0;
    core::PhysicalUnit unit_a = core::PhysicalUnit::Volts;
    core::PhysicalUnit unit_b = core::PhysicalUnit::Volts;

    {
        std::lock_guard lock(data_mutex_);
        if (latest_batch_.is_sample_rate_valid() && math_channel_a_ >= 0 && math_channel_a_ < 8 &&
            latest_batch_.has_voltage_samples(math_channel_a_)) {
            samples_a = latest_batch_.channels[math_channel_a_];
            rate_a = latest_batch_.sample_rate_hz;
            if (static_cast<size_t>(math_channel_a_) < latest_batch_.transforms.size()) {
                unit_a = latest_batch_.transforms[math_channel_a_].unit;
            } else if (math_channel_a_ >= 0 && math_channel_a_ < 8) {
                unit_a = channels_[math_channel_a_].profile.probe.unit;
            }
        }
        if (latest_batch_.is_sample_rate_valid() && !math_use_scalar_b_ && math_channel_b_ >= 0 &&
            math_channel_b_ < 8 && latest_batch_.has_voltage_samples(math_channel_b_)) {
            samples_b = latest_batch_.channels[math_channel_b_];
            rate_b = latest_batch_.sample_rate_hz;
            if (static_cast<size_t>(math_channel_b_) < latest_batch_.transforms.size()) {
                unit_b = latest_batch_.transforms[math_channel_b_].unit;
            } else if (math_channel_b_ >= 0 && math_channel_b_ < 8) {
                unit_b = channels_[math_channel_b_].profile.probe.unit;
            }
        }
    }

    const auto op = static_cast<dsp::MathOperator>(std::clamp(math_operator_, 0, 4));
    dsp::MathResult res;
    if (math_use_scalar_b_) {
        res = dsp::MathProcessor::compute_scalar(
            op, samples_a, rate_a, unit_a, static_cast<float>(math_scalar_b_));
    } else {
        res = dsp::MathProcessor::compute(
            op, samples_a, rate_a, unit_a, samples_b, rate_b, unit_b);
    }

    {
        std::lock_guard lock(math_mutex_);
        latest_math_ = std::move(res);
    }
    emit mathResultUpdated();
}

void OscilloscopeController::set_xy_mode_enabled(bool enabled) {
    if (xy_mode_enabled_ != enabled) {
        xy_mode_enabled_ = enabled;
        emit xyConfigChanged();
        trigger_xy_calculation();
    }
}

void OscilloscopeController::set_xy_channel_x(int ch) {
    if (xy_channel_x_ != ch && ch >= 0 && ch < 8) {
        xy_channel_x_ = ch;
        emit xyConfigChanged();
        trigger_xy_calculation();
    }
}

void OscilloscopeController::set_xy_channel_y(int ch) {
    if (xy_channel_y_ != ch && ch >= 0 && ch < 8) {
        xy_channel_y_ = ch;
        emit xyConfigChanged();
        trigger_xy_calculation();
    }
}

void OscilloscopeController::set_xy_deskew_seconds(double s) {
    if (xy_deskew_seconds_ != s) {
        xy_deskew_seconds_ = s;
        emit xyConfigChanged();
        trigger_xy_calculation();
    }
}

double OscilloscopeController::xy_estimated_phase_deg() const {
    std::lock_guard lock(xy_mutex_);
    return latest_xy_.estimated_phase_deg;
}

bool OscilloscopeController::xy_phase_valid() const {
    std::lock_guard lock(xy_mutex_);
    return latest_xy_.phase_valid;
}

QString OscilloscopeController::xy_unit_x() const {
    std::lock_guard lock(xy_mutex_);
    return QString::fromUtf8(core::to_string(latest_xy_.unit_x).data());
}

QString OscilloscopeController::xy_unit_y() const {
    std::lock_guard lock(xy_mutex_);
    return QString::fromUtf8(core::to_string(latest_xy_.unit_y).data());
}

bool OscilloscopeController::xy_valid() const {
    std::lock_guard lock(xy_mutex_);
    return latest_xy_.valid;
}

QVariantList OscilloscopeController::getXyPoints() const {
    std::lock_guard lock(xy_mutex_);
    QVariantList list;
    list.reserve(static_cast<qsizetype>(latest_xy_.points.size()));
    for (const auto& pt : latest_xy_.points) {
        QVariantMap map;
        map["x"] = static_cast<double>(pt.x);
        map["y"] = static_cast<double>(pt.y);
        map["valid"] = pt.valid;
        list.append(map);
    }
    return list;
}

void OscilloscopeController::resetXyPlot() {
    {
        std::lock_guard lock(xy_mutex_);
        latest_xy_ = {};
    }
    emit xyDataUpdated();
}

void OscilloscopeController::trigger_xy_calculation() {
    if (!xy_mode_enabled_) return;

    std::vector<float> samples_x, samples_y;
    double rate_x = 0.0, rate_y = 0.0;
    core::PhysicalUnit unit_x = core::PhysicalUnit::Volts;
    core::PhysicalUnit unit_y = core::PhysicalUnit::Volts;

    {
        std::lock_guard lock(data_mutex_);
        if (latest_batch_.is_sample_rate_valid() && xy_channel_x_ >= 0 && xy_channel_x_ < 8 &&
            latest_batch_.has_voltage_samples(xy_channel_x_)) {
            samples_x = latest_batch_.channels[xy_channel_x_];
            rate_x = latest_batch_.sample_rate_hz;
            if (static_cast<size_t>(xy_channel_x_) < latest_batch_.transforms.size()) {
                unit_x = latest_batch_.transforms[xy_channel_x_].unit;
            } else if (xy_channel_x_ >= 0 && xy_channel_x_ < 8) {
                unit_x = channels_[xy_channel_x_].profile.probe.unit;
            }
        }
        if (latest_batch_.is_sample_rate_valid() && xy_channel_y_ >= 0 && xy_channel_y_ < 8 &&
            latest_batch_.has_voltage_samples(xy_channel_y_)) {
            samples_y = latest_batch_.channels[xy_channel_y_];
            rate_y = latest_batch_.sample_rate_hz;
            if (static_cast<size_t>(xy_channel_y_) < latest_batch_.transforms.size()) {
                unit_y = latest_batch_.transforms[xy_channel_y_].unit;
            } else if (xy_channel_y_ >= 0 && xy_channel_y_ < 8) {
                unit_y = channels_[xy_channel_y_].profile.probe.unit;
            }
        }
    }

    auto res = dsp::XyProcessor::compute(
        samples_x, rate_x, unit_x,
        samples_y, rate_y, unit_y,
        xy_deskew_seconds_);

    {
        std::lock_guard lock(xy_mutex_);
        latest_xy_ = std::move(res);
    }
    emit xyDataUpdated();
}

void OscilloscopeController::set_cursor_mode(int mode) {
    if (cursor_mode_ != mode && mode >= 0 && mode <= 4) {
        cursor_mode_ = mode;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor_source(int source) {
    if (cursor_source_ != source && source >= 0 && source <= 9) {
        cursor_source_ = source;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor1_time(double t) {
    if (cursor1_time_ != t) {
        cursor1_time_ = t;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor2_time(double t) {
    if (cursor2_time_ != t) {
        cursor2_time_ = t;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor1_voltage(double v) {
    if (cursor1_voltage_ != v) {
        cursor1_voltage_ = v;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor2_voltage(double v) {
    if (cursor2_voltage_ != v) {
        cursor2_voltage_ = v;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::setCursor1Position(double time_s, double volt) {
    cursor1_time_ = time_s;
    cursor1_voltage_ = volt;
    emit cursorConfigChanged();
    trigger_cursor_calculation();
}

void OscilloscopeController::setCursor2Position(double time_s, double volt) {
    cursor2_time_ = time_s;
    cursor2_voltage_ = volt;
    emit cursorConfigChanged();
    trigger_cursor_calculation();
}

void OscilloscopeController::moveCursorDelta(int cursor_index, double dt_s, double dv) {
    if (cursor_index == 1) {
        cursor1_time_ += dt_s;
        cursor1_voltage_ += dv;
    } else if (cursor_index == 2) {
        cursor2_time_ += dt_s;
        cursor2_voltage_ += dv;
    } else {
        cursor1_time_ += dt_s;
        cursor1_voltage_ += dv;
        cursor2_time_ += dt_s;
        cursor2_voltage_ += dv;
    }
    emit cursorConfigChanged();
    trigger_cursor_calculation();
}

QString OscilloscopeController::cursor_time1_readout() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_t1);
}

QString OscilloscopeController::cursor_time2_readout() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_t2);
}

QString OscilloscopeController::cursor_delta_time() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_dt);
}

QString OscilloscopeController::cursor_inv_delta_time() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_inv_dt);
}

QString OscilloscopeController::cursor_volt1_readout() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_v1);
}

QString OscilloscopeController::cursor_volt2_readout() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_v2);
}

QString OscilloscopeController::cursor_delta_voltage() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_dv);
}

bool OscilloscopeController::cursor_valid() const {
    std::lock_guard lock(cursor_mutex_);
    if (latest_cursors_.mode == dsp::CursorMode::Vertical) return latest_cursors_.dt_valid;
    if (latest_cursors_.mode == dsp::CursorMode::Horizontal) return latest_cursors_.dv_valid;
    if (latest_cursors_.mode == dsp::CursorMode::Crosshair) return latest_cursors_.dt_valid && latest_cursors_.dv_valid;
    if (latest_cursors_.mode == dsp::CursorMode::Tracking) return latest_cursors_.dt_valid && latest_cursors_.v1_valid && latest_cursors_.v2_valid;
    return false;
}

void OscilloscopeController::trigger_cursor_calculation() {
    if (cursor_mode_ == 0) {
        {
            std::lock_guard lock(cursor_mutex_);
            latest_cursors_ = {};
        }
        emit cursorReadoutsChanged();
        return;
    }

    const auto mode = static_cast<dsp::CursorMode>(std::clamp(cursor_mode_, 0, 4));
    const auto readout = [&](core::PhysicalUnit unit, std::span<const float> samples = {},
                             double rate = 0.0, bool time_available = true) {
        const auto unavailable = std::numeric_limits<double>::quiet_NaN();
        return dsp::CursorSystem::update(mode, cursor_source_, unit,
                                         time_available ? cursor1_time_ : unavailable,
                                         time_available ? cursor2_time_ : unavailable,
                                         cursor1_voltage_, cursor2_voltage_,
                                         samples, rate);
    };
    auto res = [&] {
        if (cursor_source_ >= 0 && cursor_source_ < 8) {
            std::lock_guard lock(data_mutex_);
            if (latest_batch_.has_voltage_samples(cursor_source_)) {
                const auto unit = static_cast<size_t>(cursor_source_) < latest_batch_.transforms.size()
                    ? latest_batch_.transforms[cursor_source_].unit
                    : channels_[cursor_source_].profile.probe.unit;
                const bool time_available = latest_batch_.is_sample_rate_valid();
                return readout(unit, latest_batch_.channels[cursor_source_],
                               time_available ? latest_batch_.sample_rate_hz : 0.0, time_available);
            }
        } else if (cursor_source_ == 8) {
            std::lock_guard lock(math_mutex_);
            if (latest_math_.valid) {
                return readout(latest_math_.unit, latest_math_.samples, latest_math_.sample_rate_hz);
            }
        } else if (cursor_source_ == 9) {
            std::lock_guard lock(ref_mutex_);
            if (!latest_ref_.empty()) {
                const auto rate = latest_ref_.sample_rate_hz;
                const bool time_available = std::isfinite(rate) && rate > 0.0;
                return readout(latest_ref_.unit, latest_ref_.samples, rate, time_available);
            }
        }
        return readout(core::PhysicalUnit::Volts);
    }();

    {
        std::lock_guard lock(cursor_mutex_);
        latest_cursors_ = std::move(res);
    }
    emit cursorReadoutsChanged();
}

// Implementações do controle de Curva de Referência (G25)
void OscilloscopeController::set_ref_enabled(bool enabled) {
    if (ref_enabled_ != enabled) {
        ref_enabled_ = enabled;
        emit referenceChanged();
        if (cursor_mode_ > 0 && cursor_source_ == 9) {
            trigger_cursor_calculation();
        }
    }
}

QString OscilloscopeController::ref_name() const {
    std::lock_guard lock(ref_mutex_);
    return QString::fromStdString(latest_ref_.name);
}

QString OscilloscopeController::ref_source_description() const {
    std::lock_guard lock(ref_mutex_);
    return QString::fromStdString(latest_ref_.source_description);
}

int OscilloscopeController::ref_sample_count() const {
    std::lock_guard lock(ref_mutex_);
    return static_cast<int>(latest_ref_.samples.size());
}

double OscilloscopeController::ref_volt_div() const {
    std::lock_guard lock(ref_mutex_);
    return latest_ref_.display_volt_div;
}

void OscilloscopeController::set_ref_volt_div(double vd) {
    if (vd <= 0.0) return;
    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_.display_volt_div = vd;
    }
    emit referenceChanged();
}

double OscilloscopeController::ref_offset_volts() const {
    std::lock_guard lock(ref_mutex_);
    return latest_ref_.display_offset_volts;
}

void OscilloscopeController::set_ref_offset_volts(double offset) {
    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_.display_offset_volts = offset;
    }
    emit referenceChanged();
}

QString OscilloscopeController::ref_unit() const {
    std::lock_guard lock(ref_mutex_);
    return QString::fromStdString(std::string(core::to_string(latest_ref_.unit)));
}

bool OscilloscopeController::ref_valid() const {
    std::lock_guard lock(ref_mutex_);
    return !latest_ref_.empty();
}

void OscilloscopeController::captureReference(int source_channel) {
    if (source_channel < 0 || source_channel >= 8) {
        set_ref_file_error("Canal de referência inválido.");
        return;
    }

    core::SampleBatch batch_copy;
    bool has_acquisition_metadata;
    {
        std::lock_guard lock(data_mutex_);
        batch_copy.copy_metadata_from(latest_batch_);
        batch_copy.channels[source_channel] = latest_batch_.channels[source_channel];
        has_acquisition_metadata = mode_ != 2 || service_analysis_has_transforms_;
    }

    auto ref = dsp::ReferenceManager::capture_from_channel(
        source_channel, batch_copy, batch_copy.transforms[source_channel], "REF");
    if (!has_acquisition_metadata) ref.acquisition.reset();
    if (ref.empty()) {
        set_ref_file_error("O canal selecionado ainda não tem amostras para capturar.");
        return;
    }
    ref.display_volt_div = channels_[source_channel].volt_div;
    ref.display_offset_volts = channels_[source_channel].offset_volts;

    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = std::move(ref);
        ref_enabled_ = true;
    }

    set_ref_file_error({});
    emit referenceChanged();
    if (cursor_mode_ > 0 && cursor_source_ == 9) {
        trigger_cursor_calculation();
    }
}

double OscilloscopeController::ref_sample_rate() const {
    std::lock_guard lock(ref_mutex_);
    return latest_ref_.sample_rate_hz;
}

void OscilloscopeController::set_ref_file_error(QString error) {
    if (ref_file_error_ == error) return;
    ref_file_error_ = std::move(error);
    emit referenceFileErrorChanged();
}

bool OscilloscopeController::loadReferenceRfc(const QString& path, double sample_rate) {
    const QUrl url(path);
    auto res = dsp::ReferenceManager::load_rfc_file(
        QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath(),
        core::VoltageRange::Range_20V, sample_rate);
    if (!res) {
        set_ref_file_error(QString::fromStdString(res.error()));
        return false;
    }

    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = std::move(*res);
        ref_enabled_ = true;
    }

    set_ref_file_error({});
    emit referenceChanged();
    if (cursor_mode_ > 0 && cursor_source_ == 9) {
        trigger_cursor_calculation();
    }
    return true;
}

bool OscilloscopeController::saveReferenceRfc(const QString& path) {
    dsp::ReferenceTrace ref_copy;
    {
        std::lock_guard lock(ref_mutex_);
        ref_copy = latest_ref_;
    }

    const QUrl url(path);
    auto res = dsp::ReferenceManager::save_rfc_file(ref_copy, QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath());
    set_ref_file_error(res ? QString{} : QString::fromStdString(res.error()));
    return res.has_value();
}

bool OscilloscopeController::loadReferenceAmr(const QString& path, int channel, double sample_rate) {
    const QUrl url(path);
    auto res = dsp::ReferenceManager::load_from_amr_file(
        QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath(), channel, sample_rate);
    if (!res) {
        return false;
    }

    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = std::move(*res);
        ref_enabled_ = true;
    }

    emit referenceChanged();
    if (cursor_mode_ > 0 && cursor_source_ == 9) {
        trigger_cursor_calculation();
    }
    return true;
}

void OscilloscopeController::clearReference() {
    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = {};
        ref_enabled_ = false;
    }

    emit referenceChanged();
    if (cursor_mode_ > 0 && cursor_source_ == 9) {
        trigger_cursor_calculation();
    }
}

QList<double> OscilloscopeController::getReferenceSamples() const {
    std::lock_guard lock(ref_mutex_);
    QList<double> list;
    list.reserve(static_cast<qsizetype>(latest_ref_.samples.size()));
    for (float v : latest_ref_.samples) {
        list.append(static_cast<double>(v));
    }
    return list;
}

QString OscilloscopeController::getRefMeasurement(const QString& param) const {
    std::lock_guard lock(ref_mutex_);
    if (latest_ref_.empty()) return "---";

    const auto& s = latest_ref_.statistics;
    const QString unit = QString::fromStdString(std::string(core::to_string(latest_ref_.unit)));
    const QString p = param.trimmed().toLower();

    auto format_time = [](float t_sec) -> QString {
        if (t_sec >= 1.0f) return QString::number(t_sec, 'f', 3) + " s";
        if (t_sec >= 1e-3f) return QString::number(t_sec * 1e3f, 'f', 2) + " ms";
        if (t_sec >= 1e-6f) return QString::number(t_sec * 1e6f, 'f', 1) + " µs";
        return QString::number(t_sec * 1e9f, 'f', 0) + " ns";
    };

    auto format_freq = [](float f_hz) -> QString {
        if (f_hz >= 1e6f) return QString::number(f_hz / 1e6f, 'f', 3) + " MHz";
        if (f_hz >= 1e3f) return QString::number(f_hz / 1e3f, 'f', 3) + " kHz";
        return QString::number(f_hz, 'f', 1) + " Hz";
    };

    // 12 Medidas de Nível
    if (p == "vpp" || p == "pp") return QString::number(s.vpp_volts, 'f', 2) + " " + unit;
    if (p == "vmax" || p == "max") return QString::number(s.max_volts, 'f', 2) + " " + unit;
    if (p == "vmin" || p == "min") return QString::number(s.min_volts, 'f', 2) + " " + unit;
    if (p == "vmean" || p == "mean") return QString::number(s.mean_volts, 'f', 2) + " " + unit;
    if (p == "vamp" || p == "amp") return QString::number(s.vamp_volts, 'f', 2) + " " + unit;
    if (p == "vtop" || p == "top") return QString::number(s.top_volts, 'f', 2) + " " + unit;
    if (p == "vbase" || p == "base") return QString::number(s.base_volts, 'f', 2) + " " + unit;
    if (p == "vmid" || p == "mid") return QString::number(s.mid_volts, 'f', 2) + " " + unit;
    if (p == "vrms" || p == "rms") return QString::number(s.rms_volts, 'f', 2) + " " + unit;
    if (p == "vcrms" || p == "crms" || p == "cycle_rms") {
        return s.cycle_rms_valid ? QString::number(s.cycle_rms_volts, 'f', 2) + " " + unit : "---";
    }
    if (p == "overshoot" || p == "+overshoot") {
        return s.overshoot_valid ? QString::number(s.overshoot_percent, 'f', 1) + " %" : "---";
    }
    if (p == "preshoot" || p == "-overshoot") {
        return s.overshoot_valid ? QString::number(s.preshoot_percent, 'f', 1) + " %" : "---";
    }

    // 8 Medidas Temporais
    if (p == "freq" || p == "frequency") {
        return s.freq_valid ? format_freq(s.estimated_freq_hz) : "---";
    }
    if (p == "period") {
        return s.freq_valid ? format_time(s.period_sec) : "---";
    }
    if (p == "rise" || p == "rise_time" || p == "risetime") {
        return s.rise_valid ? format_time(s.rise_time_sec) : "---";
    }
    if (p == "fall" || p == "fall_time" || p == "falltime") {
        return s.fall_valid ? format_time(s.fall_time_sec) : "---";
    }
    if (p == "pos_width" || p == "+width" || p == "pwidth") {
        return s.pulse_valid ? format_time(s.pos_width_sec) : "---";
    }
    if (p == "neg_width" || p == "-width" || p == "nwidth") {
        return s.pulse_valid ? format_time(s.neg_width_sec) : "---";
    }
    if (p == "pos_duty" || p == "+duty" || p == "duty") {
        return s.pulse_valid ? QString::number(s.pos_duty_cycle, 'f', 1) + " %" : "---";
    }
    if (p == "neg_duty" || p == "-duty") {
        return s.pulse_valid ? QString::number(s.neg_duty_cycle, 'f', 1) + " %" : "---";
    }

    return "---";
}

// Implementações do Catálogo e Guia Automotivo (G27)
QVariantList OscilloscopeController::getDiagnosticCatalog(const QString& categoryFilter, const QString& searchQuery) const {
    std::vector<automotive::DiagnosticProcedure> list;

    if (!searchQuery.trimmed().isEmpty()) {
        list = automotive::AutomotiveCatalog::search(searchQuery.toStdString());
    } else {
        list = automotive::AutomotiveCatalog::get_all_procedures();
    }

    const QString cat_filter = categoryFilter.trimmed();
    QVariantList result;
    for (const auto& proc : list) {
        if (!cat_filter.isEmpty() && cat_filter != "Todas as Categorias" && cat_filter != "All") {
            const QString cat_name = QString::fromStdString(std::string(automotive::to_string(proc.category)));
            if (!cat_name.contains(cat_filter, Qt::CaseInsensitive)) {
                continue;
            }
        }

        QVariantMap item;
        item["id"] = QString::fromStdString(proc.id);
        item["category"] = QString::fromStdString(std::string(automotive::to_string(proc.category)));
        item["subcategory"] = QString::fromStdString(proc.subcategory);
        item["name_pt"] = QString::fromStdString(proc.name_pt);
        item["name_en"] = QString::fromStdString(proc.name_en);
        item["objective"] = QString::fromStdString(proc.objective);
        item["channels_required"] = proc.channels_required;
        item["recommended_probe"] = QString::fromStdString(proc.recommended_probe);
        item["has_automated_analysis"] = proc.has_automated_analysis;
        item["has_preset"] = !proc.associated_preset_id.empty();
        item["has_reference"] = proc.has_reference();
        result.append(item);
    }
    return result;
}

QVariantMap OscilloscopeController::getProcedureDetails(const QString& procedureId) const {
    auto proc = automotive::AutomotiveCatalog::find_by_id(procedureId.toStdString());
    if (!proc.has_value()) {
        return {};
    }

    const auto& p = *proc;
    QVariantMap details;
    details["id"] = QString::fromStdString(p.id);
    details["category"] = QString::fromStdString(std::string(automotive::to_string(p.category)));
    details["subcategory"] = QString::fromStdString(p.subcategory);
    details["name_pt"] = QString::fromStdString(p.name_pt);
    details["name_en"] = QString::fromStdString(p.name_en);
    details["objective"] = QString::fromStdString(p.objective);
    details["channels_required"] = p.channels_required;
    details["recommended_probe"] = QString::fromStdString(p.recommended_probe);
    details["test_conditions"] = QString::fromStdString(p.test_conditions);
    details["physical_quantities"] = QString::fromStdString(p.physical_quantities);
    details["reference_amr_file"] = QString::fromStdString(p.reference_amr_file);
    details["help_guide_text"] = QString::fromStdString(p.help_guide_text);
    details["has_automated_analysis"] = p.has_automated_analysis;
    details["associated_preset_id"] = QString::fromStdString(p.associated_preset_id);

    // Verificar se o arquivo de referência está presente no disco
    bool ref_found = false;
    if (!p.reference_amr_file.empty()) {
        auto resolved = automotive::PresetDatabase::resolve_reference_path(p.reference_amr_file);
        ref_found = resolved.has_value();
        if (resolved.has_value()) {
            details["resolved_reference_path"] = QString::fromStdString(*resolved);
        }
    }
    details["reference_available"] = ref_found;

    return details;
}

bool OscilloscopeController::applyProcedure(const QString& procedureId) {
    auto proc = automotive::AutomotiveCatalog::find_by_id(procedureId.toStdString());
    if (!proc.has_value()) {
        return false;
    }

    // A failed preset must not activate analysis for the new procedure.
    if (!proc->associated_preset_id.empty()) {
        const auto presetId = QString::fromStdString(proc->associated_preset_id);
        if (mode_ == 2) return request_service_preset(presetId, procedureId);
        if (!apply_confirmed_preset(presetId)) return false;
        active_procedure_id_ = procedureId;
        return true;
    }
    active_procedure_id_ = procedureId;

    // Caso contrário, carrega a referência sobreposta se disponível e exibe o guia
    if (!proc->reference_amr_file.empty()) {
        auto resolved = automotive::PresetDatabase::resolve_reference_path(proc->reference_amr_file);
        if (resolved.has_value()) {
            loadReferenceAmr(QString::fromStdString(*resolved), 0);
        } else {
            clearReference();
        }
    }

    current_preset_name_ = QString::fromStdString(proc->name_pt);
    diagnostic_text_ = QString::fromStdString(proc->objective + "\n\nGuia de Ensaio: " + proc->help_guide_text);
    emit currentPresetNameChanged(current_preset_name_);
    emit diagnosticTextChanged(diagnostic_text_);
    return true;
}

QVariantMap OscilloscopeController::getCatalogSummary() const {
    auto s = automotive::AutomotiveCatalog::get_summary();
    QVariantMap map;
    map["total_procedures"] = static_cast<qulonglong>(s.total_procedures);
    map["ignition_count"] = static_cast<qulonglong>(s.ignition_count);
    map["actuators_count"] = static_cast<qulonglong>(s.actuators_count);
    map["sensors_count"] = static_cast<qulonglong>(s.sensors_count);
    map["bus_count"] = static_cast<qulonglong>(s.bus_count);
    map["charging_starting_count"] = static_cast<qulonglong>(s.charging_starting_count);
    map["with_preset_count"] = static_cast<qulonglong>(s.with_preset_count);
    map["with_automated_analysis_count"] = static_cast<qulonglong>(s.with_automated_analysis_count);
    map["with_reference_count"] = static_cast<qulonglong>(s.with_reference_count);
    return map;
}

QVariantMap OscilloscopeController::runIgnitionAnalysis(int channel, int polarity) {
    QVariantMap res;
    if (channel < 0 || channel >= 8) {
        res["valid"] = false;
        res["quality_assessment"] = "Canal inválido";
        return res;
    }

    std::vector<float> samples;
    double sample_rate = 0.0;
    core::PhysicalUnit unit = core::PhysicalUnit::Kilovolts;
    {
        std::lock_guard lock(data_mutex_);
        if (channel < static_cast<int>(latest_batch_.channels.size())) {
            samples = latest_batch_.channels[channel];
        }
        sample_rate = latest_batch_.is_sample_rate_valid() ? latest_batch_.sample_rate_hz : 0.0;
        if (channel < static_cast<int>(latest_batch_.transforms.size())) {
            unit = latest_batch_.transforms[channel].unit;
        } else {
            unit = channels_[channel].profile.probe.unit;
        }
    }

    if (samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["quality_assessment"] = samples.empty() ? "Sem dados no canal selecionado" : "Taxa de amostragem indisponível";
        return res;
    }

    auto pol = static_cast<automotive::IgnitionPolarity>(polarity);
    auto diag = automotive::AutomotiveAnalyzer::analyze_ignition(samples, sample_rate, unit, pol);

    res["valid"] = diag.valid;
    res["polarity"] = static_cast<int>(diag.polarity);
    res["polarity_string"] = (diag.polarity == automotive::IgnitionPolarity::Negative) ? "Negativa" : "Positiva";
    res["fire_peak_voltage"] = diag.fire_peak_voltage;
    res["burn_voltage"] = diag.burn_voltage;
    res["burn_time_ms"] = diag.burn_time_ms;
    res["dwell_time_ms"] = diag.dwell_time_ms;
    res["coil_oscillations"] = diag.coil_oscillations;
    res["estimated_rpm"] = diag.estimated_rpm;
    res["quality_assessment"] = QString::fromStdString(diag.quality_assessment);
    res["unit"] = QString::fromStdString(diag.unit);
    res["report"] = QString::fromStdString(diag.format_report(channel));

    const auto report = res["report"].toString();
    if (report != diagnostic_text_) {
        diagnostic_text_ = report;
        emit diagnosticTextChanged(diagnostic_text_);
    }
    return res;
}

QVariantMap OscilloscopeController::runCrankshaftAnalysis(int channel) {
    QVariantMap res;
    if (channel < 0 || channel >= 8) {
        res["valid"] = false;
        res["quality_assessment"] = "Canal inválido";
        return res;
    }

    std::vector<float> samples;
    double sample_rate = 0.0;
    {
        std::lock_guard lock(data_mutex_);
        if (channel < static_cast<int>(latest_batch_.channels.size())) {
            samples = latest_batch_.channels[channel];
        }
        sample_rate = latest_batch_.is_sample_rate_valid() ? latest_batch_.sample_rate_hz : 0.0;
    }

    if (samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["quality_assessment"] = samples.empty() ? "Sem dados no canal selecionado" : "Taxa de amostragem indisponível";
        return res;
    }

    auto diag = automotive::AutomotiveAnalyzer::analyze_crankshaft(samples, sample_rate);

    res["valid"] = diag.valid;
    res["detected_pattern"] = QString::fromStdString(diag.detected_pattern);
    res["missing_tooth_detected"] = diag.missing_tooth_detected;
    res["missing_tooth_index"] = static_cast<qulonglong>(diag.missing_tooth_index);
    res["engine_rpm"] = diag.engine_rpm;
    res["vpp_volts"] = diag.vpp_volts;
    res["sensor_type"] = QString::fromStdString(diag.sensor_type);
    res["quality_assessment"] = QString::fromStdString(diag.quality_assessment);
    res["report"] = QString::fromStdString(diag.format_report(channel));

    const auto report = res["report"].toString();
    if (report != diagnostic_text_) {
        diagnostic_text_ = report;
        emit diagnosticTextChanged(diagnostic_text_);
    }
    return res;
}

QVariantMap OscilloscopeController::runCkpCmpCorrelation(int ckp_channel, int cmp_channel) {
    QVariantMap res;
    if (ckp_channel < 0 || ckp_channel >= 8 || cmp_channel < 0 || cmp_channel >= 8) {
        res["valid"] = false;
        res["diagnostic_summary"] = "Canais inválidos";
        return res;
    }

    std::vector<float> ckp_samples, cmp_samples;
    double sample_rate = 0.0;
    {
        std::lock_guard lock(data_mutex_);
        if (ckp_channel < static_cast<int>(latest_batch_.channels.size())) {
            ckp_samples = latest_batch_.channels[ckp_channel];
        }
        if (cmp_channel < static_cast<int>(latest_batch_.channels.size())) {
            cmp_samples = latest_batch_.channels[cmp_channel];
        }
        sample_rate = latest_batch_.is_sample_rate_valid() ? latest_batch_.sample_rate_hz : 0.0;
    }

    if (ckp_samples.empty() || cmp_samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["diagnostic_summary"] = ckp_samples.empty() || cmp_samples.empty()
            ? "Amostras insuficientes nos canais de correlação" : "Taxa de amostragem indisponível";
        return res;
    }

    auto corr = automotive::AutomotiveAnalyzer::correlate_ckp_cmp(ckp_samples, cmp_samples, sample_rate, ckp_channel, cmp_channel);

    res["valid"] = corr.valid;
    res["ckp_channel"] = corr.ckp_channel;
    res["cmp_channel"] = corr.cmp_channel;
    res["phase_offset_deg"] = corr.phase_offset_deg;
    res["tooth_offset"] = corr.tooth_offset;
    res["engine_rpm"] = corr.engine_rpm;
    res["in_tolerance"] = corr.in_tolerance;
    res["diagnostic_summary"] = QString::fromStdString(corr.diagnostic_summary);
    res["report"] = QString::fromStdString(corr.format_report());

    const auto report = res["report"].toString();
    if (report != diagnostic_text_) {
        diagnostic_text_ = report;
        emit diagnosticTextChanged(diagnostic_text_);
    }
    return res;
}

QVariantMap OscilloscopeController::runInjectorAnalysis(int channel, int current_channel) {
    QVariantMap res;
    if (channel < 0 || channel >= 8) {
        res["valid"] = false;
        res["quality_assessment"] = "Canal inválido";
        return res;
    }

    std::vector<float> v_samples, i_samples;
    double sample_rate = 0.0;
    {
        std::lock_guard lock(data_mutex_);
        if (channel < static_cast<int>(latest_batch_.channels.size())) {
            v_samples = latest_batch_.channels[channel];
        }
        if (current_channel >= 0 && current_channel < 8 && current_channel < static_cast<int>(latest_batch_.channels.size())) {
            i_samples = latest_batch_.channels[current_channel];
        }
        sample_rate = latest_batch_.is_sample_rate_valid() ? latest_batch_.sample_rate_hz : 0.0;
    }

    if (v_samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["quality_assessment"] = v_samples.empty() ? "Sem dados no canal de injeção" : "Taxa de amostragem indisponível";
        return res;
    }

    auto diag = automotive::AutomotiveAnalyzer::analyze_injector(v_samples, sample_rate, i_samples);

    res["valid"] = diag.valid;
    res["injection_time_ms"] = diag.injection_time_ms;
    res["flyback_voltage_v"] = diag.flyback_voltage_v;
    res["supply_voltage_v"] = diag.supply_voltage_v;
    res["peak_current_a"] = diag.peak_current_a;
    res["duty_cycle_percent"] = diag.duty_cycle_percent;
    res["quality_assessment"] = QString::fromStdString(diag.quality_assessment);
    res["report"] = QString::fromStdString(diag.format_report(channel));

    const auto report = res["report"].toString();
    if (report != diagnostic_text_) {
        diagnostic_text_ = report;
        emit diagnosticTextChanged(diagnostic_text_);
    }
    return res;
}

bool OscilloscopeController::startGenerator() {
    if (mode_ == 2) {
        return request_service_generator({{"op", "generator_start"}});
    }
    if (sim_device_) {
        if (!generator_configured_) {
            (void)uploadGeneratorPattern();
        }
        auto res = sim_device_->start_generator();
        if (res.has_value()) {
            generator_running_ = true;
            generator_state_origin_ = "inferred_confirmed";
            generator_last_error_.clear();
            emit generatorStateChanged();
            return true;
        } else {
            generator_state_origin_ = "unknown";
            const auto err_view = to_string(res.error());
            generator_last_error_ = QString::fromUtf8(err_view.data(), static_cast<qsizetype>(err_view.size()));
            emit generatorStateChanged();
            return false;
        }
    }
    return false;
}

bool OscilloscopeController::stopGenerator() {
    if (mode_ == 2) {
        return request_service_generator({{"op", "generator_stop"}});
    }
    if (sim_device_) {
        const auto res = sim_device_->stop_generator();
        if (!res) return false;
        generator_running_ = false;
        generator_state_origin_ = "inferred_confirmed";
        generator_last_error_.clear();
        emit generatorStateChanged();
        return true;
    }
    return false;
}

bool OscilloscopeController::uploadGeneratorPattern() {
    uint32_t period_us = 50;
    std::vector<uint8_t> positions;
    {
        std::lock_guard lock(generator_mutex_);
        period_us = static_cast<uint32_t>(std::clamp(std::round(generator_pattern_.step_us()), 1.0, 30000000.0));
        positions = generator_pattern_.to_byte_positions();
    }
    if (positions.empty()) return false;

    if (mode_ == 2) {
        QJsonArray arr;
        for (uint8_t b : positions) arr.append(b);
        return request_service_generator({{"op", "generator_configure"},
            {"period_us", static_cast<int>(period_us)}, {"pattern", arr}});
    }
    if (sim_device_) {
        auto res = sim_device_->configure_generator(period_us, positions);
        if (res.has_value()) {
            generator_backend_points_ = static_cast<int>(positions.size());
            generator_backend_step_us_ = period_us;
            generator_configured_ = true;
            generator_state_origin_ = "inferred_confirmed";
            generator_last_error_.clear();
            emit generatorStateChanged();
            return true;
        } else {
            generator_state_origin_ = "unknown";
            const auto err_view = to_string(res.error());
            generator_last_error_ = QString::fromUtf8(err_view.data(), static_cast<qsizetype>(err_view.size()));
            emit generatorStateChanged();
            return false;
        }
    }
    return false;
}

bool OscilloscopeController::readbackGeneratorPattern() {
    if (mode_ == 2) {
        return request_service_generator({{"op", "generator_readback"}});
    }
    if (sim_device_) {
        auto res = sim_device_->readback_generator_pattern();
        if (res.has_value()) {
            {
                std::lock_guard lock(generator_mutex_);
                generator_pattern_.set_point_count(res->size());
                for (size_t i = 0; i < res->size(); ++i) {
                    generator_pattern_.set_point_mask(i, (*res)[i]);
                }
            }
            generator_backend_points_ = static_cast<int>(res->size());
            generator_state_origin_ = "device_reported";
            generator_last_error_.clear();
            emit generatorPatternChanged();
            emit generatorStateChanged();
            return true;
        } else {
            if (res.error() == core::DeviceError::NotSupported) {
                generator_readback_supported_ = false;
                emit generatorStateChanged();
                return false;
            }
            generator_state_origin_ = "unknown";
            const auto err_view = to_string(res.error());
            generator_last_error_ = QString::fromUtf8(err_view.data(), static_cast<qsizetype>(err_view.size()));
            emit generatorStateChanged();
            return false;
        }
    }
    return false;
}

void OscilloscopeController::set_generator_running(bool running) {
    if (running) {
        (void)startGenerator();
    } else {
        (void)stopGenerator();
    }
}

int OscilloscopeController::generator_point_count() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return static_cast<int>(generator_pattern_.point_count());
}

int OscilloscopeController::generator_track_count() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return static_cast<int>(generator_pattern_.track_count());
}

double OscilloscopeController::generator_step_us() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_.step_us();
}

double OscilloscopeController::generator_frequency_hz() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_.frequency_hz();
}

double OscilloscopeController::generator_rpm() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_.rpm(true);
}

QString OscilloscopeController::generator_preset_name() const {
    std::lock_guard lock(generator_mutex_);
    return QString::fromStdString(generator_pattern_.name());
}

bool OscilloscopeController::loadGeneratorSqu(const QString& path) {
    const QString local = QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : path;
    auto res = generator::DigitalPatternModel::load_squ_file(QFileInfo(local).filesystemFilePath());
    if (!res.has_value()) {
        generator_last_error_ = QString::fromStdString(res.error());
        emit generatorStateChanged();
        return false;
    }
    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_ = std::move(*res);
    }
    generator_last_error_.clear();
    emit generatorPatternChanged();
    emit generatorStateChanged();
    return true;
}

bool OscilloscopeController::saveGeneratorSqu(const QString& path) const {
    const QString local = QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : path;
    std::lock_guard lock(generator_mutex_);
    auto res = generator_pattern_.save_squ_file(QFileInfo(local).filesystemFilePath());
    return res.has_value();
}

bool OscilloscopeController::applyGeneratorPreset(const QString& presetName) {
    {
        std::lock_guard lock(generator_mutex_);
        if (presetName == "Default" || presetName == "Padrao") {
            generator_pattern_ = generator::DigitalPatternModel::make_default();
        } else if (presetName == "SquareWave" || presetName == "OndaQuadrada") {
            generator_pattern_ = generator::DigitalPatternModel::make_square_wave(1000.0, 40, 0.5);
        } else if (presetName == "CKP_60_2" || presetName == "CKP60_2") {
            generator_pattern_ = generator::DigitalPatternModel::make_ckp_60_2(1000.0, 720, true, 1, 90.0);
        } else if (presetName == "CKP_36_1" || presetName == "CKP36_1") {
            generator_pattern_ = generator::DigitalPatternModel::make_ckp_36_1(1000.0, 720, true, 1, 90.0);
        } else if (presetName == "StepperFull" || presetName == "PassoFull") {
            generator_pattern_ = generator::DigitalPatternModel::make_stepper_motor(200.0, generator::StepperMode::FullStep, 10);
        } else if (presetName == "StepperWave" || presetName == "PassoWave") {
            generator_pattern_ = generator::DigitalPatternModel::make_stepper_motor(200.0, generator::StepperMode::WaveDrive, 10);
        } else if (presetName == "StepperHalf" || presetName == "PassoHalf") {
            generator_pattern_ = generator::DigitalPatternModel::make_stepper_motor(400.0, generator::StepperMode::HalfStep, 10);
        } else {
            return false;
        }
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorPointCount(int points) {
    if (points <= 0 || points > 1440) return false;
    {
        std::lock_guard lock(generator_mutex_);
        if (!generator_pattern_.set_point_count(static_cast<size_t>(points))) return false;
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorStepUs(double stepUs) {
    {
        std::lock_guard lock(generator_mutex_);
        if (!generator_pattern_.set_step_us(stepUs)) return false;
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorFrequency(double freqHz) {
    {
        std::lock_guard lock(generator_mutex_);
        if (!generator_pattern_.set_frequency_hz(freqHz)) return false;
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorRpm(double rpm, bool degrees720) {
    {
        std::lock_guard lock(generator_mutex_);
        if (!generator_pattern_.set_rpm(rpm, degrees720)) return false;
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorBit(int point, int track, bool high) {
    bool ok = false;
    {
        std::lock_guard lock(generator_mutex_);
        ok = generator_pattern_.set_bit(static_cast<size_t>(point), static_cast<size_t>(track), high);
    }
    if (ok) emit generatorPatternChanged();
    return ok;
}

bool OscilloscopeController::setGeneratorRange(int first, int last, int track, bool high) {
    {
        std::lock_guard lock(generator_mutex_);
        if (first < 0 || last < first || last >= static_cast<int>(generator_pattern_.point_count()) ||
            track < 0 || track >= generator_pattern_.track_count()) {
            return false;
        }
        generator_pattern_.set_track_pulse(track, first, last - first + 1, high);
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::toggleGeneratorBit(int point, int track) {
    bool ok = false;
    {
        std::lock_guard lock(generator_mutex_);
        ok = generator_pattern_.toggle_bit(static_cast<size_t>(point), static_cast<size_t>(track));
    }
    if (ok) emit generatorPatternChanged();
    return ok;
}

void OscilloscopeController::invertGeneratorTrack(int track) {
    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_.invert_track(static_cast<size_t>(track));
    }
    emit generatorPatternChanged();
}

void OscilloscopeController::clearGeneratorPattern() {
    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_.clear_all();
    }
    emit generatorPatternChanged();
}

int OscilloscopeController::getGeneratorPointMask(int point) const {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_.get_point_mask(static_cast<size_t>(point));
}

QList<int> OscilloscopeController::getGeneratorTrackSamples(int track) const {
    std::vector<uint8_t> raw;
    {
        std::lock_guard lock(generator_mutex_);
        raw = generator_pattern_.get_track_samples(static_cast<size_t>(track));
    }
    QList<int> result;
    result.reserve(static_cast<qsizetype>(raw.size()));
    for (uint8_t v : raw) {
        result.append(v ? 1 : 0);
    }
    return result;
}

generator::DigitalPatternModel OscilloscopeController::generator_pattern_snapshot() const {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_;
}

QVariantMap OscilloscopeController::getGeneratorSummary() const {
    std::lock_guard lock(generator_mutex_);
    QVariantMap map;
    map["name"] = QString::fromStdString(generator_pattern_.name());
    map["running"] = generator_running_;
    map["points"] = static_cast<qulonglong>(generator_pattern_.point_count());
    map["tracks"] = static_cast<int>(generator_pattern_.track_count());
    map["step_us"] = generator_pattern_.step_us();
    map["period_us"] = generator_pattern_.total_period_us();
    map["frequency_hz"] = generator_pattern_.frequency_hz();
    map["rpm"] = generator_pattern_.rpm(true);
    map["valid"] = generator_pattern_.is_valid();
    map["error"] = QString::fromStdString(generator_pattern_.validation_error());
    return map;
}

// ============================================================================
// Persistência de Sessões, Configurações e Preferências (G32)
// ============================================================================

void OscilloscopeController::set_theme(const QString& t) {
    if (theme_ != t) {
        theme_ = t;
        emit preferencesChanged();
        emit channelConfigChanged(-1);
    }
}

void OscilloscopeController::set_grid_style(const QString& s) {
    if (grid_style_ != s) {
        grid_style_ = s;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_grid_intensity(double i) {
    i = std::clamp(i, 0.05, 1.0);
    if (std::abs(grid_intensity_ - i) > 1e-4) {
        grid_intensity_ = i;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_show_grid(bool show) {
    if (show_grid_ != show) {
        show_grid_ = show;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_show_sidebar(bool show) {
    if (show_sidebar_ != show) {
        show_sidebar_ = show;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_show_measurements(bool show) {
    if (show_measurements_ != show) {
        show_measurements_ = show;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_language(const QString& lang) {
    if (language_ != lang) {
        language_ = lang;
        emit preferencesChanged();
        emit measurementsUpdated();
    }
}

bool OscilloscopeController::saveSession(const QString& filePath) {
    if (filePath.trimmed().isEmpty()) return false;

    storage::SessionDocument doc = storage::SessionDocument::create_default();
    doc.session_name = "Sessão LibreScope";

    // 1. Aquisição
    doc.acquisition.device = service_device_.isEmpty() ? (mode_ == 2 ? "usb" : "sim") : service_device_.toStdString();
    doc.acquisition.mode = service_mode().toStdString();
    doc.acquisition.sample_rate_code = service_rate();
    doc.acquisition.timebase_index = timebase_index_;
    int active_mask = 0;
    for (int ch = 0; ch < 8; ++ch) {
        if (isChannelActive(ch)) active_mask |= (1 << ch);
    }
    doc.acquisition.channel_mask = (active_mask > 0) ? active_mask : 0x0F;

    // 2. Trigger
    doc.trigger.channel = trigger_channel_;
    doc.trigger.slope = trigger_slope_;
    doc.trigger.level_volts = trigger_level_;
    doc.trigger.pre_trigger_percent = service_config_.value("pre_trigger_percent").toInt(50);
    doc.trigger.auto_trigger = (service_config_.value("trigger").toString() != "normal");

    // 3. Canais
    for (size_t ch = 0; ch < 8; ++ch) {
        doc.channels[ch].active = isChannelActive(static_cast<int>(ch));
        doc.channels[ch].range = channels_[ch].profile.range;
        doc.channels[ch].volt_div = channels_[ch].volt_div;
        doc.channels[ch].offset_volts = channels_[ch].offset_volts;
        doc.channels[ch].inverted = channels_[ch].inverted;
        doc.channels[ch].color = channels_[ch].color.name().toStdString();
        doc.channels[ch].probe_type = channels_[ch].probe_type;
        doc.channels[ch].probe = channels_[ch].profile.probe;
        doc.channels[ch].profile = channels_[ch].profile;
        doc.channel_measurements[ch] = {"vpp", "vrms", "freq", "vmax", "vmin"};
    }

    // 4. FFT
    doc.fft.enabled = fft_enabled_;
    doc.fft.channel = fft_channel_;
    doc.fft.window = fft_window_;
    doc.fft.scale = fft_scale_;
    doc.fft.size = fft_size_;

    // 5. Math
    doc.math.enabled = math_enabled_;
    doc.math.op = math_operator_;
    doc.math.channel_a = math_channel_a_;
    doc.math.channel_b = math_channel_b_;
    doc.math.scalar_b = math_scalar_b_;
    doc.math.use_scalar_b = math_use_scalar_b_;

    // 6. X-Y
    doc.xy.enabled = xy_mode_enabled_;
    doc.xy.channel_x = xy_channel_x_;
    doc.xy.channel_y = xy_channel_y_;
    doc.xy.deskew_seconds = xy_deskew_seconds_;

    // 7. Cursors
    doc.cursors.mode = cursor_mode_;
    doc.cursors.source = cursor_source_;
    doc.cursors.cursor1_time = cursor1_time_;
    doc.cursors.cursor2_time = cursor2_time_;
    doc.cursors.cursor1_voltage = cursor1_voltage_;
    doc.cursors.cursor2_voltage = cursor2_voltage_;

    // 8. REF
    {
        std::lock_guard lock(ref_mutex_);
        doc.reference.enabled = ref_enabled_;
        doc.reference.name = latest_ref_.name;
        doc.reference.source_description = latest_ref_.source_description;
        doc.reference.volt_div = latest_ref_.display_volt_div;
        doc.reference.offset_volts = latest_ref_.display_offset_volts;
        doc.reference.unit = core::to_string(latest_ref_.unit);
        doc.reference.nominal_range = static_cast<int>(latest_ref_.nominal_range);
        doc.reference.probe_attenuation = latest_ref_.probe_attenuation;
        doc.reference.acquisition = latest_ref_.acquisition;
        doc.reference.timing = latest_ref_.timing;
        doc.reference.samples = latest_ref_.samples;
        doc.reference.sample_rate_hz = latest_ref_.sample_rate_hz;
    }

    // 9. Generator
    {
        std::lock_guard lock(generator_mutex_);
        doc.generator.configured = generator_configured_;
        // REGRA DE SEGURANÇA G32: Salva sempre como running = false
        doc.generator.running = false;
        doc.generator.preset_name = generator_pattern_.name();
        doc.generator.step_us = generator_pattern_.step_us();
        doc.generator.point_count = static_cast<int>(generator_pattern_.point_count());
        doc.generator.track_count = static_cast<int>(generator_pattern_.track_count());
        doc.generator.pattern_bytes = generator_pattern_.to_byte_positions();
        doc.generator.initial_levels = generator_pattern_.initial_levels();
    }

    // 10. Preferences
    doc.preferences.theme = theme_.toStdString();
    doc.preferences.grid_style = grid_style_.toStdString();
    doc.preferences.grid_intensity = grid_intensity_;
    doc.preferences.show_grid = show_grid_;
    doc.preferences.show_sidebar = show_sidebar_;
    doc.preferences.show_measurements = show_measurements_;
    doc.preferences.language = language_.toStdString();

    const QUrl url(filePath);
    const auto local = url.isLocalFile() ? url.toLocalFile() : filePath;
    auto save_res = doc.save_to_file(QFileInfo(local).filesystemFilePath());
    if (!save_res.has_value()) {
        return false;
    }

    current_session_file_ = local;
    emit sessionFileChanged(current_session_file_);
    return true;
}

QVariantMap OscilloscopeController::restoreSession(const QString& filePath) {
    QVariantMap result;
    if (filePath.trimmed().isEmpty()) {
        result["success"] = false;
        result["error"] = "Caminho de arquivo inválido ou vazio.";
        return result;
    }

    const QUrl url(filePath);
    const auto local = url.isLocalFile() ? url.toLocalFile() : filePath;
    if (QFileInfo(local).suffix().compare(QStringLiteral("set"), Qt::CaseInsensitive) == 0) {
        if (mode_ != 0) {
            return {{"success", false}, {"error", tr("Selecione o modo Sintético para importar ajustes verticais SET.")}};
        }
        std::ifstream input(QFileInfo(local).filesystemFilePath(), std::ios::binary);
        if (!input) return {{"success", false}, {"error", tr("Não foi possível abrir o arquivo SET.")}};
        const auto settings = storage::read_scope_set_channels(input);
        if (!settings) {
            return {{"success", false}, {"error", settings.error() == storage::ScopeSetError::InvalidHeader
                ? tr("Cabeçalho SET inválido.") : tr("Tabela de canais SET truncada.")}};
        }
        auto doc = storage::SessionDocument::create_default();
        doc.trigger.channel = trigger_channel_;
        doc.trigger.level_volts = trigger_level_;
        for (size_t ch = 0; ch < channels_.size(); ++ch) {
            doc.channels[ch].profile = channels_[ch].profile;
            doc.channels[ch].offset_volts = channels_[ch].offset_volts;
        }
        const auto applied = storage::apply_scope_set_vertical(*settings, doc);
        if (!applied) return {{"success", false}, {"error", QString::fromStdString(applied.error())}};

        std::array<bool, 8> activation_changed{};
        {
            std::lock_guard lock(data_mutex_);
            for (size_t ch = 0; ch < channels_.size(); ++ch) {
                activation_changed[ch] = channels_[ch].active != doc.channels[ch].active;
                channels_[ch].active = doc.channels[ch].active;
                if (!settings->channels[ch]) continue;
                channels_[ch].volt_div = doc.channels[ch].volt_div;
                channels_[ch].offset_volts = doc.channels[ch].offset_volts;
                channels_[ch].inverted = doc.channels[ch].inverted;
                channels_[ch].profile = doc.channels[ch].profile;
                channels_[ch].probe_type = doc.channels[ch].probe_type;
                if (latest_batch_.source != core::SignalSource::RecordingReplay) {
                    latest_batch_.transforms[ch] = channels_[ch].profile.to_transform();
                }
            }
        }
        trigger_level_ = doc.trigger.level_volts;
        if (std::ranges::any_of(activation_changed, [](bool changed) { return changed; }))
            sync_synthetic_channels();
        for (size_t ch = 0; ch < channels_.size(); ++ch) {
            if (settings->channels[ch] || activation_changed[ch]) emit channelConfigChanged(static_cast<int>(ch));
        }
        emit triggerConfigChanged();
        const bool coupling_pending = applied->coupling_omitted;
        const bool bandwidth_pending = applied->bandwidth_limit_omitted;
        QString notice;
        if (coupling_pending && bandwidth_pending)
            notice = tr("O acoplamento e o limite de banda do arquivo SET não foram aplicados.");
        else if (coupling_pending)
            notice = tr("O acoplamento do arquivo SET não foi aplicado.");
        else if (bandwidth_pending)
            notice = tr("O limite de banda do arquivo SET não foi aplicado.");
        return {{"success", true}, {"imported_set", true}, {"import_notice", notice}};
    }
    auto [opt_doc, res] = storage::SessionDocument::load_from_file(QFileInfo(local).filesystemFilePath());
    if (!opt_doc.has_value()) {
        result["success"] = false;
        result["error"] = QString::fromStdString(res.error);
        return result;
    }

    const auto& doc = *opt_doc;

    if (generator_request_pending_) {
        result["success"] = false;
        result["error"] = tr("Aguarde a resposta do gerador antes de restaurar a sessão.");
        return result;
    }

    if (generator_running_ && (mode_ == 2 || !stopGenerator())) {
        result["success"] = false;
        result["error"] = tr("Pare o gerador antes de restaurar a sessão.");
        return result;
    }

    // 1. Canais
    for (size_t ch = 0; ch < 8; ++ch) {
        channels_[ch].active = doc.channels[ch].active;
        channels_[ch].volt_div = doc.channels[ch].volt_div;
        channels_[ch].offset_volts = doc.channels[ch].offset_volts;
        channels_[ch].inverted = doc.channels[ch].inverted;
        channels_[ch].color = QColor(QString::fromStdString(doc.channels[ch].color));
        channels_[ch].probe_type = doc.channels[ch].probe_type;
        channels_[ch].profile = doc.channels[ch].profile;
        emit channelConfigChanged(static_cast<int>(ch));
    }

    sync_synthetic_channels();

    // 2. Base de tempo e Trigger
    set_timebase_index(doc.acquisition.timebase_index);
    set_trigger_channel(doc.trigger.channel);
    set_trigger_slope(doc.trigger.slope);
    set_trigger_level(doc.trigger.level_volts);

    // 3. Ferramentas Analíticas
    set_fft_enabled(doc.fft.enabled);
    set_fft_channel(doc.fft.channel);
    set_fft_window(doc.fft.window);
    set_fft_scale(doc.fft.scale);
    set_fft_size(doc.fft.size);

    set_math_enabled(doc.math.enabled);
    set_math_operator(doc.math.op);
    set_math_channel_a(doc.math.channel_a);
    set_math_channel_b(doc.math.channel_b);
    set_math_scalar_b(doc.math.scalar_b);
    set_math_use_scalar_b(doc.math.use_scalar_b);

    set_xy_mode_enabled(doc.xy.enabled);
    set_xy_channel_x(doc.xy.channel_x);
    set_xy_channel_y(doc.xy.channel_y);
    set_xy_deskew_seconds(doc.xy.deskew_seconds);

    set_cursor_mode(doc.cursors.mode);
    set_cursor_source(doc.cursors.source);
    set_cursor1_time(doc.cursors.cursor1_time);
    set_cursor2_time(doc.cursors.cursor2_time);
    set_cursor1_voltage(doc.cursors.cursor1_voltage);
    set_cursor2_voltage(doc.cursors.cursor2_voltage);

    // 4. Curva de Referência (REF)
    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = {};
        if (!doc.reference.samples.empty()) {
            latest_ref_.name = doc.reference.name;
            latest_ref_.source_description = doc.reference.source_description;
            latest_ref_.display_volt_div = doc.reference.volt_div;
            latest_ref_.display_offset_volts = doc.reference.offset_volts;
            for (int i = 0; i <= static_cast<int>(core::PhysicalUnit::VoltsSquared); ++i) {
                const auto unit = static_cast<core::PhysicalUnit>(i);
                if (core::to_string(unit) == doc.reference.unit) {
                    latest_ref_.unit = unit;
                    break;
                }
            }
            latest_ref_.nominal_range = static_cast<core::VoltageRange>(doc.reference.nominal_range);
            latest_ref_.probe_attenuation = static_cast<float>(doc.reference.probe_attenuation);
            latest_ref_.acquisition = doc.reference.acquisition;
            latest_ref_.timing = doc.reference.timing;
            latest_ref_.samples = doc.reference.samples;
            latest_ref_.sample_rate_hz = doc.reference.sample_rate_hz;
            latest_ref_.statistics = dsp::SignalProcessor::calculate_all_measurements(
                latest_ref_.samples, latest_ref_.sample_rate_hz);
            latest_ref_.visible = true;
            ref_enabled_ = doc.reference.enabled;
        } else {
            ref_enabled_ = false;
        }
    }
    emit referenceChanged();

    if (cursor_mode_ > 0 && cursor_source_ == 9) trigger_cursor_calculation();

    // 5. Gerador Digital D0..D7
    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_.set_point_count(static_cast<size_t>(doc.generator.point_count));
        generator_pattern_.set_step_us(doc.generator.step_us);
        generator_pattern_.set_track_count(static_cast<uint16_t>(doc.generator.track_count));
        generator_pattern_.set_name(doc.generator.preset_name);
        generator_pattern_.set_initial_levels(doc.generator.initial_levels);
        if (!doc.generator.pattern_bytes.empty()) {
            for (size_t p = 0; p < doc.generator.pattern_bytes.size() && p < generator_pattern_.point_count(); ++p) {
                generator_pattern_.set_point_mask(p, doc.generator.pattern_bytes[p]);
            }
        }
        if (mode_ != 2) {
            generator_configured_ = doc.generator.configured;
            generator_running_ = false;
        }
    }
    emit generatorPatternChanged();
    emit generatorStateChanged();

    // 6. Preferências e Layout
    theme_ = QString::fromStdString(doc.preferences.theme);
    grid_style_ = QString::fromStdString(doc.preferences.grid_style);
    grid_intensity_ = doc.preferences.grid_intensity;
    show_grid_ = doc.preferences.show_grid;
    show_sidebar_ = doc.preferences.show_sidebar;
    show_measurements_ = doc.preferences.show_measurements;
    language_ = QString::fromStdString(doc.preferences.language);
    emit preferencesChanged();

    // 7. Sincronização com o Serviço e Hardware
    if (service_ready()) {
        int mask = doc.acquisition.channel_mask;
        if (mask < 1 || mask > 255) {
            mask = 0;
            for (int ch = 0; ch < 8; ++ch) if (channels_[ch].active) mask |= (1 << ch);
            if (mask == 0) mask = 0x0F;
        }
        configureServiceMask(service_device_.isEmpty() ? "sim" : service_device_,
                             mask, doc.acquisition.sample_rate_code,
                             QString::fromStdString(doc.acquisition.mode));
    }

    current_session_file_ = local;
    emit sessionFileChanged(current_session_file_);

    session_warnings_.clear();
    for (const auto& w : res.warnings) {
        session_warnings_.append(QString::fromStdString(w));
    }
    emit sessionWarningsChanged();

    QStringList sections;
    for (const auto& s : res.sections_restored) {
        sections.append(QString::fromStdString(s));
    }

    result["success"] = true;
    result["warnings"] = session_warnings_;
    result["sections_restored"] = sections;
    return result;
}

void OscilloscopeController::resetToDefaults() {
    if (generator_request_pending_) {
        session_warnings_ = {tr("Aguarde a resposta do gerador antes de restaurar os padrões.")};
        emit sessionWarningsChanged();
        return;
    }
    if (generator_running_ && (mode_ == 2 || !stopGenerator())) {
        session_warnings_ = {tr("Pare o gerador antes de restaurar os padrões.")};
        emit sessionWarningsChanged();
        return;
    }
    auto default_doc = storage::SessionDocument::create_default();

    for (size_t ch = 0; ch < 8; ++ch) {
        channels_[ch].active = default_doc.channels[ch].active;
        channels_[ch].volt_div = default_doc.channels[ch].volt_div;
        channels_[ch].offset_volts = default_doc.channels[ch].offset_volts;
        channels_[ch].inverted = default_doc.channels[ch].inverted;
        channels_[ch].color = OFFICIAL_CHANNEL_COLORS[ch];
        channels_[ch].probe_type = calibration::ProbeType::Voltage1X;
        channels_[ch].profile = calibration::CalibrationProfile::make_nominal(
            static_cast<uint8_t>(ch), core::VoltageRange::Range_20V);
        emit channelConfigChanged(static_cast<int>(ch));
    }

    sync_synthetic_channels();
    set_timebase_index(default_doc.acquisition.timebase_index);
    set_trigger_channel(default_doc.trigger.channel);
    set_trigger_slope(default_doc.trigger.slope);
    set_trigger_level(default_doc.trigger.level_volts);

    set_fft_enabled(false);
    set_math_enabled(false);
    set_xy_mode_enabled(false);
    set_cursor_mode(0);

    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = {};
        ref_enabled_ = false;
    }
    emit referenceChanged();

    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_ = generator::DigitalPatternModel::make_square_wave(1000.0, 40);
        if (mode_ != 2) {
            generator_configured_ = false;
            generator_running_ = false;
        }
    }
    emit generatorPatternChanged();
    emit generatorStateChanged();

    theme_ = "dark";
    grid_style_ = "full";
    grid_intensity_ = 0.3;
    show_grid_ = true;
    show_sidebar_ = true;
    show_measurements_ = true;
    language_ = "pt-BR";
    emit preferencesChanged();

    if (service_ready()) {
        configureServiceMask(service_device_.isEmpty() ? "sim" : service_device_,
                             0x0F, default_doc.acquisition.sample_rate_code, "triggered");
    }

    current_session_file_.clear();
    emit sessionFileChanged(current_session_file_);
    session_warnings_.clear();
    emit sessionWarningsChanged();
}

QVariantMap OscilloscopeController::getSessionSummary() const {
    QVariantMap summary;
    summary["sessionFile"] = current_session_file_;
    summary["theme"] = theme_;
    summary["gridStyle"] = grid_style_;
    summary["gridIntensity"] = grid_intensity_;
    summary["language"] = language_;
    summary["timebase"] = timebase_string();
    summary["triggerChannel"] = trigger_channel_ + 1;
    summary["triggerLevel"] = trigger_level_;
    summary["fftEnabled"] = fft_enabled_;
    summary["mathEnabled"] = math_enabled_;
    summary["xyEnabled"] = xy_mode_enabled_;
    summary["cursorsEnabled"] = (cursor_mode_ != 0);
    summary["refEnabled"] = ref_enabled_;
    summary["generatorConfigured"] = generator_configured_;
    summary["generatorRunning"] = generator_running_;

    QVariantList ch_list;
    for (int i = 0; i < 8; ++i) {
        QVariantMap ch_info;
        ch_info["channel"] = i + 1;
        ch_info["active"] = isChannelActive(i);
        ch_info["voltDiv"] = getChannelVoltDiv(i);
        ch_info["offset"] = getChannelOffset(i);
        ch_info["probe"] = getChannelProbe(i);
        ch_info["inverted"] = isChannelInverted(i);
        ch_list.append(ch_info);
    }
    summary["channels"] = ch_list;
    return summary;
}

// ============================================================================
// Exportação de Imagens, Relatórios e Dados Técnicos (G33)
// ============================================================================

namespace {

std::filesystem::path report_output_path(const QString& path) {
    const QUrl url(path);
    return QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath();
}

storage::WaveformExportData prepare_export_data(
    double sample_rate_hz,
    int timebase_index,
    int trigger_ch,
    int trigger_slope,
    double trigger_level,
    const std::array<ChannelPresentationConfig, 8>& channels,
    const std::array<core::ChannelStatistics, 8>& stats,
    const core::SampleBatch& batch,
    const dsp::ReferenceTrace& ref,
    bool ref_enabled,
    bool generator_configured,
    const generator::DigitalPatternModel& gen_pattern)
{
    storage::WaveformExportData d;
    if (batch.max_voltage_sample_count() > 0) {
        d.source = batch.source;
        d.time_quality = batch.time_quality;
        d.gap_before = batch.has_gap_before();
        d.gap_duration_ns = batch.gap_duration_ns;
    }
    d.sample_rate_hz = std::isfinite(sample_rate_hz) && sample_rate_hz > 0.0 ? sample_rate_hz : 0.0;
    d.timebase_index = timebase_index;

    static const double TIMEBASE_SECONDS[] = {
        1e-6, 2.5e-6, 5e-6, 10e-6, 25e-6, 50e-6, 100e-6, 250e-6, 500e-6, 1e-3, 2.5e-3
    };
    if (timebase_index >= 0 && timebase_index < 11) {
        d.timebase_s_per_div = TIMEBASE_SECONDS[timebase_index];
    } else {
        d.timebase_s_per_div = 1e-3;
    }

    d.trigger_description = "CH" + std::to_string(trigger_ch + 1) +
        (trigger_slope == 0 ? " Borda de Subida @ " : " Borda de Descida @ ") +
        std::to_string(trigger_level) + " V";

    for (size_t ch = 0; ch < 8; ++ch) {
        d.channels[ch].channel_id = static_cast<int>(ch + 1);
        d.channels[ch].active = channels[ch].active;
        d.channels[ch].name = "CH" + std::to_string(ch + 1);
        d.channels[ch].volt_div = channels[ch].volt_div;
        d.channels[ch].offset_volts = channels[ch].offset_volts;
        d.channels[ch].inverted = channels[ch].inverted;
        d.channels[ch].color = channels[ch].color.name().toStdString();
        d.channels[ch].probe_name = channels[ch].profile.probe.name;
        d.channels[ch].unit = core::to_string(batch.has_voltage_samples(ch)
            ? batch.transforms[ch].unit : channels[ch].profile.probe.unit);
        d.channels[ch].stats = stats[ch];

        if (batch.has_voltage_samples(ch)) {
            d.channels[ch].samples = batch.channels[ch];
        }
    }

    if (ref_enabled && !ref.empty()) {
        storage::WaveformExportData::ChannelData ref_d;
        ref_d.channel_id = 9;
        ref_d.active = true;
        ref_d.name = ref.name.empty() ? "REF" : ref.name;
        ref_d.volt_div = ref.display_volt_div;
        ref_d.offset_volts = ref.display_offset_volts;
        ref_d.unit = core::to_string(ref.unit);
        ref_d.color = "#7F56D9";
        ref_d.samples = ref.samples;
        ref_d.stats = ref.statistics;
        d.reference_trace = std::move(ref_d);
        d.reference_sample_rate_hz = ref.sample_rate_hz;
    }

    if (generator_configured) {
        d.generator_summary = gen_pattern.name() + " (" + std::to_string(gen_pattern.point_count()) +
            " pts @ " + std::to_string(gen_pattern.step_us()) + " us)";
    }

    return d;
}

} // namespace

bool OscilloscopeController::exportImage(const QString& filePath, int width, int height,
                                         bool printFriendly, double startTime, double endTime) {
    if (filePath.trimmed().isEmpty()) {
        report_export_error_ = "Caminho de exportação vazio.";
        return false;
    }

    core::SampleBatch batch;
    double rate;
    {
        std::lock_guard lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, latest_ref_, ref_enabled_, generator_configured_, generator_pattern_);

    storage::ReportOptions opt;
    opt.chart_width = width;
    opt.chart_height = height;
    opt.print_friendly = printFriendly;
    opt.start_time_s = startTime;
    opt.end_time_s = endTime;

    auto res = storage::ReportGenerator::export_waveform_image_file(report_output_path(filePath), data, opt);
    report_export_error_ = res ? QString{} : QString::fromStdString(res.error());
    return res.has_value();
}

bool OscilloscopeController::exportPdfReport(const QString& filePath, const QVariantMap& reportOptions) {
    if (filePath.trimmed().isEmpty()) {
        report_export_error_ = "Caminho de exportação vazio.";
        return false;
    }

    core::SampleBatch batch;
    double rate;
    {
        std::lock_guard lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, latest_ref_, ref_enabled_, generator_configured_, generator_pattern_);

    storage::ReportOptions opt = storage::ReportOptions::from_variant_map(reportOptions);

    auto res = storage::ReportGenerator::generate_pdf_report(report_output_path(filePath), data, opt);
    report_export_error_ = res ? QString{} : QString::fromStdString(res.error());
    return res.has_value();
}

bool OscilloscopeController::exportHtmlReport(const QString& filePath, const QVariantMap& reportOptions) {
    if (filePath.trimmed().isEmpty()) {
        report_export_error_ = "Caminho de exportação vazio.";
        return false;
    }

    core::SampleBatch batch;
    double rate;
    {
        std::lock_guard lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, latest_ref_, ref_enabled_, generator_configured_, generator_pattern_);

    storage::ReportOptions opt = storage::ReportOptions::from_variant_map(reportOptions);

    auto res = storage::ReportGenerator::generate_html_report(report_output_path(filePath), data, opt);
    report_export_error_ = res ? QString{} : QString::fromStdString(res.error());
    return res.has_value();
}

bool OscilloscopeController::exportData(const QString& filePath, const QString& format, double startTime, double endTime) {
    if (filePath.trimmed().isEmpty()) {
        report_export_error_ = "Caminho de exportação vazio.";
        return false;
    }

    core::SampleBatch batch;
    double rate;
    {
        std::lock_guard lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, latest_ref_, ref_enabled_, generator_configured_, generator_pattern_);

    auto res = storage::ReportGenerator::export_data_table(
        report_output_path(filePath), data, format.toLower().toStdString(), startTime, endTime);
    report_export_error_ = res ? QString{} : QString::fromStdString(res.error());
    return res.has_value();
}

QVariantMap OscilloscopeController::getExportCapabilities() const {
    QVariantMap caps;
    caps["imageFormats"] = QStringList{"png", "jpg", "jpeg", "bmp"};
    caps["reportFormats"] = QStringList{"pdf", "html"};
    caps["tableFormats"] = QStringList{"csv", "txt", "tsv"};
    caps["supportsRegionSelection"] = true;
    caps["supportsPrintFriendly"] = true;
    caps["supports20Measurements"] = true;
    return caps;
}

} // namespace hantek::presentation

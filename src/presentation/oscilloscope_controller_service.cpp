// OscilloscopeController: attachment to the acquisition service.
//
// The service is reached through ServiceLink, which speaks the typed binary
// RPC and hands this controller presentation views (RemoteStatus,
// RemoteFrame). QML keeps reading the confirmed settings as a JSON-like
// object (service_settings()); ServiceLink converts it back to the typed
// configuration. No JSON crosses the process boundary.
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/service/ipc_limits.hpp"
#include "hantek/service/socket_name.hpp"
#include "hantek/presentation/remote_view.hpp"

#include <QJsonArray>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace hantek::presentation {



void OscilloscopeController::setup_service() {
    connect(&service_link_, &ServiceLink::connected, this, [this] {
        service_status_ = tr("Conectado ao serviço");
        update_service_subscription(true);
        emit serviceChanged();
    });
    connect(&service_link_, &ServiceLink::disconnected, this, [this](const QString& reason) {
        if (mode_ != 2) return;
        fail_service_connection(reason.isEmpty() || reason == "service disconnected"
                                    ? tr("Serviço desconectado. Estado remoto desconhecido.")
                                    : reason == "no reply from the service"
                                          ? tr("Tempo limite de resposta do serviço. Estado remoto desconhecido.")
                                          : reason);
    });
    service_link_.on_status = [this](const RemoteStatus& status) { apply_remote_status(status); };
    service_link_.on_frame = [this](std::optional<RemoteFrame> frame) {
        if (mode_ != 2 || service_gap_pending_) return;
        if (!frame) return fail_service_connection(tr("Resposta inválida do serviço"));
        apply_remote_frame(std::move(*frame));
    };
}

// Applies a command's outcome: the confirmed status or the refusal.
ServiceLink::Done OscilloscopeController::service_outcome(bool generator, bool history) {
    return [this, generator, history](ServiceLink::Outcome outcome) {
        if (!outcome) return service_failed(outcome.error(), generator, history);
        apply_remote_status(*outcome);
        if (history) emit historyTelemetryChanged();
        if (generator) {
            generator_request_pending_ = false;
            emit generatorStateChanged();
        }
    };
}

// Preview frames are pushed by the service; the shape follows FFT and Roll needs.
void OscilloscopeController::update_service_subscription(bool force) {
    if (mode_ != 2 || !service_link_.ready()) return;
    const bool roll = service_mode() == "roll";
    const int points = roll && spectrum_.enabled() && spectrum_.size() > 4096 ? spectrum_.size() : 0;
    service_link_.subscribe_preview(roll, points, service_outcome(), force);
}

void OscilloscopeController::attach_service() {
    if (service_link_.ready()) return;
    if (service_link_.connecting()) return;
    service_status_ = tr("Conectando ao serviço");
    emit serviceChanged();
    const auto name = qEnvironmentVariable("LIBRESCOPE_ENDPOINT", "librescope");
    const auto endpoint = service::socket_name(name);
    if (endpoint.isEmpty()) {
        service_status_ = tr("Private local socket directory or endpoint name unavailable");
        emit serviceChanged();
        return;
    }
    service_link_.open(endpoint);
}

void OscilloscopeController::fail_service_connection(const QString& reason) {
    detach_service();
    service_status_ = service_error_ = reason;
    service_config_ = {};
    service_gap_pending_ = false;
    clear_service_samples();
    generator_state_origin_ = "unknown";
    emit serviceChanged();
    emit generatorStateChanged();
}

void OscilloscopeController::clear_service_samples() {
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
    service_link_.close();
    service_error_.clear();
    service_capture_generation_.reset();
    is_running_ = false;
    if (generator_request_pending_) {
        generator_request_pending_ = false;
        generator_state_origin_ = "unknown";
        generator_last_error_ = tr("Operação do gerador interrompida. Estado remoto desconhecido.");
        emit generatorStateChanged();
    }
    emit runningChanged(false);
}

void OscilloscopeController::service_failed(const QString& error, bool generator, bool history) {
    service_error_ = error;
    if (service_error_.isEmpty()) service_error_ = tr("Resposta inválida do serviço");
    service_status_ = service_error_;
    if (history) emit historyTelemetryChanged();
    if (generator) {
        generator_last_error_ = service_error_;
        generator_state_origin_ = "unknown";
        generator_request_pending_ = false;
        emit generatorStateChanged();
    }
    emit serviceChanged();
}

void OscilloscopeController::configureService(const QString& device, int channels, int rate) {
    if (channels < 1 || channels > 8) return;
    request_service_configuration(device, QJsonObject{{"mode", "triggered"}, {"storage", "volts"}, {"rate", rate},
                                                      {"channel_mask", (1 << channels) - 1}});
}

void OscilloscopeController::configureServiceMask(const QString& device, int mask, int rate, const QString& mode,
                                                 const QJsonObject& settings) {
    if (mask < 1 || mask > 255 || service_config_.isEmpty()) return;
    const auto selected_mode = mode.isEmpty() ? (device == service_device_ ? service_mode() : QString("triggered")) : mode;
    QJsonObject config = device == service_device_ ? service_config_ :
        QJsonObject{{"mode", "triggered"}, {"storage", "volts"}};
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
        for (const auto field : {"trigger", "trigger_edge", "trigger_level_volts", "pre_trigger_percent"})
            config.remove(field);
    }
    // Probes and inverts of channels leaving the selection are dropped.
    for (const auto field : {"channel_probes", "channel_inverts"}) {
        auto map = config.value(field).toObject();
        for (int ch = 1; ch <= 8; ++ch)
            if (!(mask & (1 << (ch - 1)))) map.remove(QString::number(ch));
        if (map.isEmpty()) config.remove(field);
        else config[field] = map;
    }
    config["channel_mask"] = mask;
    config["rate"] = rate;
    request_service_configuration(device, config);
}

void OscilloscopeController::request_service_configuration(const QString& device, const QJsonObject& settings,
                                                           const QString& preset, const QString& procedure) {
    if (!service_link_.ready()) return;
    const bool exact = !preset.isEmpty();
    const auto sent = service_link_.configure(device, settings, exact,
        [this, preset, procedure](ServiceLink::Outcome outcome, bool confirmed) {
            if (!outcome) return service_failed(outcome.error());
            apply_remote_status(*outcome);
            if (preset.isEmpty()) return;
            if (confirmed && apply_confirmed_preset(preset)) {
                active_procedure_id_ = procedure;
            } else {
                service_status_ = service_error_ = tr("O serviço não confirmou a configuração do preset");
                emit serviceChanged();
            }
        });
    if (sent == ServiceLink::Configure::Invalid) {
        service_status_ = service_error_ = tr("Configuração inválida");
        emit serviceChanged();
    } else if (sent == ServiceLink::Configure::Sent) {
        service_error_.clear();
    }
}

void OscilloscopeController::request_service_acquisition(bool single) {
    if (!service_link_.ready()) return;
    ServiceLink::RecordingOptions options;
    if (recording_segment_mib_ > 0) options.rotate_bytes = std::uint64_t(recording_segment_mib_) * 1024 * 1024;
    if (recording_segment_seconds_ > 0) options.rotate_seconds = std::uint64_t(recording_segment_seconds_);
    if (recording_disk_reserve_mib_ >= 0) options.disk_reserve_bytes = std::uint64_t(recording_disk_reserve_mib_) * 1024 * 1024;
    options.sync_on_close = recording_sync_on_close_;
    if (recording_flush_ms_ > 0) options.flush_ms = static_cast<std::uint32_t>(recording_flush_ms_);
    service_error_.clear();
    service_link_.start(options, single, service_outcome());
}

void OscilloscopeController::request_service_stop(bool cancel) {
    if (service_link_.ready()) service_link_.stop(cancel, service_outcome());
}

void OscilloscopeController::request_service_history(std::uint64_t bytes) {
    if (service_link_.ready()) service_link_.set_history_budget(bytes, service_outcome(false, true));
}

bool OscilloscopeController::request_service_generator(GeneratorCommand command, std::uint32_t period_us,
                                                       std::vector<std::uint8_t> positions) {
    if (generator_request_pending_) return false;
    if (!service_link_.ready()) {
        generator_last_error_ = tr("Serviço desconectado");
        emit generatorStateChanged();
        return false;
    }
    generator_request_pending_ = true;
    generator_last_error_.clear();
    switch (command) {
    case GeneratorCommand::Start: service_link_.start_generator(service_outcome(true)); break;
    case GeneratorCommand::Stop: service_link_.stop_generator(service_outcome(true)); break;
    case GeneratorCommand::Upload:
        service_link_.configure_generator(period_us, std::move(positions), service_outcome(true));
        break;
    case GeneratorCommand::Readback:
        service_link_.read_generator([this](auto reply) {
            if (!reply) return service_failed(reply.error(), true);
            apply_remote_status(reply->status);
            apply_generator_readback(reply->supported, reply->pattern);
            generator_request_pending_ = false;
            emit generatorStateChanged();
        });
        break;
    }
    emit generatorStateChanged();
    return true;
}

void OscilloscopeController::apply_generator_readback(bool supported, const std::vector<std::uint8_t>& points) {
    generator_readback_supported_ = supported;
    if (!supported) return;
    if (points.empty() || points.size() > generator::DigitalPatternModel::kMaxPoints) {
        generator_state_origin_ = "unknown";
        generator_last_error_ = tr("Tabela de retorno do gerador inválida");
        return;
    }
    generator_editor_.assign_points(points);
    emit generatorPatternChanged();
}

void OscilloscopeController::apply_remote_status(const RemoteStatus& status) {
    // A reply or event that arrives after leaving the service mode is stale.
    if (mode_ != 2) return;
    if (service_capture_generation_ != status.capture_generation) {
        if (service_capture_generation_) clear_service_samples();
        service_capture_generation_ = status.capture_generation;
    }
    service_status_ = !status.error.isEmpty() ? status.error : (service_error_.isEmpty() ? status.state : service_error_);
    service_gap_pending_ = status.gap_pending;
    if (status.gap_text != replay_.position) {
        if (status.gap_pending) clear_service_samples();
        replay_.position = status.gap_text;
        emit replayPositionChanged();
    }
    const auto reported = std::tuple{status.history_retained_bytes, status.history_budget_bytes, status.history_blocks,
                                     status.history_duration_sec};
    auto current = std::tie(history_used_bytes_, history_budget_bytes_, history_blocks_count_, history_duration_sec_);
    if (current != reported) {
        current = reported;
        emit historyTelemetryChanged();
    }
    service_device_ = status.device;
    recording_manifest_ = status.manifest;
    const int old_mask = service_channel_mask();
    const auto old_trigger = std::tuple{trigger_channel(), trigger_level(), trigger_slope()};
    service_config_ = status.settings;
    const int mask = status.channel_mask;
    if (old_trigger != std::tuple{trigger_channel(), trigger_level(), trigger_slope()}) emit triggerConfigChanged();
    service_hidden_mask_ &= mask;
    for (int ch = 0; ch < 8; ++ch)
        if ((old_mask ^ mask) & (1 << ch)) emit channelConfigChanged(ch);
    if (status.active != is_running_) {
        is_running_ = status.active;
        emit runningChanged(status.active);
    }
    if (status.acquisition_state != acquisition_state_) {
        acquisition_state_ = status.acquisition_state;
        emit acquisitionStateChanged(acquisition_state_);
    }
    if (status.recording != is_recording_) {
        is_recording_ = status.recording;
        emit recordingChanged(is_recording_);
    }
    const auto& g = status.generator;
    const RemoteGenerator current_generator{generator_running_, generator_configured_, generator_output_uncertain_,
                                            generator_state_origin_, generator_last_error_, generator_backend_points_,
                                            generator_backend_step_us_};
    if (current_generator != g) {
        generator_running_ = g.running;
        generator_configured_ = g.configured;
        generator_output_uncertain_ = g.output_uncertain;
        generator_state_origin_ = g.origin;
        generator_last_error_ = g.error;
        generator_backend_points_ = g.points;
        generator_backend_step_us_ = g.step_us;
        emit generatorStateChanged();
    }
    update_service_subscription();
    emit serviceChanged();
}

void OscilloscopeController::apply_remote_frame(RemoteFrame&& frame) {
    display_sample_rate_hz_ = frame.display_sample_rate_hz;
    {
        std::lock_guard lock(data_mutex_);
        service_display_ = std::move(frame.display);
        service_analysis_has_transforms_ = frame.has_analysis;
        service_display_positions_ = std::move(frame.positions);
        service_source_span_ = frame.source_spans;
    }
    if (frame.has_analysis) {
        update_channel_measurements(frame.batch);
        refresh_automotive_analysis(frame.batch);
    } else {
        if (frame.measurements) stats_ = *frame.measurements;
        else stats_ = {};
        { std::lock_guard lock(data_mutex_); latest_batch_ = std::move(frame.batch); }
        refresh_replay_analysis();
    }
    emit dataUpdated();
    emit measurementsUpdated();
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

    QJsonObject settings{{"mode", QString::fromLatin1(mode)}, {"storage", service_config_.value("storage")},
        {"rate", static_cast<int>(rate - core::selectable_sample_rates.begin())},
        {"channel_mask", mask}, {"channel_probes", probes}, {"channel_inverts", inverts}};
    if (service_device_ == "usb") {
        settings["channel_ranges"] = ranges;
        if (preset->acquisition_mode == core::AcquisitionMode::Triggered) {
            const auto& trigger = preset->trigger;
            settings["trigger"] = trigger.auto_trigger ? "auto" : "normal";
            settings["trigger_edge"] = trigger.slope == core::TriggerSlope::Rising ? "rising" : "falling";
            settings["trigger_channel"] = trigger.channel + 1;
            settings["trigger_level_volts"] = trigger.level_volts;
            settings["pre_trigger_percent"] = trigger.pre_trigger_percent;
        }
    }
    request_service_configuration(service_device_, settings, presetId, procedureId);
    return true; // queued; confirmed state is committed by the reply
}

} // namespace hantek::presentation

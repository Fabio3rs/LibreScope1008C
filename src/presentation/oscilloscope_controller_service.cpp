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

#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QProcess>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace hantek::presentation {

namespace api = service::api;


void OscilloscopeController::setup_service() {
    connect(&service_link_, &ServiceLink::connected, this, [this] {
        service_error_.clear();
        service_status_ = tr("Conectado ao serviço");
        update_service_subscription(true);
        emit serviceChanged();
    });
    connect(
        &service_link_, &ServiceLink::disconnected, this,
        [this](const QString &reason) {
            if (mode_ != 2) {
                return;
            }
            fail_service_connection(
                reason.isEmpty() || reason == "service disconnected"
                    ? tr("Serviço desconectado. Estado remoto desconhecido.")
                : reason == "no reply from the service"
                    ? tr("Tempo limite de resposta do serviço. Estado remoto desconhecido.")
                    : reason);
        });
    service_link_.on_status = [this](const RemoteStatus& status) { apply_remote_status(status); };
    wire_replay();
    wire_automotive();
    // canExportReplay follows the replay position.
    connect(&replay_, &ReplaySession::positionChanged, this, &OscilloscopeController::replayPositionChanged);
    generator_.set_service({&service_link_, [this] { return mode_ == 2; },
                            [this](const RemoteStatus& status) { apply_remote_status(status); },
                            [this](const QString& error) { service_failed(error); }});
    connect(&generator_, &GeneratorOutput::stateChanged, this, &OscilloscopeController::generatorStateChanged);
    connect(&generator_, &GeneratorOutput::patternChanged, this, &OscilloscopeController::generatorPatternChanged);
    service_link_.on_frame = [this](std::optional<RemoteFrame> frame) {
        if (mode_ != 2 || service_gap_pending_) {
            return;
        }
        if (!frame) {
            return fail_service_connection(tr("Resposta inválida do serviço"));
        }
        apply_remote_frame(std::move(*frame));
    };
}

// Applies a command's outcome: the confirmed status or the refusal.
ServiceLink::Done OscilloscopeController::service_outcome(bool history) {
    return [this, history](ServiceLink::Outcome outcome) {
        if (!outcome) {
            return service_failed(outcome.error(), history);
        }
        apply_remote_status(*outcome);
        if (history) {
            emit historyTelemetryChanged();
        }
    };
}

// Preview frames are pushed by the service; the shape follows FFT and Roll needs.
void OscilloscopeController::update_service_subscription(bool force) {
    if (mode_ != 2 || !service_link_.ready()) {
        return;
    }
    const bool roll = service_mode() == "roll";
    const int points = roll && spectrum_.enabled() && spectrum_.size() > 4096 ? spectrum_.size() : 0;
    service_link_.subscribe_preview(roll, points, service_outcome(), force);
}

void OscilloscopeController::set_last_recording(const QString& path) {
    if (last_recording_ == path) {
        return;
    }
    last_recording_ = path;
    emit lastRecordingChanged();
}

void OscilloscopeController::startLocalService() {
#ifdef Q_OS_LINUX
    if (mode_ != 2 || service_starting_ || service_link_.ready()) return;
    service_starting_ = true;
    service_error_.clear();
    service_status_ = tr("Iniciando serviço local");
    emit serviceChanged();
    auto* startup = new QProcess(this);
    startup->setProgram(QStringLiteral("/usr/bin/systemctl"));
    const auto unit = qEnvironmentVariable("LIBRESCOPE_SYSTEMD_UNIT", "librescope-serve.service");
    startup->setArguments({QStringLiteral("--user"), QStringLiteral("start"), QStringLiteral("--"), unit});
    connect(startup, &QProcess::errorOccurred, this, [this, startup](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        service_starting_ = false;
        if (mode_ == 2) service_failed(tr("Não foi possível iniciar o serviço local: %1").arg(startup->errorString()));
        startup->deleteLater();
    });
    connect(startup, &QProcess::finished, this, [this, startup](int code, QProcess::ExitStatus status) {
        const auto details = QString::fromLocal8Bit(startup->readAllStandardError()).trimmed();
        startup->deleteLater();
        if (mode_ != 2 || status != QProcess::NormalExit || code != 0) {
            service_starting_ = false;
            if (mode_ == 2) service_failed(tr("Não foi possível iniciar o serviço local: %1").arg(details));
            else emit serviceChanged();
            return;
        }
        // Type=exec acknowledges launch before the daemon has opened its socket.
        const auto endpoint = service::socket_name(service_endpoint_);
        auto* poll = new QTimer(this);
        QElapsedTimer elapsed;
        elapsed.start();
        connect(poll, &QTimer::timeout, this, [this, poll, elapsed, endpoint] {
            const bool socket_exists = !endpoint.isEmpty() && QFileInfo::exists(endpoint);
            if (mode_ == 2 && !socket_exists && elapsed.elapsed() < 5000) return;
            poll->stop();
            poll->deleteLater();
            service_starting_ = false;
            if (mode_ == 2 && socket_exists) attach_service();
            else if (mode_ == 2) service_failed(tr("O serviço iniciou, mas não abriu a conexão local."));
            emit serviceChanged();
        });
        poll->start(100);
    });
    startup->start();
#endif
}

void OscilloscopeController::attach_service() {
    if (service_link_.ready()) {
        return;
    }
    if (service_link_.connecting()) {
        return;
    }
    service_error_.clear();
    service_status_ = tr("Conectando ao serviço");
    emit serviceChanged();
    const auto endpoint = service::socket_name(service_endpoint_);
    if (endpoint.isEmpty()) {
        service_failed(tr("A pasta privada do serviço ou o nome da conexão está indisponível."));
        return;
    }
#ifndef Q_OS_WIN
    if (!QFileInfo::exists(endpoint)) {
        service_failed(tr("Serviço local indisponível. Inicie o serviço ou tente conectar novamente."));
        return;
    }
#endif
    service_link_.open(endpoint);
}

void OscilloscopeController::fail_service_connection(const QString& reason) {
    detach_service();
    service_status_ = service_error_ = reason;
    service_config_ = {};
    service_gap_pending_ = false;
    clear_service_samples();
    generator_.mark_unknown();
    emit serviceChanged();
}

void OscilloscopeController::clear_service_samples() {
    display_sample_rate_hz_ = 0.0;
    {
        std::scoped_lock lock(data_mutex_);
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
    generator_.connection_lost();
    emit runningChanged(false);
}

void OscilloscopeController::service_failed(const QString& error, bool history) {
    service_error_ = error;
    if (service_error_.isEmpty()) {
        service_error_ = tr("Resposta inválida do serviço");
    }
    service_status_ = service_error_;
    if (history) {
        emit historyTelemetryChanged();
    }
    emit serviceChanged();
}

void OscilloscopeController::setUsbCalibrationProfile(const QString& path) {
    if (!service_link_.ready()) {
        return;
    }
    service_link_.client().call<api::SetUsbCalibration>(path.toStdString(), [this, path](auto result) {
        if (!result) {
            return service_failed(QString::fromStdString(result.error().message));
        }
        apply_remote_status(describe_status(*result));
        service_status_ = path.isEmpty() ? tr("Perfil de calibração removido")
                                         : tr("Perfil selecionado para a próxima aquisição USB");
        emit serviceChanged();
    });
}

void OscilloscopeController::measure_usb_calibration(const QString& input, const QString& output,
        int channel, int range, double volts, UsbCalibrationReply done, bool check_temperature) {
    if (!service_link_.ready()) {
        done(false, false, tr("Conecte-se ao serviço de aquisição."));
        return;
    }
    api::UsbCalibrationRequest request{input.toStdString(), output.toStdString(),
        static_cast<uint8_t>(channel), static_cast<uint8_t>(range), volts, check_temperature};
    service_link_.client().call<api::MeasureUsbCalibration>(request, [done = std::move(done)](auto result) {
        if (result) {
            done(result->busy, result->saved, QString::fromStdString(result->error));
        } else {
            done(false, false, QString::fromStdString(result.error().message));
        }
    });
}

void OscilloscopeController::get_usb_calibration(const QString& output, bool cancel, UsbCalibrationReply done) {
    if (!service_link_.ready()) {
        done(false, false, tr("Conexão com o serviço perdida."));
        return;
    }
    auto reply = [output, done = std::move(done)](auto result) {
        if (result && QString::fromStdString(result->output) != output) {
            done(false, false, tr("A medição já foi encerrada pelo serviço."));
        } else if (result) {
            done(result->busy, result->saved, QString::fromStdString(result->error));
        } else {
            done(false, false, QString::fromStdString(result.error().message));
        }
    };
    if (cancel) {
        service_link_.client().call<api::CancelUsbCalibration>(output.toStdString(), std::move(reply));
    } else {
        service_link_.client().call<api::GetUsbCalibration>({}, std::move(reply));
    }
}

void OscilloscopeController::configureService(const QString& device, int channels, int rate) {
    if (channels < 1 || channels > api::ANALOG_CHANNEL_SLOTS) {
        return;
    }
    request_service_configuration(device, QJsonObject{{"mode", "triggered"}, {"storage", "volts"}, {"rate", rate},
                                                      {"channel_mask", (1 << channels) - 1}});
}

void OscilloscopeController::configureServiceMask(const QString& device, int mask, int rate, const QString& mode,
                                                 const QJsonObject& settings) {
    if (mask < 1 || !std::in_range<decltype(api::AcquisitionConfig::channel_mask)>(mask) ||
        service_config_.isEmpty()) {
        return;
    }
    const auto selected_mode = mode.isEmpty() ? (device == service_device_ ? service_mode() : QString("triggered")) : mode;
    QJsonObject config = device == service_device_ ? service_config_ :
        QJsonObject{{"mode", "triggered"}, {"storage", "volts"}};
    config["mode"] = selected_mode;
    if (device == "usb" && (config.contains("channel_ranges") || settings.contains("channel_ranges"))) {
        auto ranges = settings.value("channel_ranges").toObject(config.value("channel_ranges").toObject());
        for (int ch = 1; ch <= api::ANALOG_CHANNEL_SLOTS; ++ch) {
            const auto key = QString::number(ch);
            if (!(mask & (1 << (ch - 1))) || ranges.value(key) == "20V") {
                ranges.remove(key);
            }
        }
        config["channel_ranges"] = ranges;
    }
    if (device != "usb") {
        config.remove("channel_ranges");
    }
    if (device == "usb" && settings.contains("storage")) {
        config["storage"] = settings.value("storage");
    }
    if (device == "usb" && selected_mode == "triggered") {
        for (const auto field :
             {"trigger", "trigger_edge", "trigger_channel",
              "trigger_level_volts", "pre_trigger_percent"}) {
            if (settings.contains(field)) {
                config[field] = settings.value(field);
            }
        }
    }
    const int source = config.value("trigger_channel").toInt();
    if (selected_mode != "triggered" || source < 1 || source > api::ANALOG_CHANNEL_SLOTS ||
        !(mask & (1 << (source - 1)))) {
        config.remove("trigger_channel");
    }
    if (selected_mode != "triggered") {
        for (const auto field :
             {"trigger", "trigger_edge", "trigger_level_volts",
              "pre_trigger_percent"}) {
            config.remove(field);
        }
    }
    // Probes and inverts of channels leaving the selection are dropped.
    for (const auto field : {"channel_probes", "channel_inverts"}) {
        auto map = config.value(field).toObject();
        for (int ch = 1; ch <= api::ANALOG_CHANNEL_SLOTS; ++ch) {
            if (!(mask & (1 << (ch - 1)))) {
                map.remove(QString::number(ch));
            }
        }
        if (map.isEmpty()) {
            config.remove(field);
        } else {
            config[field] = map;
        }
    }
    config["channel_mask"] = mask;
    config["rate"] = rate;
    request_service_configuration(device, config);
}

void OscilloscopeController::request_service_configuration(const QString& device, const QJsonObject& settings,
                                                           const QString& preset, const QString& procedure) {
    if (!service_link_.ready()) {
        return;
    }
    const bool exact = !preset.isEmpty();
    const auto sent = service_link_.configure(
        device, settings, exact,
        [this, preset, procedure](ServiceLink::Outcome outcome,
                                  bool confirmed) {
            if (!outcome) {
                return service_failed(outcome.error());
            }
            apply_remote_status(*outcome);
            if (preset.isEmpty()) {
                return;
            }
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

void OscilloscopeController::request_service_acquisition(bool single, bool record) {
    if (!service_link_.ready()) {
        return;
    }
    service_error_.clear();
    service_link_.start(recording_.options(), single, record, service_outcome());
}

void OscilloscopeController::request_service_stop(bool cancel) {
    if (service_link_.ready()) {
        service_link_.stop(cancel, service_outcome());
    }
}

void OscilloscopeController::request_service_history(std::uint64_t bytes) {
    if (service_link_.ready()) {
        service_link_.set_history_budget(bytes, service_outcome(true));
    }
}



void OscilloscopeController::apply_remote_status(const RemoteStatus& status) {
    // A reply or event that arrives after leaving the service mode is stale.
    if (mode_ != 2) {
        return;
    }
    if (service_capture_generation_ != status.capture_generation) {
        if (service_capture_generation_) {
            clear_service_samples();
        }
        service_capture_generation_ = status.capture_generation;
    }
    if (!status.error.isEmpty()) {
        service_error_ = status.error;
        if (status.error.contains("Access denied", Qt::CaseInsensitive)) {
            service_error_ = tr("Acesso USB negado. Confira a instalação da regra USB do LibreScope.");
        } else if (status.error.contains("Device not found",
                                         Qt::CaseInsensitive)) {
            service_error_ = tr(
                "Hantek não encontrado. Conecte o cabo USB e tente novamente.");
        }
    }
    service_status_ = service_error_.isEmpty() ? status.state : service_error_;
    service_gap_pending_ = status.gap_pending;
    if (status.gap_text != replay_.position) {
        if (status.gap_pending) {
            clear_service_samples();
        }
        replay_.position = status.gap_text;
        emit replay_.positionChanged();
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
    if (!status.active && !status.file.isEmpty()) {
        QFileInfo completed(status.manifest);
        if (!completed.isFile()) {
            completed.setFile(status.file);
        }
        if (completed.isFile()) {
            set_last_recording(
                QUrl::fromLocalFile(completed.absoluteFilePath()).toString());
        }
    }
    const int old_mask = service_channel_mask();
    const auto old_trigger = std::tuple{trigger_channel(), trigger_level(), trigger_slope()};
    service_config_ = status.settings;
    const int mask = status.channel_mask;
    if (old_trigger !=
        std::tuple{trigger_channel(), trigger_level(), trigger_slope()}) {
        emit triggerConfigChanged();
    }
    service_hidden_mask_ &= mask;
    for (int ch = 0; ch < api::ANALOG_CHANNEL_SLOTS; ++ch) {
        if ((old_mask ^ mask) & (1 << ch)) {
            emit channelConfigChanged(ch);
        }
    }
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
    generator_.apply_remote(status.generator);
    update_service_subscription();
    emit serviceChanged();
}

void OscilloscopeController::apply_remote_frame(RemoteFrame&& frame) {
    display_sample_rate_hz_ = frame.display_sample_rate_hz;
    {
        std::scoped_lock lock(data_mutex_);
        service_display_ = std::move(frame.display);
        service_analysis_has_transforms_ = frame.has_analysis;
        service_display_positions_ = std::move(frame.positions);
        service_source_span_ = frame.source_spans;
    }
    if (frame.has_analysis) {
        update_channel_measurements(frame.batch);
        refresh_automotive_analysis(frame.batch);
    } else {
        if (frame.measurements) {
            stats_ = *frame.measurements;
        } else {
            stats_ = {};
        }
        {
            std::scoped_lock lock(data_mutex_);
            latest_batch_ = std::move(frame.batch);
        }
        refresh_replay_analysis();
    }
    emit dataUpdated();
    emit measurementsUpdated();
}

bool OscilloscopeController::request_service_preset(const QString& presetId, const QString& procedureId) {
    const auto preset = automotive::PresetDatabase::find_by_id(presetId.toStdString());
    if (!preset || !service_ready() || service_config_.isEmpty()) {
        return false;
    }

    const auto rate = std::ranges::find(core::selectable_sample_rates, preset->sample_rate);
    if (rate == core::selectable_sample_rates.end()) {
        return false;
    }
    const auto mode = preset->acquisition_mode == core::AcquisitionMode::Roll ? "roll" :
                      preset->acquisition_mode == core::AcquisitionMode::Scan ? "scan" : "triggered";
    int mask = 0;
    QJsonObject ranges, probes, inverts;
    for (size_t ch = 0; ch < preset->channel_configs.size() && ch < api::ANALOG_CHANNEL_SLOTS; ++ch) {
        const auto& cfg = preset->channel_configs[ch];
        if (!cfg.enabled) {
            continue;
        }
        mask |= 1 << ch;
        const auto key = QString::number(ch + 1);
        if (cfg.range == core::VoltageRange::Range_400mV) {
            ranges[key] = "400mV";
        }
        if (cfg.range == core::VoltageRange::Range_2V5) {
            ranges[key] = "2.5V";
        }
        if (cfg.probe_type != calibration::ProbeType::Voltage1X) {
            probes[key] = QString::fromLatin1(
                calibration::to_string(cfg.probe_type).data());
        }
        if (cfg.inverted) {
            inverts[key] = true;
        }
    }
    if (!mask) {
        return false;
    }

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

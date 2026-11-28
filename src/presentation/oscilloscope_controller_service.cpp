// OscilloscopeController: attachment to the acquisition service.
//
// The service is reached through ServiceLink (typed binary RPC). Its confirmed
// status is applied to the presentation state here; QML keeps reading the
// confirmed settings as a JSON-like object (service_settings()), which is
// derived from the typed status and converted back to a typed configuration
// when QML edits it. No JSON crosses the process boundary.
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/service/ipc_limits.hpp"
#include "hantek/service/socket_name.hpp"

#include <QJsonArray>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace hantek::presentation {

namespace api = service::api;

namespace {

QString range_key(core::VoltageRange range) {
    return range == core::VoltageRange::Range_400mV ? "400mV" : range == core::VoltageRange::Range_2V5 ? "2.5V" : "20V";
}

std::optional<core::VoltageRange> range_from(const QString& text) {
    if (text == "400mV") return core::VoltageRange::Range_400mV;
    if (text == "2.5V") return core::VoltageRange::Range_2V5;
    if (text == "20V") return core::VoltageRange::Range_20V;
    return std::nullopt;
}

std::optional<core::AcquisitionMode> mode_from(const QString& text) {
    if (text == "triggered") return core::AcquisitionMode::Triggered;
    if (text == "roll") return core::AcquisitionMode::Roll;
    if (text == "scan") return core::AcquisitionMode::Scan;
    return std::nullopt;
}

QString to_qstring(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }

} // namespace

// The QML view of a confirmed configuration. Keys follow the settings that
// configureServiceMask() accepts.
QJsonObject OscilloscopeController::settings_from(const api::AcquisitionConfig& c) {
    QJsonObject settings{{"channel_mask", c.channel_mask}, {"rate", c.rate},
                         {"mode", to_qstring(api::mode_name(c.mode))}, {"storage", to_qstring(api::to_string(c.storage))}};
    QJsonObject ranges, probes, inverts;
    for (int ch = 0; ch < 8; ++ch) {
        const auto key = QString::number(ch + 1);
        if (c.ranges[ch] != core::VoltageRange::Range_20V) ranges[key] = range_key(c.ranges[ch]);
        if (c.probes[ch] != calibration::ProbeType::Voltage1X) probes[key] = to_qstring(calibration::to_string(c.probes[ch]));
        if ((c.invert_mask >> ch) & 1) inverts[key] = true;
    }
    if (c.device == api::Device::Usb) settings["channel_ranges"] = ranges;
    if (!probes.isEmpty()) settings["channel_probes"] = probes;
    if (!inverts.isEmpty()) settings["channel_inverts"] = inverts;
    if (const auto& t = c.trigger) {
        settings["trigger"] = t->mode == api::TriggerMode::Normal ? "normal" : t->mode == api::TriggerMode::Single ? "single" : "auto";
        settings["trigger_edge"] = t->edge == api::TriggerEdge::Falling ? "falling" : "rising";
        settings["trigger_level_volts"] = t->level_volts;
        settings["pre_trigger_percent"] = t->pre_trigger_percent;
        if (t->channel) settings["trigger_channel"] = t->channel;
    }
    return settings;
}

// Converts a QML settings object into a typed request. Returns nullopt for
// values QML cannot express on the wire (unknown names, out of range).
std::optional<api::AcquisitionConfig> OscilloscopeController::config_from(const QString& device,
                                                                          const QJsonObject& s) {
    api::AcquisitionConfig c;
    if (device != "sim" && device != "usb") return std::nullopt;
    c.device = device == "usb" ? api::Device::Usb : api::Device::Sim;
    const auto storage = s.value("storage").toString("volts");
    if (storage != "volts" && storage != "raw") return std::nullopt;
    c.storage = storage == "raw" ? api::Storage::Raw : api::Storage::Volts;
    const auto mode = mode_from(s.value("mode").toString("triggered"));
    const int rate = s.value("rate").toInt(-1);
    const int mask = s.value("channel_mask").toInt(0);
    if (!mode || rate < 0 || rate > 255 || mask < 1 || mask > 255) return std::nullopt;
    c.mode = *mode;
    c.rate = static_cast<std::uint8_t>(rate);
    c.channel_mask = static_cast<std::uint8_t>(mask);
    const auto ranges = s.value("channel_ranges").toObject();
    for (auto it = ranges.begin(); it != ranges.end(); ++it) {
        const int ch = it.key().toInt();
        const auto range = range_from(it.value().toString());
        if (ch < 1 || ch > 8 || !range) return std::nullopt;
        c.ranges[ch - 1] = *range;
    }
    const auto probes = s.value("channel_probes").toObject();
    for (auto it = probes.begin(); it != probes.end(); ++it) {
        const int ch = it.key().toInt();
        const auto type = calibration::probe_type_from_string(it.value().toString().toStdString());
        if (ch < 1 || ch > 8 || !type) return std::nullopt;
        c.probes[ch - 1] = *type;
    }
    const auto inverts = s.value("channel_inverts").toObject();
    for (auto it = inverts.begin(); it != inverts.end(); ++it) {
        const int ch = it.key().toInt();
        if (ch < 1 || ch > 8) return std::nullopt;
        if (it.value().toBool()) c.invert_mask |= static_cast<std::uint8_t>(1u << (ch - 1));
    }
    if (c.device == api::Device::Usb && c.mode == core::AcquisitionMode::Triggered &&
        (s.contains("trigger") || s.contains("trigger_edge") || s.contains("trigger_channel") ||
         s.contains("trigger_level_volts") || s.contains("pre_trigger_percent"))) {
        api::TriggerSettings t;
        const auto trigger = s.value("trigger").toString("auto");
        if (trigger != "auto" && trigger != "normal" && trigger != "single") return std::nullopt;
        t.mode = trigger == "normal" ? api::TriggerMode::Normal : trigger == "single" ? api::TriggerMode::Single
                                                                                     : api::TriggerMode::Auto;
        const auto edge = s.value("trigger_edge").toString("rising");
        if (edge != "rising" && edge != "falling") return std::nullopt;
        t.edge = edge == "falling" ? api::TriggerEdge::Falling : api::TriggerEdge::Rising;
        const int channel = s.value("trigger_channel").toInt(0);
        const int percent = s.value("pre_trigger_percent").toInt(50);
        if (channel < 0 || channel > 8 || percent < 0 || percent > 100) return std::nullopt;
        t.channel = static_cast<std::uint8_t>(channel);
        t.pre_trigger_percent = static_cast<std::uint8_t>(percent);
        t.level_volts = s.value("trigger_level_volts").toDouble(0.0);
        c.trigger = t;
    }
    return c;
}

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
    auto& client = service_link_.client();
    client.on_status = [this](const api::ServiceStatus& status) { apply_service_status(status); };
    client.on_preview = [this](api::PreviewFrame&& frame) { apply_service_preview(std::move(frame)); };
}

// Preview frames are pushed by the service; the shape follows FFT and Roll needs.
void OscilloscopeController::update_service_subscription(bool force) {
    if (mode_ != 2 || !service_link_.ready()) return;
    api::PreviewRequest shape;
    shape.positions = true;
    shape.analysis = true;
    const bool roll = service_mode() == "roll";
    const int points = roll && fft_enabled_ && fft_size_ > 4096 ? fft_size_ : 0;
    if (roll) shape.analysis_blocks = points ? service::max_analysis_blocks : 4;
    shape.analysis_points = static_cast<std::uint32_t>(points);
    if (force) service_link_.reset_subscription();
    service_link_.subscribe(shape, 20, [this](auto reply) {
        if (reply) apply_service_status(*reply);
        else service_failed(reply.error());
    });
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
    service_confirmed_.reset();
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

void OscilloscopeController::service_failed(const rpc::RpcError& error, bool generator, bool history) {
    service_error_ = QString::fromStdString(error.message);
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
    const auto config = config_from(device, settings);
    if (!config) {
        service_status_ = service_error_ = tr("Configuração inválida");
        emit serviceChanged();
        return;
    }
    // An unchanged configuration is not resent (the service would only echo it).
    if (preset.isEmpty() && service_confirmed_ && service_link_.client().pending() == 0 &&
        service_confirmed_->config.device == config->device) {
        auto confirmed = service_confirmed_->config;
        confirmed.record.reset();
        confirmed.single.reset();
        if (confirmed == *config) return;
    }
    service_error_.clear();
    service_link_.configure(*config, [this, requested = *config, preset, procedure](auto reply) {
        if (!reply) {
            service_failed(reply.error());
            return;
        }
        apply_service_status(*reply);
        if (preset.isEmpty()) return;
        auto confirmed = reply->config;
        confirmed.record.reset();
        confirmed.single.reset();
        auto expected = requested;
        // The service fills in trigger defaults; compare what the preset asked for.
        if (!expected.trigger) confirmed.trigger.reset();
        if (confirmed == expected && apply_confirmed_preset(preset)) {
            active_procedure_id_ = procedure;
        } else {
            // Starts requested behind an unconfirmed preset are not sent.
            service_link_.drop_deferred_starts();
            service_status_ = service_error_ = tr("O serviço não confirmou a configuração do preset");
            emit serviceChanged();
        }
    });
}

void OscilloscopeController::request_service_acquisition(bool single) {
    if (!service_link_.ready()) return;
    api::StartRequest request;
    if (single) request.single = true;
    if (recording_segment_mib_ > 0) request.recording.rotate_bytes = std::uint64_t(recording_segment_mib_) * 1024 * 1024;
    if (recording_segment_seconds_ > 0) request.recording.rotate_seconds = std::uint64_t(recording_segment_seconds_);
    if (recording_disk_reserve_mib_ >= 0)
        request.recording.disk_reserve_bytes = std::uint64_t(recording_disk_reserve_mib_) * 1024 * 1024;
    request.recording.sync_on_close = recording_sync_on_close_;
    if (recording_flush_ms_ > 0) request.recording.flush_ms = static_cast<std::uint32_t>(recording_flush_ms_);
    service_error_.clear();
    service_link_.start(request, [this](auto reply) {
        if (reply) apply_service_status(*reply);
        else service_failed(reply.error());
    });
}

void OscilloscopeController::request_service_stop(bool cancel) {
    if (!service_link_.ready()) return;
    const auto done = [this](rpc::Result<api::ServiceStatus> reply) {
        if (reply) apply_service_status(*reply);
        else service_failed(reply.error());
    };
    if (cancel) service_link_.call<api::Cancel>({}, done);
    else service_link_.call<api::Stop>({}, done);
}

void OscilloscopeController::request_service_history(std::uint64_t bytes) {
    if (!service_link_.ready()) return;
    service_link_.call<api::ConfigureHistory>(api::HistoryBudget{bytes}, [this](auto reply) {
        if (!reply) return service_failed(reply.error(), false, true);
        apply_service_status(*reply);
        emit historyTelemetryChanged();
    });
}

template <class M>
bool OscilloscopeController::request_service_generator(const typename M::request_type& request) {
    if (generator_request_pending_) return false;
    if (!service_link_.ready()) {
        generator_last_error_ = tr("Serviço desconectado");
        emit generatorStateChanged();
        return false;
    }
    generator_request_pending_ = true;
    generator_last_error_.clear();
    service_link_.call<M>(request, [this](auto reply) {
        if (!reply) return service_failed(reply.error(), true);
        if constexpr (std::is_same_v<typename M::response_type, api::GeneratorReadback>) {
            apply_service_status(reply->status);
            apply_generator_readback(*reply);
        } else {
            apply_service_status(*reply);
        }
        generator_request_pending_ = false;
        emit generatorStateChanged();
    });
    emit generatorStateChanged();
    return true;
}

template bool OscilloscopeController::request_service_generator<api::StartGenerator>(const rpc::Empty&);
template bool OscilloscopeController::request_service_generator<api::StopGenerator>(const rpc::Empty&);
template bool OscilloscopeController::request_service_generator<api::ReadGenerator>(const rpc::Empty&);
template bool OscilloscopeController::request_service_generator<api::ConfigureGenerator>(const api::GeneratorConfig&);

void OscilloscopeController::apply_generator_readback(const api::GeneratorReadback& readback) {
    generator_readback_supported_ = readback.supported;
    if (!readback.supported) return;
    const auto& points = readback.pattern;
    if (points.empty() || points.size() > generator::DigitalPatternModel::kMaxPoints) {
        generator_state_origin_ = "unknown";
        generator_last_error_ = tr("Tabela de retorno do gerador inválida");
        return;
    }
    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_.set_point_count(points.size());
        for (std::size_t i = 0; i < points.size(); ++i) generator_pattern_.set_point_mask(i, points[i]);
    }
    emit generatorPatternChanged();
}

void OscilloscopeController::apply_service_status(const api::ServiceStatus& status) {
    if (mode_ != 2) return;
    if (service_capture_generation_ != status.history.generation) {
        if (service_capture_generation_) clear_service_samples();
        service_capture_generation_ = status.history.generation;
    }
    const auto state = to_qstring(api::to_string(status.state));
    service_status_ = !status.error.empty() ? QString::fromStdString(status.error)
                                           : (service_error_.isEmpty() ? state : service_error_);
    const auto& gaps = status.gaps;
    QString gap;
    if (gaps.recovering_usb) gap = tr("Leitura interrompida. Aguardando dados do USB…");
    else if (gaps.pending_sequence)
        gap = tr("Leitura interrompida na sequência %1, sem retomada.").arg(*gaps.pending_sequence);
    else if (gaps.expected_sequence)
        gap = tr("Lacuna: esperada sequência %1, retomada em %2").arg(*gaps.expected_sequence).arg(*gaps.resumed_sequence);
    if (!gap.isEmpty() && gaps.usb_cause && gaps.usb_cause->opcode)
        gap += tr(" · USB 0x%1 %2").arg(QString::number(*gaps.usb_cause->opcode, 16).toUpper(),
                                        gaps.usb_cause->inbound ? "IN" : "OUT");
    if (!gap.isEmpty() && !gaps.pending_sequence && gaps.host_recovery_ns)
        gap += tr(" · retomada USB em %L1 ms (host)").arg(*gaps.host_recovery_ns / 1'000'000.0, 0, 'f', 1);
    if (gap != replay_position_) {
        if (gaps.pending_sequence) clear_service_samples();
        replay_position_ = gap;
        emit replayPositionChanged();
    }
    const auto reported = std::tuple{static_cast<qint64>(status.history.retained_bytes),
                                     static_cast<qint64>(status.history.configured_budget_bytes),
                                     static_cast<int>(status.history.blocks), status.history.duration_sec};
    auto current = std::tie(history_used_bytes_, history_budget_bytes_, history_blocks_count_, history_duration_sec_);
    if (current != reported) {
        current = reported;
        emit historyTelemetryChanged();
    }
    service_device_ = to_qstring(api::to_string(status.config.device));
    recording_manifest_ = QString::fromStdString(status.manifest);
    const int old_mask = service_channel_mask();
    const auto old_trigger = std::tuple{trigger_channel(), trigger_level(), trigger_slope()};
    service_confirmed_ = status;
    service_config_ = settings_from(status.config);
    const int mask = status.config.channel_mask;
    if (old_trigger != std::tuple{trigger_channel(), trigger_level(), trigger_slope()}) emit triggerConfigChanged();
    service_hidden_mask_ &= mask;
    for (int ch = 0; ch < 8; ++ch)
        if ((old_mask ^ mask) & (1 << ch)) emit channelConfigChanged(ch);
    const bool active = api::active(status.state);
    if (active != is_running_) {
        is_running_ = active;
        emit runningChanged(active);
    }
    const auto acq = to_qstring(api::acquisition_state(status.state));
    if (acq != acquisition_state_) {
        acquisition_state_ = acq;
        emit acquisitionStateChanged(acquisition_state_);
    }
    if (status.recording != is_recording_) {
        is_recording_ = status.recording;
        emit recordingChanged(is_recording_);
    }
    const auto& g = status.generator;
    const auto origin = g.origin == api::GeneratorOrigin::DeviceReported ? QStringLiteral("device_reported")
                        : g.origin == api::GeneratorOrigin::InferredConfirmed ? QStringLiteral("inferred_confirmed")
                                                                              : QStringLiteral("unknown");
    const auto error = QString::fromStdString(g.error);
    const int points = static_cast<int>(g.points);
    const double step = g.configured ? static_cast<double>(g.period_us) : 0.0;
    if (generator_running_ != g.running || generator_configured_ != g.configured || generator_state_origin_ != origin ||
        generator_last_error_ != error || generator_output_uncertain_ != g.output_uncertain ||
        generator_backend_points_ != points || generator_backend_step_us_ != step) {
        generator_running_ = g.running;
        generator_configured_ = g.configured;
        generator_state_origin_ = origin;
        generator_last_error_ = error;
        generator_output_uncertain_ = g.output_uncertain;
        generator_backend_points_ = points;
        generator_backend_step_us_ = step;
        emit generatorStateChanged();
    }
    update_service_subscription();
    emit serviceChanged();
}

void OscilloscopeController::apply_service_preview(api::PreviewFrame&& frame) {
    if (mode_ != 2 || !frame.has_data || (service_confirmed_ && service_confirmed_->gaps.pending_sequence)) return;
    core::SampleBatch batch;
    std::array<std::vector<float>, 8> display;
    std::array<std::vector<double>, 8> positions;
    std::array<double, 8> source_spans{};
    batch.sequence_id = frame.sequence;
    batch.timestamp_seconds = frame.time;
    batch.sample_rate_hz = frame.sample_rate_hz;
    batch.source = frame.source;
    display_sample_rate_hz_ = frame.display_sample_rate_hz.value_or(0.0);
    for (int ch = 0; ch < 8; ++ch) {
        auto& channel = frame.channels[ch];
        if (channel.display.size() > service::Preview::display_points ||
            channel.source_points > service::Preview::measurement_points ||
            (!channel.positions.empty() && channel.positions.size() != channel.display.size()))
            return fail_service_connection(tr("Resposta inválida do serviço"));
        const auto points = channel.source_points;
        if (points > 0 && batch.sample_rate_hz > 0.0)
            source_spans[ch] = double(std::max<std::uint32_t>(1, points - 1)) / batch.sample_rate_hz;
        positions[ch].reserve(channel.positions.size());
        std::uint32_t previous = 0;
        for (const auto sample : channel.positions) {
            if (sample < previous || sample >= points) return fail_service_connection(tr("Resposta inválida do serviço"));
            positions[ch].push_back(points > 1 ? double(sample) / (points - 1) : 0.0);
            previous = sample;
        }
        display[ch] = std::move(channel.display);
    }
    const bool has_analysis = frame.analysis.has_value();
    if (has_analysis) {
        const auto& window = *frame.analysis;
        batch.time_quality = window.time_quality;
        batch.host_timestamp_ns = window.host_time_ns;
        batch.timestamp_seconds = window.time;
        if (window.first_sequence <= batch.sequence_id) batch.sequence_id = window.first_sequence;
        batch.session_id = window.session_id;
        batch.configuration_segment_id = static_cast<std::uint32_t>(window.configuration_segment);
        batch.has_discontinuity = window.gap_before;
        if (window.gap_before) batch.gap_duration_ns = window.gap_duration_ns;
        for (int ch = 0; ch < 8; ++ch) {
            auto& channel = frame.channels[ch];
            if (channel.analysis.size() > service::Preview::measurement_points)
                return fail_service_connection(tr("Resposta inválida do serviço"));
            batch.channels[ch] = std::move(channel.analysis);
            auto& transform = batch.transforms[ch];
            const auto& t = channel.transform;
            transform.unit = t.unit;
            transform.probe_attenuation = t.probe_attenuation;
            transform.cal_gain = t.cal_gain;
            transform.cal_zero = t.cal_zero;
            transform.v_per_lsb = t.v_per_lsb;
            transform.cal_offset = t.cal_offset;
            transform.inverted = t.inverted;
            batch.channel_skew_ns[ch] = t.channel_skew_ns;
        }
    }
    {
        std::lock_guard lock(data_mutex_);
        service_display_ = std::move(display);
        service_analysis_has_transforms_ = has_analysis;
        service_display_positions_ = std::move(positions);
        service_source_span_ = source_spans;
    }
    if (has_analysis) {
        update_channel_measurements(batch);
        refresh_automotive_analysis(batch);
    } else {
        bool measured = false;
        for (int ch = 0; ch < 8; ++ch) {
            const auto unavailable = std::numeric_limits<float>::quiet_NaN();
            core::ChannelStatistics s{};
            s.vamp_volts = s.top_volts = s.base_volts = s.mid_volts = unavailable;
            if (const auto& m = frame.channels[ch].measurement) {
                measured = true;
                batch.transforms[ch].unit = m->unit;
                s.min_volts = static_cast<float>(m->min);
                s.max_volts = static_cast<float>(m->max);
                s.vpp_volts = m->vpp;
                s.mean_volts = static_cast<float>(m->mean);
                s.rms_volts = static_cast<float>(m->rms);
                s.estimated_freq_hz = static_cast<float>(m->frequency);
                s.valid = true;
                s.freq_valid = std::isfinite(s.estimated_freq_hz) && s.estimated_freq_hz > 0.0f;
            } else {
                s.min_volts = s.max_volts = s.mean_volts = s.rms_volts = s.estimated_freq_hz = unavailable;
                s.vpp_volts = unavailable;
            }
            stats_[ch] = s;
        }
        if (!measured) stats_ = {};
        { std::lock_guard lock(data_mutex_); latest_batch_ = std::move(batch); }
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

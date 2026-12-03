#include "hantek/presentation/remote_view.hpp"

#include "hantek/service/acquisition.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace hantek::presentation {

namespace api = service::api;

namespace {

QString range_key(core::VoltageRange range) {
    return range == core::VoltageRange::Range_400mV ? "400mV" : range == core::VoltageRange::Range_2V5 ? "2.5V" : "20V";
}

std::optional<core::VoltageRange> range_from(const QString& text) {
    if (text == "400mV") {
        return core::VoltageRange::Range_400mV;
    }
    if (text == "2.5V") {
        return core::VoltageRange::Range_2V5;
    }
    if (text == "20V") {
        return core::VoltageRange::Range_20V;
    }
    return std::nullopt;
}

std::optional<core::AcquisitionMode> mode_from(const QString& text) {
    if (text == "triggered") {
        return core::AcquisitionMode::Triggered;
    }
    if (text == "roll") {
        return core::AcquisitionMode::Roll;
    }
    if (text == "scan") {
        return core::AcquisitionMode::Scan;
    }
    return std::nullopt;
}

QString to_qstring(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }

} // namespace

namespace {
QString tr(const char* text) {
    return QCoreApplication::translate("hantek::presentation::OscilloscopeController", text);
}
} // namespace

// The QML view of a confirmed configuration. Keys follow the settings that
// configureServiceMask() accepts.
QJsonObject settings_from(const api::AcquisitionConfig& c) {
    QJsonObject settings{{"channel_mask", c.channel_mask}, {"rate", c.rate},
                         {"mode", to_qstring(api::mode_name(c.mode))}, {"storage", to_qstring(api::to_string(c.storage))}};
    QJsonObject ranges, probes, inverts;
    for (int ch = 0; ch < api::ANALOG_CHANNEL_SLOTS; ++ch) {
        const auto key = QString::number(ch + 1);
        if (c.ranges[ch] != core::VoltageRange::Range_20V) {
            ranges[key] = range_key(c.ranges[ch]);
        }
        if (c.probes[ch] != calibration::ProbeType::Voltage1X) {
            probes[key] = to_qstring(calibration::to_string(c.probes[ch]));
        }
        if ((c.invert_mask >> ch) & 1) {
            inverts[key] = true;
        }
    }
    if (c.device == api::Device::Usb) {
        settings["channel_ranges"] = ranges;
    }
    if (!probes.isEmpty()) {
        settings["channel_probes"] = probes;
    }
    if (!inverts.isEmpty()) {
        settings["channel_inverts"] = inverts;
    }
    if (const auto& t = c.trigger) {
        settings["trigger"] = t->mode == api::TriggerMode::Normal ? "normal" : t->mode == api::TriggerMode::Single ? "single" : "auto";
        settings["trigger_edge"] = t->edge == api::TriggerEdge::Falling ? "falling" : "rising";
        settings["trigger_level_volts"] = t->level_volts;
        settings["pre_trigger_percent"] = t->pre_trigger_percent;
        if (t->channel) {
            settings["trigger_channel"] = t->channel;
        }
    }
    return settings;
}

// Converts a QML settings object into a typed request. Returns nullopt for
// values QML cannot express on the wire (unknown names, out of range).
std::optional<api::AcquisitionConfig> config_from(const QString& device, const QJsonObject& s) {
    api::AcquisitionConfig c;
    if (device != "sim" && device != "usb") {
        return std::nullopt;
    }
    c.device = device == "usb" ? api::Device::Usb : api::Device::Sim;
    const auto storage = s.value("storage").toString("volts");
    if (storage != "volts" && storage != "raw") {
        return std::nullopt;
    }
    c.storage = storage == "raw" ? api::Storage::Raw : api::Storage::Volts;
    const auto mode = mode_from(s.value("mode").toString("triggered"));
    const int rate = s.value("rate").toInt(-1);
    const int mask = s.value("channel_mask").toInt(0);
    if (!mode || !std::in_range<decltype(c.rate)>(rate) ||
        mask < 1 || !std::in_range<decltype(c.channel_mask)>(mask)) {
        return std::nullopt;
    }
    c.mode = *mode;
    c.rate = static_cast<std::uint8_t>(rate);
    c.channel_mask = static_cast<std::uint8_t>(mask);
    const auto ranges = s.value("channel_ranges").toObject();
    for (auto it = ranges.begin(); it != ranges.end(); ++it) {
        const int ch = it.key().toInt();
        const auto range = range_from(it.value().toString());
        if (ch < 1 || ch > api::ANALOG_CHANNEL_SLOTS || !range) {
            return std::nullopt;
        }
        c.ranges[ch - 1] = *range;
    }
    const auto probes = s.value("channel_probes").toObject();
    for (auto it = probes.begin(); it != probes.end(); ++it) {
        const int ch = it.key().toInt();
        const auto type = calibration::probe_type_from_string(it.value().toString().toStdString());
        if (ch < 1 || ch > api::ANALOG_CHANNEL_SLOTS || !type) {
            return std::nullopt;
        }
        c.probes[ch - 1] = *type;
    }
    const auto inverts = s.value("channel_inverts").toObject();
    for (auto it = inverts.begin(); it != inverts.end(); ++it) {
        const int ch = it.key().toInt();
        if (ch < 1 || ch > api::ANALOG_CHANNEL_SLOTS) {
            return std::nullopt;
        }
        if (it.value().toBool()) {
            c.invert_mask |= static_cast<std::uint8_t>(1U << (ch - 1));
        }
    }
    if (c.device == api::Device::Usb && c.mode == core::AcquisitionMode::Triggered &&
        (s.contains("trigger") || s.contains("trigger_edge") || s.contains("trigger_channel") ||
         s.contains("trigger_level_volts") || s.contains("pre_trigger_percent"))) {
        api::TriggerSettings t;
        const auto trigger = s.value("trigger").toString("auto");
        if (trigger != "auto" && trigger != "normal" && trigger != "single") {
            return std::nullopt;
        }
        t.mode = trigger == "normal" ? api::TriggerMode::Normal : trigger == "single" ? api::TriggerMode::Single
                                                                                     : api::TriggerMode::Auto;
        const auto edge = s.value("trigger_edge").toString("rising");
        if (edge != "rising" && edge != "falling") {
            return std::nullopt;
        }
        t.edge = edge == "falling" ? api::TriggerEdge::Falling : api::TriggerEdge::Rising;
        const int channel = s.value("trigger_channel").toInt(0);
        const int percent = s.value("pre_trigger_percent").toInt(t.pre_trigger_percent);
        if (channel < 0 || channel > api::ANALOG_CHANNEL_SLOTS ||
            percent < 0 || percent > api::TriggerSettings::MAX_PRE_TRIGGER_PERCENT) {
            return std::nullopt;
        }
        t.channel = static_cast<std::uint8_t>(channel);
        t.pre_trigger_percent = static_cast<std::uint8_t>(percent);
        t.level_volts = s.value("trigger_level_volts").toDouble(0.0);
        c.trigger = t;
    }
    return c;
}

RemoteStatus describe_status(const api::ServiceStatus& status) {
    RemoteStatus view;
    view.state = to_qstring(api::to_string(status.state));
    view.acquisition_state = to_qstring(api::acquisition_state(status.state));
    view.error = QString::fromStdString(status.error);
    view.active = api::active(status.state);
    view.recording = status.recording;
    const auto& gaps = status.gaps;
    view.gap_pending = gaps.pending_sequence.has_value();
    QString gap;
    if (gaps.recovering_usb) {
        gap = tr("Leitura interrompida. Aguardando dados do USB…");
    } else if (gaps.pending_sequence) {
        gap = tr("Leitura interrompida na sequência %1, sem retomada.").arg(*gaps.pending_sequence);
    } else if (gaps.expected_sequence && gaps.resumed_sequence) {
        gap = tr("Lacuna: esperada sequência %1, retomada em %2")
                  .arg(*gaps.expected_sequence)
                  .arg(*gaps.resumed_sequence);
    }
    if (!gap.isEmpty() && gaps.usb_cause && gaps.usb_cause->opcode) {
        gap += tr(" · USB 0x%1 %2")
                   .arg(QString::number(*gaps.usb_cause->opcode, 16).toUpper(),
                        gaps.usb_cause->inbound ? "IN" : "OUT");
    }
    if (!gap.isEmpty() && !gaps.pending_sequence && gaps.host_recovery_ns) {
        constexpr double NANOSECONDS_PER_MILLISECOND = 1'000'000.0;
        gap += tr(" · retomada USB em %L1 ms (host)")
                   .arg(*gaps.host_recovery_ns / NANOSECONDS_PER_MILLISECOND, 0, 'f', 1);
    }
    view.gap_text = std::move(gap);
    view.history_retained_bytes = static_cast<qint64>(status.history.retained_bytes);
    view.history_budget_bytes = static_cast<qint64>(status.history.configured_budget_bytes);
    view.history_blocks = static_cast<int>(status.history.blocks);
    view.history_duration_sec = status.history.duration_sec;
    view.capture_generation = status.history.generation;
    view.device = to_qstring(api::to_string(status.config.device));
    view.file = QString::fromStdString(status.file);
    view.manifest = QString::fromStdString(status.manifest);
    view.settings = settings_from(status.config);
    view.channel_mask = status.config.channel_mask;
    const auto& g = status.generator;
    view.generator.running = g.running;
    view.generator.configured = g.configured;
    view.generator.output_uncertain = g.output_uncertain;
    view.generator.origin = g.origin == api::GeneratorOrigin::DeviceReported ? QStringLiteral("device_reported")
                            : g.origin == api::GeneratorOrigin::InferredConfirmed ? QStringLiteral("inferred_confirmed")
                                                                                  : QStringLiteral("unknown");
    view.generator.error = QString::fromStdString(g.error);
    view.generator.points = static_cast<int>(g.points);
    view.generator.step_us = g.configured ? static_cast<double>(g.period_us) : 0.0;
    return view;
}

std::optional<RemoteFrame> describe_frame(api::PreviewFrame&& frame) {
    RemoteFrame view;
    auto& batch = view.batch;
    batch.sequence_id = frame.sequence;
    batch.timestamp_seconds = frame.time;
    batch.sample_rate_hz = frame.sample_rate_hz;
    batch.source = frame.source;
    view.display_sample_rate_hz = frame.display_sample_rate_hz.value_or(0.0);
    for (int ch = 0; ch < api::ANALOG_CHANNEL_SLOTS; ++ch) {
        auto& channel = frame.channels[ch];
        if (channel.display.size() > service::Preview::display_points ||
            channel.source_points > service::Preview::measurement_points ||
            (!channel.positions.empty() &&
             channel.positions.size() != channel.display.size())) {
            return std::nullopt;
        }
        const auto points = channel.source_points;
        if (points > 0 && batch.sample_rate_hz > 0.0) {
            view.source_spans[ch] =
                double(std::max<std::uint32_t>(1, points - 1)) /
                batch.sample_rate_hz;
        }
        view.positions[ch].reserve(channel.positions.size());
        std::uint32_t previous = 0;
        for (const auto sample : channel.positions) {
            if (sample < previous || sample >= points) {
                return std::nullopt;
            }
            view.positions[ch].push_back(points > 1 ? double(sample) / (points - 1) : 0.0);
            previous = sample;
        }
        view.display[ch] = std::move(channel.display);
    }
    view.has_analysis = frame.analysis.has_value();
    if (view.has_analysis) {
        const auto& window = *frame.analysis;
        batch.time_quality = window.time_quality;
        batch.host_timestamp_ns = window.host_time_ns;
        batch.timestamp_seconds = window.time;
        if (window.first_sequence <= batch.sequence_id) {
            batch.sequence_id = window.first_sequence;
        }
        batch.session_id = window.session_id;
        batch.configuration_segment_id = static_cast<std::uint32_t>(window.configuration_segment);
        batch.has_discontinuity = window.gap_before;
        if (window.gap_before) {
            batch.gap_duration_ns = window.gap_duration_ns;
        }
        for (int ch = 0; ch < api::ANALOG_CHANNEL_SLOTS; ++ch) {
            auto& channel = frame.channels[ch];
            if (channel.analysis.size() >
                service::Preview::measurement_points) {
                return std::nullopt;
            }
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
        return view;
    }
    std::array<core::ChannelStatistics, api::ANALOG_CHANNEL_SLOTS> stats{};
    bool measured = false;
    const auto unavailable = std::numeric_limits<float>::quiet_NaN();
    for (int ch = 0; ch < api::ANALOG_CHANNEL_SLOTS; ++ch) {
        auto& s = stats[ch];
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
            s.freq_valid = std::isfinite(s.estimated_freq_hz) &&
                           s.estimated_freq_hz > 0.0F;
        } else {
            s.min_volts = s.max_volts = s.mean_volts = s.rms_volts = s.estimated_freq_hz = unavailable;
            s.vpp_volts = unavailable;
        }
    }
    if (measured) {
        view.measurements = stats;
    }
    return view;
}

} // namespace hantek::presentation

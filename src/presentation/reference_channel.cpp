#include "hantek/presentation/reference_channel.hpp"

#include <QFileInfo>
#include <QUrl>

#include <filesystem>

namespace hantek::presentation {

namespace {
std::filesystem::path reference_path(const QString& path) {
    const QUrl url(path);
    return QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath();
}
} // namespace

void ReferenceChannel::set(dsp::ReferenceTrace trace, bool enabled) {
    store_.set(std::move(trace), enabled);
    emit changed();
}

void ReferenceChannel::set_enabled(bool enabled) {
    if (store_.set_enabled(enabled)) {
        emit changed();
    }
}

QString ReferenceChannel::name() const {
    return read([](const auto& r) { return QString::fromStdString(r.name); });
}
QString ReferenceChannel::source_description() const {
    return read([](const auto& r) { return QString::fromStdString(r.source_description); });
}
int ReferenceChannel::sample_count() const {
    return read([](const auto& r) { return static_cast<int>(r.samples.size()); });
}
double ReferenceChannel::sample_rate() const {
    return read([](const auto& r) { return r.sample_rate_hz; });
}
double ReferenceChannel::volt_div() const {
    return read([](const auto& r) { return r.display_volt_div; });
}
void ReferenceChannel::set_volt_div(double volts_per_div) {
    if (volts_per_div <= 0.0) {
        return;
    }
    store_.update([&](auto& r) { r.display_volt_div = volts_per_div; });
    emit changed();
}
double ReferenceChannel::offset_volts() const {
    return read([](const auto& r) { return r.display_offset_volts; });
}
void ReferenceChannel::set_offset_volts(double offset) {
    store_.update([&](auto& r) { r.display_offset_volts = offset; });
    emit changed();
}
QString ReferenceChannel::unit() const {
    return read([](const auto& r) { return QString::fromStdString(std::string(core::to_string(r.unit))); });
}
bool ReferenceChannel::valid() const {
    return read([](const auto& r) { return !r.empty(); });
}

void ReferenceChannel::set_file_error(QString error) {
    if (file_error_ == error) {
        return;
    }
    file_error_ = std::move(error);
    emit fileErrorChanged();
}

void ReferenceChannel::capture(int channel) {
    if (!capture_) {
        return;
    }
    auto trace = capture_(channel);
    if (!trace) {
        return set_file_error(trace.error());
    }
    set(std::move(*trace));
    set_file_error({});
}

bool ReferenceChannel::loadRfc(const QString& path, double sample_rate) {
    auto trace = dsp::ReferenceManager::load_rfc_file(reference_path(path), core::VoltageRange::Range_20V, sample_rate);
    if (!trace) {
        set_file_error(QString::fromStdString(trace.error()));
        return false;
    }
    set(std::move(*trace));
    set_file_error({});
    return true;
}

bool ReferenceChannel::saveRfc(const QString& path) {
    auto saved = dsp::ReferenceManager::save_rfc_file(snapshot(), reference_path(path));
    set_file_error(saved ? QString{} : QString::fromStdString(saved.error()));
    return saved.has_value();
}

bool ReferenceChannel::loadAmr(const QString& path, int channel, double sample_rate) {
    auto trace = dsp::ReferenceManager::load_from_amr_file(reference_path(path), channel, sample_rate);
    if (!trace) {
        return false;
    }
    set(std::move(*trace));
    return true;
}

void ReferenceChannel::clear() {
    store_.clear();
    emit changed();
}

QList<double> ReferenceChannel::samples() const {
    return read([](const auto& r) {
        QList<double> list;
        list.reserve(static_cast<qsizetype>(r.samples.size()));
        for (float v : r.samples) {
            list.append(static_cast<double>(v));
        }
        return list;
    });
}

QString ReferenceChannel::measurement(const QString& param) const {
    const auto ref = snapshot();
    if (ref.empty()) {
        return "---";
    }

    const auto& s = ref.statistics;
    const QString unit = QString::fromStdString(std::string(core::to_string(ref.unit)));
    const QString p = param.trimmed().toLower();

    auto format_time = [](float t_sec) -> QString {
        constexpr float SECONDS_PER_MILLISECOND = 1e-3F;
        constexpr float SECONDS_PER_MICROSECOND = 1e-6F;
        constexpr float MILLISECONDS_PER_SECOND = 1e3F;
        constexpr float MICROSECONDS_PER_SECOND = 1e6F;
        constexpr float NANOSECONDS_PER_SECOND = 1e9F;
        if (t_sec >= 1.0F) {
            return QString::number(t_sec, 'f', 3) + " s";
        }
        if (t_sec >= SECONDS_PER_MILLISECOND) {
            return QString::number(t_sec * MILLISECONDS_PER_SECOND, 'f', 2) + " ms";
        }
        if (t_sec >= SECONDS_PER_MICROSECOND) {
            return QString::number(t_sec * MICROSECONDS_PER_SECOND, 'f', 1) + " µs";
        }
        return QString::number(t_sec * NANOSECONDS_PER_SECOND, 'f', 0) + " ns";
    };

    auto format_freq = [](float f_hz) -> QString {
        constexpr float HERTZ_PER_MEGAHERTZ = 1e6F;
        constexpr float HERTZ_PER_KILOHERTZ = 1e3F;
        if (f_hz >= HERTZ_PER_MEGAHERTZ) {
            return QString::number(f_hz / HERTZ_PER_MEGAHERTZ, 'f', 3) + " MHz";
        }
        if (f_hz >= HERTZ_PER_KILOHERTZ) {
            return QString::number(f_hz / HERTZ_PER_KILOHERTZ, 'f', 3) + " kHz";
        }
        return QString::number(f_hz, 'f', 1) + " Hz";
    };

    // 12 Medidas de Nível
    if (p == "vpp" || p == "pp") {
        return QString::number(s.vpp_volts, 'f', 2) + " " + unit;
    }
    if (p == "vmax" || p == "max") {
        return QString::number(s.max_volts, 'f', 2) + " " + unit;
    }
    if (p == "vmin" || p == "min") {
        return QString::number(s.min_volts, 'f', 2) + " " + unit;
    }
    if (p == "vmean" || p == "mean") {
        return QString::number(s.mean_volts, 'f', 2) + " " + unit;
    }
    if (p == "vamp" || p == "amp") {
        return QString::number(s.vamp_volts, 'f', 2) + " " + unit;
    }
    if (p == "vtop" || p == "top") {
        return QString::number(s.top_volts, 'f', 2) + " " + unit;
    }
    if (p == "vbase" || p == "base") {
        return QString::number(s.base_volts, 'f', 2) + " " + unit;
    }
    if (p == "vmid" || p == "mid") {
        return QString::number(s.mid_volts, 'f', 2) + " " + unit;
    }
    if (p == "vrms" || p == "rms") {
        return QString::number(s.rms_volts, 'f', 2) + " " + unit;
    }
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

} // namespace hantek::presentation

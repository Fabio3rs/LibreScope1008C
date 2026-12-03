#include "hantek/presentation/math_engine.hpp"

#include <algorithm>
#include <utility>

namespace hantek::presentation {
namespace {

constexpr int MATH_SOURCE_CHANNEL_SLOTS = static_cast<int>(core::SampleBatch::CHANNEL_SLOTS);

} // namespace

void MathEngine::changed() {
    emit configChanged();
    compute();
}

void MathEngine::set_enabled(bool enabled) {
    if (enabled_ == enabled) {
        return;
    }
    enabled_ = enabled;
    changed();
}
void MathEngine::set_operator(int op) {
    if (operator_ == op || op < 0 || op > 4) {
        return;
    }
    operator_ = op;
    changed();
}
void MathEngine::set_channel_a(int channel) {
    if (channel_a_ == channel || channel < 0 || channel >= MATH_SOURCE_CHANNEL_SLOTS) {
        return;
    }
    channel_a_ = channel;
    changed();
}
void MathEngine::set_channel_b(int channel) {
    if (channel_b_ == channel || channel < 0 || channel >= MATH_SOURCE_CHANNEL_SLOTS) {
        return;
    }
    channel_b_ = channel;
    changed();
}
void MathEngine::set_scalar_b(double value) {
    if (scalar_b_ == value) {
        return;
    }
    scalar_b_ = value;
    changed();
}
void MathEngine::set_use_scalar_b(bool use) {
    if (use_scalar_b_ == use) {
        return;
    }
    use_scalar_b_ = use;
    changed();
}

QString MathEngine::unit() const {
    return read([](const auto& r) { return QString::fromUtf8(core::to_string(r.unit).data()); });
}

QString MathEngine::status() const {
    return read([](const auto &r) {
        if (!r.error_message.empty()) {
            return QString::fromStdString(r.error_message);
        }
        return QString::fromUtf8(dsp::to_string(r.status).data());
    });
}

QList<double> MathEngine::samples() const {
    return read([](const auto& r) {
        QList<double> list;
        list.reserve(static_cast<qsizetype>(r.samples.size()));
        for (const float v : r.samples) {
            list.append(static_cast<double>(v));
        }
        return list;
    });
}

QString MathEngine::measurement(const QString& param) const {
    const auto math_result = read([](const auto& r) { return r; });
    if (!math_result.valid) {
        return "---";
    }
    const auto& s = math_result.statistics;
    const QString unit = QString::fromUtf8(core::to_string(math_result.unit).data());
    const QString p = param.toLower();

    auto format_time = [](float t_sec) -> QString {
        constexpr float SECONDS_PER_MILLISECOND = 1e-3F;
        constexpr float SECONDS_PER_MICROSECOND = 1e-6F;
        constexpr float MILLISECONDS_PER_SECOND = 1e3F;
        constexpr float MICROSECONDS_PER_SECOND = 1e6F;
        constexpr float NANOSECONDS_PER_SECOND = 1e9F;
        if (t_sec <= 0.0F) {
            return "0.0 s";
        }
        if (t_sec >= 1.0F) {
            return QString::number(t_sec, 'f', 3) + " s";
        }
        if (t_sec >= SECONDS_PER_MILLISECOND) {
            return QString::number(t_sec * MILLISECONDS_PER_SECOND, 'f', 3) + " ms";
        }
        if (t_sec >= SECONDS_PER_MICROSECOND) {
            return QString::number(t_sec * MICROSECONDS_PER_SECOND, 'f', 3) + " us";
        }
        return QString::number(t_sec * NANOSECONDS_PER_SECOND, 'f', 1) + " ns";
    };

    auto format_freq = [](float f_hz) -> QString {
        constexpr float HZ_PER_MEGAHERTZ = 1e6F;
        constexpr float HZ_PER_KILOHERTZ = 1e3F;
        if (f_hz >= HZ_PER_MEGAHERTZ) {
            return QString::number(f_hz / HZ_PER_MEGAHERTZ, 'f', 3) + " MHz";
        }
        if (f_hz >= HZ_PER_KILOHERTZ) {
            return QString::number(f_hz / HZ_PER_KILOHERTZ, 'f', 3) + " kHz";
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

void MathEngine::compute() {
    if (!enabled_) {
        return;
    }
    const auto a = source_ ? source_(channel_a_) : std::nullopt;
    const auto b = (!use_scalar_b_ && source_) ? source_(channel_b_) : std::nullopt;
    const auto op = static_cast<dsp::MathOperator>(std::clamp(operator_, 0, 4));
    const Operand none;
    const auto& lhs = a ? *a : none;
    dsp::MathResult result;
    if (use_scalar_b_) {
        result = dsp::MathProcessor::compute_scalar(op, lhs.samples, lhs.sample_rate_hz, lhs.unit,
                                                    static_cast<float>(scalar_b_));
    } else {
        const auto& rhs = b ? *b : none;
        result = dsp::MathProcessor::compute(op, lhs.samples, lhs.sample_rate_hz, lhs.unit, rhs.samples,
                                             rhs.sample_rate_hz, rhs.unit);
    }
    {
        std::scoped_lock lock(mutex_);
        result_ = std::move(result);
    }
    emit resultUpdated();
}

} // namespace hantek::presentation

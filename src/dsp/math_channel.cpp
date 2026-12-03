#include "hantek/dsp/math_channel.hpp"
#include "hantek/dsp/measurements.hpp"
#include <cmath>
#include <limits>
#include <algorithm>

namespace hantek::dsp {

static std::pair<std::string_view, float> base_unit_factor(core::PhysicalUnit unit) {
    using core::PhysicalUnit;
    constexpr float MILLI_TO_BASE = 1e-3F;
    constexpr float KILO_TO_BASE = 1e3F;
    switch (unit) {
        case PhysicalUnit::Volts:
            return {"V", 1.0F};
        case PhysicalUnit::Millivolts:
            return {"V", MILLI_TO_BASE};
        case PhysicalUnit::Kilovolts:
            return {"V", KILO_TO_BASE};
        case PhysicalUnit::Amperes:
            return {"A", 1.0F};
        case PhysicalUnit::Milliamperes:
            return {"A", MILLI_TO_BASE};
        case PhysicalUnit::Celsius:
            return {"°C", 1.0F};
        case PhysicalUnit::Hertz:
            return {"Hz", 1.0F};
        case PhysicalUnit::Seconds:
            return {"s", 1.0F};
        case PhysicalUnit::Bar:
            return {"bar", 1.0F};
        case PhysicalUnit::Psi:
            return {"psi", 1.0F};
        case PhysicalUnit::KPa:
            return {"kPa", 1.0F};
        case PhysicalUnit::Watts:
            return {"W", 1.0F};
        case PhysicalUnit::Ohms:
            return {"Ω", 1.0F};
        case PhysicalUnit::VoltsSquared:
            return {"V²", 1.0F};
        case PhysicalUnit::Unitless:
            return {"", 1.0F};
        case PhysicalUnit::RawCounts:
            return {"counts", 1.0F};
    }
    return {"", 1.0F};
}

std::pair<core::PhysicalUnit, std::string>
MathProcessor::derive_unit(MathOperator op, core::PhysicalUnit unit_a, core::PhysicalUnit unit_b,
                           float& scale_a, float& scale_b) {
    using core::PhysicalUnit;
    scale_a = 1.0F;
    scale_b = 1.0F;

    if (op == MathOperator::Invert) {
        return {unit_a, ""};
    }

    const auto [base_a, factor_a] = base_unit_factor(unit_a);
    const auto [base_b, factor_b] = base_unit_factor(unit_b);

    if (op == MathOperator::Add || op == MathOperator::Subtract) {
        // Se uma for adimensional e a outra não, assume escalar na unidade da outra
        if (unit_a == PhysicalUnit::Unitless && unit_b != PhysicalUnit::Unitless) {
            return {unit_b, ""};
        }
        if (unit_b == PhysicalUnit::Unitless && unit_a != PhysicalUnit::Unitless) {
            return {unit_a, ""};
        }
        // Se ambas têm a mesma grandeza base (ex: Volts e Millivolts, ou Amperes e Milliamperes)
        if (base_a == base_b && !base_a.empty()) {
            scale_b = factor_b / factor_a;
            return {unit_a, ""};
        }
        if (unit_a == unit_b) {
            return {unit_a, ""};
        }
        return {PhysicalUnit::Unitless,
            "Unidades físicas incompatíveis para " + std::string(to_string(op)) + ": " +
            std::string(core::to_string(unit_a)) + " e " + std::string(core::to_string(unit_b))};
    }

    if (op == MathOperator::Multiply) {
        // Se uma for adimensional, o resultado herda a unidade da outra
        if (unit_a == PhysicalUnit::Unitless) {
            return {unit_b, ""};
        }
        if (unit_b == PhysicalUnit::Unitless) {
            return {unit_a, ""};
        }

        // V * A ou A * V -> W (Watts)
        if ((base_a == "V" && base_b == "A") || (base_a == "A" && base_b == "V")) {
            scale_a = factor_a;
            scale_b = factor_b;
            return {PhysicalUnit::Watts, ""};
        }

        // V * V -> V²
        if (base_a == "V" && base_b == "V") {
            scale_a = factor_a;
            scale_b = factor_b;
            return {PhysicalUnit::VoltsSquared, ""};
        }

        return {PhysicalUnit::Unitless, ""};
    }

    if (op == MathOperator::Divide) {
        // Divisão por adimensional: preserva unidade de A
        if (unit_b == PhysicalUnit::Unitless) {
            return {unit_a, ""};
        }

        // V / A -> Ω (Ohms)
        if (base_a == "V" && base_b == "A") {
            scale_a = factor_a;
            scale_b = factor_b;
            return {PhysicalUnit::Ohms, ""};
        }

        // Mesma grandeza base: razão adimensional
        if (base_a == base_b && !base_a.empty()) {
            scale_a = factor_a;
            scale_b = factor_b;
            return {PhysicalUnit::Unitless, ""};
        }

        if (unit_a == unit_b) {
            return {PhysicalUnit::Unitless, ""};
        }

        return {PhysicalUnit::Unitless, ""};
    }

    return {unit_a, ""};
}

namespace {

float divide_sample(float numerator, float denominator, MathResult& result) {
    constexpr auto invalid = std::numeric_limits<float>::quiet_NaN();
    if (!std::isfinite(numerator) || !std::isfinite(denominator)) {
        return invalid;
    }
    constexpr float MIN_DIVISOR_MAGNITUDE = 1e-7F;
    if (std::abs(denominator) < MIN_DIVISOR_MAGNITUDE) {
        result.division_by_zero_occurred = true;
        return invalid;
    }
    const float quotient = numerator / denominator;
    if (std::isfinite(quotient)) {
        return quotient;
    }
    result.division_overflow_occurred = true;
    return invalid;
}

void report_division_status(MathResult& result) {
    result.status = MathStatus::Success;
    if (result.division_by_zero_occurred) {
        result.status = MathStatus::ZeroDivisionWarning;
        result.error_message = result.division_overflow_occurred
            ? "Divisão por zero e overflow detectados"
            : "Divisão por zero detectada em uma ou mais amostras";
    } else if (result.division_overflow_occurred) {
        result.status = MathStatus::DivisionOverflowWarning;
        result.error_message = "Overflow detectado em uma ou mais divisões";
    }
}

} // namespace

MathResult MathProcessor::compute(
    MathOperator op,
    std::span<const float> samples_a,
    double rate_a,
    core::PhysicalUnit unit_a,
    std::span<const float> samples_b,
    double rate_b,
    core::PhysicalUnit unit_b,
    double time_offset_b)
{
    MathResult result;

    if (samples_a.empty() || !std::isfinite(rate_a) || rate_a <= 0.0) {
        result.status = MathStatus::EmptyInput;
        result.error_message = "Canal A sem amostras válidas ou taxa nula";
        return result;
    }

    if (op != MathOperator::Invert && (samples_b.empty() || !std::isfinite(rate_b) ||
                                      rate_b <= 0.0 || !std::isfinite(time_offset_b))) {
        result.status = MathStatus::EmptyInput;
        result.error_message = "Canal B sem amostras válidas ou taxa nula";
        return result;
    }

    float scale_a = 1.0F;
    float scale_b = 1.0F;
    auto [derived_unit, err_msg] = derive_unit(op, unit_a, unit_b, scale_a, scale_b);

    if (!err_msg.empty()) {
        result.status = MathStatus::IncompatibleUnits;
        result.error_message = std::move(err_msg);
        result.unit = derived_unit;
        return result;
    }

    result.unit = derived_unit;
    result.sample_rate_hz = rate_a;

    if (op == MathOperator::Invert) {
        result.samples.resize(samples_a.size());
        for (size_t i = 0; i < samples_a.size(); ++i) {
            const float v = -samples_a[i];
            result.samples[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
        }
        result.status = MathStatus::Success;
        result.valid = true;
        result.statistics = SignalProcessor::calculate_all_measurements(result.samples, result.sample_rate_hz);
        return result;
    }

    const bool fast_aligned = rate_a == rate_b && time_offset_b == 0.0;

    if (fast_aligned) {
        const size_t len = std::min(samples_a.size(), samples_b.size());
        result.samples.resize(len);
        float* r = result.samples.data();
        const float* a = samples_a.data();
        const float* b = samples_b.data();

        if (scale_a == 1.0F && scale_b == 1.0F) {
            switch (op) {
                case MathOperator::Add:
                    for (size_t i = 0; i < len; ++i) {
                        const float v = a[i] + b[i];
                        r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
                    }
                    break;
                case MathOperator::Subtract:
                    for (size_t i = 0; i < len; ++i) {
                        const float v = a[i] - b[i];
                        r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
                    }
                    break;
                case MathOperator::Multiply:
                    for (size_t i = 0; i < len; ++i) {
                        const float v = a[i] * b[i];
                        r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
                    }
                    break;
                case MathOperator::Divide:
                    for (size_t i = 0; i < len; ++i) {
                        r[i] = divide_sample(a[i], b[i], result);
                    }
                    break;
                default:
                    break;
            }
        } else {
            switch (op) {
                case MathOperator::Add:
                    for (size_t i = 0; i < len; ++i) {
                        const float v = a[i] * scale_a + b[i] * scale_b;
                        r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
                    }
                    break;
                case MathOperator::Subtract:
                    for (size_t i = 0; i < len; ++i) {
                        const float v = a[i] * scale_a - b[i] * scale_b;
                        r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
                    }
                    break;
                case MathOperator::Multiply:
                    for (size_t i = 0; i < len; ++i) {
                        const float v = (a[i] * scale_a) * (b[i] * scale_b);
                        r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
                    }
                    break;
                case MathOperator::Divide:
                    for (size_t i = 0; i < len; ++i) {
                        r[i] = divide_sample(a[i] * scale_a, b[i] * scale_b,
                                             result);
                    }
                    break;
                default:
                    break;
            }
        }
        result.samples.resize(samples_a.size(), std::numeric_limits<float>::quiet_NaN());
    } else {
        // Alinhamento temporal com interpolação linear de B no grid temporal de A
        const size_t len = samples_a.size();
        result.samples.resize(len);

        const double step_b = rate_b / rate_a;
        const double offset_b = -time_offset_b * rate_b;
        const double b_max_idx = static_cast<double>(samples_b.size() - 1);

        for (size_t i = 0; i < len; ++i) {
            const double pos_b = static_cast<double>(i) * step_b + offset_b;

            float vb = 0.0F;
            if (!std::isfinite(pos_b) || pos_b < 0.0 || pos_b > b_max_idx) {
                // Fora do intervalo temporal de B
                result.samples[i] = std::numeric_limits<float>::quiet_NaN();
                continue;
            }

            const size_t idx0 = static_cast<size_t>(pos_b);
            const double frac = pos_b - static_cast<double>(idx0);
            if (frac == 0.0) {
                vb = samples_b[idx0];
            } else {
                const auto idx1 = idx0 + 1;
                if (!std::isfinite(samples_b[idx0]) || !std::isfinite(samples_b[idx1])) {
                    result.samples[i] = std::numeric_limits<float>::quiet_NaN();
                    continue;
                }
                vb = static_cast<float>(std::lerp(double(samples_b[idx0]), double(samples_b[idx1]), frac));
            }
            vb *= scale_b;

            const float va = samples_a[i] * scale_a;
            float vr = 0.0F;

            switch (op) {
                case MathOperator::Add:
                    vr = va + vb;
                    break;
                case MathOperator::Subtract:
                    vr = va - vb;
                    break;
                case MathOperator::Multiply:
                    vr = va * vb;
                    break;
                case MathOperator::Divide:
                    vr = divide_sample(va, vb, result);
                    break;
                default:
                    break;
            }
            result.samples[i] = std::isfinite(vr) ? vr : std::numeric_limits<float>::quiet_NaN();
        }
    }

    report_division_status(result);

    result.valid = true;
    result.statistics = SignalProcessor::calculate_all_measurements(result.samples, result.sample_rate_hz);
    return result;
}

MathResult MathProcessor::compute_scalar(
    MathOperator op,
    std::span<const float> samples_a,
    double rate_a,
    core::PhysicalUnit unit_a,
    float scalar_b)
{
    MathResult result;
    if (samples_a.empty() || !std::isfinite(rate_a) || rate_a <= 0.0 ||
        (op != MathOperator::Invert && !std::isfinite(scalar_b))) {
        result.status = MathStatus::EmptyInput;
        result.error_message = "Canal A sem amostras válidas ou taxa nula";
        return result;
    }

    result.sample_rate_hz = rate_a;
    result.unit = unit_a;
    result.samples.resize(samples_a.size());

    const size_t len = samples_a.size();
    float* r = result.samples.data();
    const float* a = samples_a.data();

    switch (op) {
        case MathOperator::Add:
            for (size_t i = 0; i < len; ++i) {
                const float v = a[i] + scalar_b;
                r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
            }
            break;
        case MathOperator::Subtract:
            for (size_t i = 0; i < len; ++i) {
                const float v = a[i] - scalar_b;
                r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
            }
            break;
        case MathOperator::Multiply:
            for (size_t i = 0; i < len; ++i) {
                const float v = a[i] * scalar_b;
                r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
            }
            break;
        case MathOperator::Divide:
            for (size_t i = 0; i < len; ++i) {
                r[i] = divide_sample(a[i], scalar_b, result);
            }
            break;
        case MathOperator::Invert:
            for (size_t i = 0; i < len; ++i) {
                const float v = -a[i];
                r[i] = std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
            }
            break;
        default:
            break;
    }

    report_division_status(result);

    result.valid = true;
    result.statistics = SignalProcessor::calculate_all_measurements(result.samples, result.sample_rate_hz);
    return result;
}

} // namespace hantek::dsp

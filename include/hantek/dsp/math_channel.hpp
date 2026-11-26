#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <span>
#include <utility>
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"

namespace hantek::dsp {

enum class MathOperator : uint8_t {
    Add      = 0, // A + B
    Subtract = 1, // A - B
    Multiply = 2, // A * B
    Divide   = 3, // A / B
    Invert   = 4  // -A (Inversão de polaridade)
};

[[nodiscard]] constexpr std::string_view to_string(MathOperator op) noexcept {
    switch (op) {
        case MathOperator::Add:      return "A + B";
        case MathOperator::Subtract: return "A - B";
        case MathOperator::Multiply: return "A * B";
        case MathOperator::Divide:   return "A / B";
        case MathOperator::Invert:   return "-A";
    }
    return "Unknown";
}

enum class MathStatus : uint8_t {
    Success = 0,
    EmptyInput,
    IncompatibleUnits,
    ZeroDivisionWarning,
    InvalidRateOrTiming,
    DivisionOverflowWarning
};

[[nodiscard]] constexpr std::string_view to_string(MathStatus status) noexcept {
    switch (status) {
        case MathStatus::Success:             return "Success";
        case MathStatus::EmptyInput:          return "Empty input channel";
        case MathStatus::IncompatibleUnits:   return "Incompatible physical units";
        case MathStatus::ZeroDivisionWarning: return "Zero division warning";
        case MathStatus::InvalidRateOrTiming: return "Invalid sample rate or timing";
        case MathStatus::DivisionOverflowWarning: return "Division overflow warning";
    }
    return "Unknown status";
}

struct MathResult {
    std::vector<float> samples;
    double sample_rate_hz{0.0};
    core::PhysicalUnit unit{core::PhysicalUnit::Unitless};
    MathStatus status{MathStatus::EmptyInput};
    std::string error_message;
    bool valid{false};
    bool division_by_zero_occurred{false};
    bool division_overflow_occurred{false};
    core::ChannelStatistics statistics{};
};

class MathProcessor {
public:
    /**
     * @brief Avalia a compatibilidade de unidades e deriva a unidade física e fatores de escala
     * @return pair<PhysicalUnit, mensagem de erro> (se erro, mensagem não vazia)
     */
    [[nodiscard]] static std::pair<core::PhysicalUnit, std::string>
    derive_unit(MathOperator op, core::PhysicalUnit unit_a, core::PhysicalUnit unit_b,
                float& scale_a, float& scale_b);

    /**
     * @brief Computa o canal matemático sobre dois vetores de amostras com alinhamento temporal
     */
    [[nodiscard]] static MathResult compute(
        MathOperator op,
        std::span<const float> samples_a,
        double rate_a,
        core::PhysicalUnit unit_a,
        std::span<const float> samples_b = {},
        double rate_b = 0.0,
        core::PhysicalUnit unit_b = core::PhysicalUnit::Unitless,
        double time_offset_b = 0.0);

    /**
     * @brief Computa o canal matemático entre um vetor e um escalar constante
     */
    [[nodiscard]] static MathResult compute_scalar(
        MathOperator op,
        std::span<const float> samples_a,
        double rate_a,
        core::PhysicalUnit unit_a,
        float scalar_b);
};

} // namespace hantek::dsp

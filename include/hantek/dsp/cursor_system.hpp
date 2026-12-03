#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <span>
#include <cmath>
#include <utility>
#include "hantek/core/types.hpp"

namespace hantek::dsp {

enum class CursorMode : uint8_t {
    Off        = 0,
    Vertical   = 1, // Cursores temporais (T1, T2, Δt, 1/Δt)
    Horizontal = 2, // Cursores de amplitude (V1, V2, ΔV)
    Crosshair  = 3, // Cursores cruzados (tempo e amplitude independentes)
    Tracking   = 4  // Cursores de acompanhamento (T1, T2 no tempo; V1, V2 rastreiam a forma de onda)
};

[[nodiscard]] constexpr std::string_view to_string(CursorMode mode) noexcept {
    switch (mode) {
        case CursorMode::Off:        return "Off";
        case CursorMode::Vertical:   return "Vertical";
        case CursorMode::Horizontal: return "Horizontal";
        case CursorMode::Crosshair:  return "Crosshair";
        case CursorMode::Tracking:   return "Tracking";
    }
    return "Unknown";
}

struct CursorReadout {
    CursorMode mode{CursorMode::Off};
    int source_channel{0};
    core::PhysicalUnit unit_v{core::PhysicalUnit::Volts};
    core::PhysicalUnit unit_t{core::PhysicalUnit::Seconds};

    // Coordenadas físicas
    double t1_s{0.0};
    double t2_s{0.0};
    double dt_s{0.0};
    double inv_dt_hz{0.0};

    double v1{0.0};
    double v2{0.0};
    double dv{0.0};

    // Indicadores de validade
    bool t1_valid{false};
    bool t2_valid{false};
    bool dt_valid{false};
    bool inv_dt_valid{false};

    bool v1_valid{false};
    bool v2_valid{false};
    bool dv_valid{false};

    // Strings formatadas em grandezas físicas (com unidades corretas)
    std::string str_t1{"---"};
    std::string str_t2{"---"};
    std::string str_dt{"---"};
    std::string str_inv_dt{"---"};
    std::string str_v1{"---"};
    std::string str_v2{"---"};
    std::string str_dv{"---"};
};

class CursorSystem {
public:
    static constexpr double DEFAULT_SECOND_CURSOR_TIME_S = 0.001;

    /**
     * @brief Formata tempo com prefixos SI apropriados (s, ms, us, ns)
     */
    [[nodiscard]] static std::string format_time(double t_sec);

    /**
     * @brief Formata frequência com prefixos SI (Hz, kHz, MHz)
     */
    [[nodiscard]] static std::string format_frequency(double f_hz);

    /**
     * @brief Formata amplitude na unidade física correspondente (V, mV, kV, A, mA, W, Ω, etc.)
     */
    [[nodiscard]] static std::string format_amplitude(double val, core::PhysicalUnit unit);

    /**
     * @brief Interpola linearmente a amplitude de uma série temporal contínua no instante t
     * @return pair<amplitude, validade> (se fora do buffer ou em gap/NaN, retorna {0.0, false})
     */
    [[nodiscard]] static std::pair<double, bool> sample_at_time(
        std::span<const float> samples,
        double sample_rate_hz,
        double t_seconds,
        double t_start_seconds = 0.0);

    /**
     * @brief Computa todas as leituras e deltas do cursor no domínio dos dados
     */
    [[nodiscard]] static CursorReadout update(
        CursorMode mode,
        int source_channel,
        core::PhysicalUnit unit_v,
        double t1_s,
        double t2_s,
        double v1,
        double v2,
        std::span<const float> source_samples = {},
        double sample_rate_hz = 0.0,
        double t_start_seconds = 0.0);
};

} // namespace hantek::dsp

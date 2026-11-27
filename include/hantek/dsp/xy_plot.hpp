#pragma once

#include <vector>
#include <span>
#include <cmath>
#include <utility>
#include "hantek/core/types.hpp"

namespace hantek::dsp {

struct XyPoint {
    float x{0.0f};
    float y{0.0f};
    bool valid{true}; // Se false, indica gap ou descontinuidade de traço
};

struct XyResult {
    std::vector<XyPoint> points;
    core::PhysicalUnit unit_x{core::PhysicalUnit::Volts};
    core::PhysicalUnit unit_y{core::PhysicalUnit::Volts};
    double estimated_phase_deg{0.0}; // Defasagem angular estimada em graus (0° a 180°)
    bool phase_valid{false};
    float min_x{0.0f};
    float max_x{0.0f};
    float min_y{0.0f};
    float max_y{0.0f};
    bool valid{false};
};

class XyProcessor {
public:
    /**
     * @brief Computa os pontos do plano X-Y e estima parâmetros de Lissajous
     * @param samples_x Amostras do canal do eixo horizontal X
     * @param rate_x Taxa de amostragem de X em Hz
     * @param unit_x Unidade física de X
     * @param samples_y Amostras do canal do eixo vertical Y
     * @param rate_y Taxa de amostragem de Y em Hz
     * @param unit_y Unidade física de Y
     * @param deskew_seconds Ajuste temporal (em segundos) para compensar atraso intercanal
     */
    [[nodiscard]] static XyResult compute(
        std::span<const float> samples_x,
        double rate_x,
        core::PhysicalUnit unit_x,
        std::span<const float> samples_y,
        double rate_y,
        core::PhysicalUnit unit_y,
        double deskew_seconds = 0.0);

    /**
     * @brief Estima a defasagem de fase entre X e Y a partir da elipse de Lissajous
     * Usa o primeiro trecho válido contínuo de maior comprimento, com mínimo de 16 pares.
     * @return pair<fase_em_graus, validade>
     */
    [[nodiscard]] static std::pair<double, bool> estimate_phase_difference(
        std::span<const XyPoint> points);
};

} // namespace hantek::dsp

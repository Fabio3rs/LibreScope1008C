#pragma once

#include <vector>
#include <span>
#include <cmath>
#include <optional>
#include <algorithm>
#include "hantek/core/types.hpp"

namespace hantek::dsp {

struct PulseMeasurements {
    float duty_cycle_percent{0.0f}; // 0.0 a 100.0%
    float positive_width_sec{0.0f}; // Largura do pulso em nível alto
    float negative_width_sec{0.0f}; // Largura do pulso em nível baixo
    float period_sec{0.0f};         // Período total (t_high + t_low)
};

class SignalProcessor {
public:
    // Calcula Duty Cycle e larguras de pulso com limiar de 50% entre Vmin e Vmax
    static std::optional<PulseMeasurements> measure_pulse(
        std::span<const float> samples,
        double sample_rate_hz
    ) {
        if (samples.size() < 10 || sample_rate_hz <= 0.0) {
            return std::nullopt;
        }

        float min_v = *std::min_element(samples.begin(), samples.end());
        float max_v = *std::max_element(samples.begin(), samples.end());
        float vpp = max_v - min_v;
        if (vpp < 0.1f) {
            return std::nullopt; // Sinal muito fraco ou DC
        }

        const float threshold = min_v + vpp * 0.5f;
        const double dt = 1.0 / sample_rate_hz;

        // Localiza primeira borda de subida
        size_t start_idx = 0;
        bool found_start = false;
        for (size_t i = 1; i < samples.size(); ++i) {
            if (samples[i - 1] <= threshold && samples[i] > threshold) {
                start_idx = i;
                found_start = true;
                break;
            }
        }

        if (!found_start) return std::nullopt;

        // Mede tempo em nível alto até a borda de descida
        size_t fall_idx = 0;
        bool found_fall = false;
        for (size_t i = start_idx; i < samples.size(); ++i) {
            if (samples[i - 1] >= threshold && samples[i] < threshold) {
                fall_idx = i;
                found_fall = true;
                break;
            }
        }

        if (!found_fall) return std::nullopt;

        // Mede tempo em nível baixo até a próxima borda de subida
        size_t next_rise_idx = 0;
        bool found_next_rise = false;
        for (size_t i = fall_idx; i < samples.size(); ++i) {
            if (samples[i - 1] <= threshold && samples[i] > threshold) {
                next_rise_idx = i;
                found_next_rise = true;
                break;
            }
        }

        if (!found_next_rise) return std::nullopt;

        PulseMeasurements m{};
        m.positive_width_sec = static_cast<float>((fall_idx - start_idx) * dt);
        m.negative_width_sec = static_cast<float>((next_rise_idx - fall_idx) * dt);
        m.period_sec = m.positive_width_sec + m.negative_width_sec;
        if (m.period_sec > 0.0f) {
            m.duty_cycle_percent = (m.positive_width_sec / m.period_sec) * 100.0f;
        }

        return m;
    }

    // Localizador de disparo por software (SoftTrigger)
    static std::optional<size_t> find_trigger_point(
        std::span<const float> samples,
        core::TriggerSlope slope,
        float level_volts
    ) {
        if (samples.size() < 2) return std::nullopt;

        for (size_t i = 1; i < samples.size(); ++i) {
            if (slope == core::TriggerSlope::Rising) {
                if (samples[i - 1] <= level_volts && samples[i] > level_volts) {
                    return i;
                }
            } else {
                if (samples[i - 1] >= level_volts && samples[i] < level_volts) {
                    return i;
                }
            }
        }

        return std::nullopt;
    }

    // Decimação simples por fator N
    static std::vector<float> decimate(std::span<const float> in, size_t factor) {
        if (factor <= 1 || in.empty()) {
            return std::vector<float>(in.begin(), in.end());
        }

        std::vector<float> out;
        out.reserve((in.size() / factor) + 1);
        for (size_t i = 0; i < in.size(); i += factor) {
            out.push_back(in[i]);
        }
        return out;
    }

    // Interpolação linear 2x
    static std::vector<float> interpolate_linear_2x(std::span<const float> in) {
        if (in.size() < 2) {
            return std::vector<float>(in.begin(), in.end());
        }

        std::vector<float> out;
        out.reserve(in.size() * 2 - 1);
        for (size_t i = 0; i < in.size() - 1; ++i) {
            out.push_back(in[i]);
            out.push_back(0.5f * (in[i] + in[i + 1]));
        }
        out.push_back(in.back());
        return out;
    }
};

} // namespace hantek::dsp

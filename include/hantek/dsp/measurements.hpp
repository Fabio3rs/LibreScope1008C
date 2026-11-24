#pragma once

#include <vector>
#include <span>
#include <cmath>
#include <optional>
#include <algorithm>
#include <array>
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"

namespace hantek::dsp {

struct PulseMeasurements {
    float duty_cycle_percent{0.0f}; // 0.0 a 100.0%
    float positive_width_sec{0.0f}; // Largura do pulso em nível alto
    float negative_width_sec{0.0f}; // Largura do pulso em nível baixo
    float period_sec{0.0f};         // Período total (t_high + t_low)
};

/// Estrutura para os 5 maiores picos e 5 menores vales (algoritmo PreMeas de MeasDll.dll)
struct PeakTroughArray {
    std::array<int16_t, 5> top_peaks{-32767, -32767, -32767, -32767, -32767};
    std::array<int16_t, 5> top_troughs{32767, 32767, 32767, 32767, 32767};

    [[nodiscard]] int16_t trimmed_peak() const { return top_peaks[4]; }
    [[nodiscard]] int16_t trimmed_trough() const { return top_troughs[4]; }
    [[nodiscard]] int16_t max_peak() const { return top_peaks[0]; }
    [[nodiscard]] int16_t min_trough() const { return top_troughs[0]; }
};

class SignalProcessor {
public:
    /**
     * @brief Calcula o conjunto completo das 20 medidas automáticas do osciloscópio (G20)
     * 12 medidas de tensão: Vpp, Vmax, Vmin, Vmean, Vamp, Vtop, Vbase, Vmid, Vrms, Vcrms, Overshoot, Preshoot
     * 8 medidas temporais: Freq, Período, RiseTime, FallTime, +Width, -Width, +Duty, -Duty
     */
    static core::ChannelStatistics calculate_all_measurements(
        std::span<const float> samples,
        double sample_rate_hz
    ) {
        core::SampleBatch b;
        b.sample_rate_hz = sample_rate_hz;
        b.time_quality = (sample_rate_hz > 0.0) ? core::TimeQuality::HardwareClock : core::TimeQuality::Unknown;
        b.channels[0].assign(samples.begin(), samples.end());
        return b.calculate_statistics(0);
    }
    /**
     * @brief Algoritmo PreMeas auditado em MeasDll.dll: 0x10001240 com correção do defeito de mínimo
     * Rastreia os 5 maiores picos e os 5 menores vales de forma independente.
     * Na DLL original, amostras que entravam no ramo de pico saltavam a avaliação de vales, corrompendo
     * a detecção de mínimos em séries crescentes, constantes e pequenas. Esta implementação corrige o fluxo.
     */
    static PeakTroughArray pre_meas(std::span<const int16_t> samples) {
        PeakTroughArray pt;
        if (samples.empty()) {
            pt.top_peaks.fill(0);
            pt.top_troughs.fill(0);
            return pt;
        }

        size_t count = 0;
        for (int16_t s : samples) {
            ++count;
            // 1. Rastreio de picos (ordem decrescente)
            if (s > pt.top_peaks[0]) {
                pt.top_peaks[4] = pt.top_peaks[3];
                pt.top_peaks[3] = pt.top_peaks[2];
                pt.top_peaks[2] = pt.top_peaks[1];
                pt.top_peaks[1] = pt.top_peaks[0];
                pt.top_peaks[0] = s;
            } else if (s > pt.top_peaks[1]) {
                pt.top_peaks[4] = pt.top_peaks[3];
                pt.top_peaks[3] = pt.top_peaks[2];
                pt.top_peaks[2] = pt.top_peaks[1];
                pt.top_peaks[1] = s;
            } else if (s > pt.top_peaks[2]) {
                pt.top_peaks[4] = pt.top_peaks[3];
                pt.top_peaks[3] = pt.top_peaks[2];
                pt.top_peaks[2] = s;
            } else if (s > pt.top_peaks[3]) {
                pt.top_peaks[4] = pt.top_peaks[3];
                pt.top_peaks[3] = s;
            } else if (s > pt.top_peaks[4]) {
                pt.top_peaks[4] = s;
            }

            // 2. Rastreio de vales/mínimos (ordem crescente) - AVALIADO INDEPENDENTEMENTE (G10)
            if (s < pt.top_troughs[0]) {
                pt.top_troughs[4] = pt.top_troughs[3];
                pt.top_troughs[3] = pt.top_troughs[2];
                pt.top_troughs[2] = pt.top_troughs[1];
                pt.top_troughs[1] = pt.top_troughs[0];
                pt.top_troughs[0] = s;
            } else if (s < pt.top_troughs[1]) {
                pt.top_troughs[4] = pt.top_troughs[3];
                pt.top_troughs[3] = pt.top_troughs[2];
                pt.top_troughs[2] = pt.top_troughs[1];
                pt.top_troughs[1] = s;
            } else if (s < pt.top_troughs[2]) {
                pt.top_troughs[4] = pt.top_troughs[3];
                pt.top_troughs[3] = pt.top_troughs[2];
                pt.top_troughs[2] = s;
            } else if (s < pt.top_troughs[3]) {
                pt.top_troughs[4] = pt.top_troughs[3];
                pt.top_troughs[3] = s;
            } else if (s < pt.top_troughs[4]) {
                pt.top_troughs[4] = s;
            }
        }

        // Para séries pequenas (< 5 amostras), preenche posições restantes com os extremos válidos observados
        if (count < 5) {
            for (size_t i = count; i < 5; ++i) {
                pt.top_peaks[i] = pt.top_peaks[count - 1];
                pt.top_troughs[i] = pt.top_troughs[count - 1];
            }
        }

        return pt;
    }

    /**
     * @brief CalVpp reconstruído de MeasDll.dll: 0x10001830
     * Vpp = ((volt_div * 8.0) / 4095.0) * (peak - trough)
     */
    static double calculate_calibrated_vpp(
        int16_t peak,
        int16_t trough,
        double volt_div = 1.0,
        int16_t adc_span = 4095
    ) {
        if (adc_span <= 0) return 0.0;
        return ((volt_div * 8.0) / static_cast<double>(adc_span)) * static_cast<double>(peak - trough);
    }

    /**
     * @brief CalRiseTime reconstruído de MeasDll.dll: 0x100013C0
     * Mede o tempo de transição de 10% a 90% da amplitude.
     */
    static std::optional<double> calculate_rise_time(
        std::span<const float> samples,
        double dt
    ) {
        if (samples.size() < 4 || dt <= 0.0) return std::nullopt;
        float vmin = *std::min_element(samples.begin(), samples.end());
        float vmax = *std::max_element(samples.begin(), samples.end());
        float vpp = vmax - vmin;
        if (vpp < 0.1f) return std::nullopt;

        float low_thresh = vmin + vpp * 0.10f;
        float high_thresh = vmin + vpp * 0.90f;

        size_t t_10 = 0;
        size_t t_90 = 0;
        bool found_10 = false;
        bool found_90 = false;

        for (size_t i = 1; i < samples.size(); ++i) {
            if (!found_10 && samples[i - 1] <= low_thresh && samples[i] > low_thresh) {
                t_10 = i;
                found_10 = true;
            }
            if (found_10 && !found_90 && samples[i - 1] <= high_thresh && samples[i] >= high_thresh) {
                t_90 = i;
                found_90 = true;
                break;
            }
        }

        if (found_10 && found_90 && t_90 > t_10) {
            return static_cast<double>(t_90 - t_10) * dt;
        }
        return std::nullopt;
    }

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

    // Decimação por média de bloco para renderização responsiva
    static std::vector<float> decimate(std::span<const float> input, size_t target_points) {
        if (input.empty() || target_points == 0) return {};
        if (input.size() <= target_points) {
            return std::vector<float>(input.begin(), input.end());
        }

        std::vector<float> output;
        output.reserve(target_points);

        double step = static_cast<double>(input.size()) / static_cast<double>(target_points);
        for (size_t i = 0; i < target_points; ++i) {
            size_t start = static_cast<size_t>(i * step);
            size_t end = std::min(static_cast<size_t>((i + 1) * step), input.size());
            if (start >= end) start = end - 1;

            float sum = 0.0f;
            for (size_t j = start; j < end; ++j) {
                sum += input[j];
            }
            output.push_back(sum / static_cast<float>(end - start));
        }

        return output;
    }

    // Interpolação linear para aumento de resolução visual
    static std::vector<float> interpolate_linear(std::span<const float> input, size_t target_points) {
        if (input.size() < 2 || target_points <= input.size()) {
            return std::vector<float>(input.begin(), input.end());
        }

        std::vector<float> output;
        output.reserve(target_points);

        double step = static_cast<double>(input.size() - 1) / static_cast<double>(target_points - 1);
        for (size_t i = 0; i < target_points; ++i) {
            double pos = i * step;
            size_t idx = static_cast<size_t>(pos);
            double frac = pos - idx;

            if (idx + 1 < input.size()) {
                float val = static_cast<float>((1.0 - frac) * input[idx] + frac * input[idx + 1]);
                output.push_back(val);
            } else {
                output.push_back(input.back());
            }
        }

        return output;
    }

    static std::vector<float> interpolate_linear_2x(std::span<const float> input) {
        if (input.empty()) return {};
        if (input.size() == 1) return {input[0]};
        return interpolate_linear(input, input.size() * 2 - 1);
    }
};

} // namespace hantek::dsp

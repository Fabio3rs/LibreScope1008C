#pragma once

#include <vector>
#include <span>
#include <cmath>
#include <optional>
#include <algorithm>
#include <array>
#include <limits>
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"

namespace hantek::dsp {

struct PulseMeasurements {
    float duty_cycle_percent{0.0F}; // 0.0 a 100.0%
    float positive_width_sec{0.0F}; // Largura do pulso em nível alto
    float negative_width_sec{0.0F}; // Largura do pulso em nível baixo
    float period_sec{0.0F};         // Período total (t_high + t_low)
};

/// Estrutura para os 5 maiores picos e 5 menores vales (algoritmo PreMeas de MeasDll.dll)
struct PeakTroughArray {
    static constexpr std::size_t RETAINED_EXTREMA_PER_SIDE = 5;
    static constexpr auto lowest = std::numeric_limits<int16_t>::min();
    static constexpr auto highest = std::numeric_limits<int16_t>::max();
    std::array<int16_t, RETAINED_EXTREMA_PER_SIDE> top_peaks{lowest, lowest, lowest, lowest, lowest};
    std::array<int16_t, RETAINED_EXTREMA_PER_SIDE> top_troughs{highest, highest, highest, highest, highest};

    [[nodiscard]] int16_t trimmed_peak() const { return top_peaks.back(); }
    [[nodiscard]] int16_t trimmed_trough() const { return top_troughs.back(); }
    [[nodiscard]] int16_t max_peak() const { return top_peaks[0]; }
    [[nodiscard]] int16_t min_trough() const { return top_troughs[0]; }
};

class SignalProcessor {
    static constexpr double MIN_TIMING_PEAK_TO_PEAK_V = 0.02;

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
        const auto time_quality = (sample_rate_hz > 0.0)
            ? core::TimeQuality::HardwareClock : core::TimeQuality::Unknown;
        return core::SampleBatch::calculate_voltage_statistics(samples, sample_rate_hz, time_quality);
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
        for (size_t i = count; i < pt.top_peaks.size(); ++i) {
            pt.top_peaks[i] = pt.top_peaks[count - 1];
            pt.top_troughs[i] = pt.top_troughs[count - 1];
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
        int16_t adc_span = static_cast<int16_t>(core::MAX_RAW_ADC_CODE)
    ) {
        if (adc_span <= 0) {
            return 0.0;
        }
        constexpr double LEGACY_VPP_SPAN_DIVISIONS = 8.0;
        return ((volt_div * LEGACY_VPP_SPAN_DIVISIONS) / static_cast<double>(adc_span)) *
               static_cast<double>(peak - trough);
    }

    /**
     * @brief CalRiseTime reconstruído de MeasDll.dll: 0x100013C0 com interpolação linear contínua
     * Mede o tempo médio de transição de 10% a 90% da amplitude, seguro contra NaN e transições largas.
     */
    static std::optional<double> calculate_rise_time(
        std::span<const float> samples,
        double dt
    ) {
        if (samples.size() < 4 || !std::isfinite(dt) || dt <= 0.0) {
            return std::nullopt;
        }
        float vmin = std::numeric_limits<float>::infinity();
        float vmax = -std::numeric_limits<float>::infinity();
        size_t finite_count = 0;
        for (float v : samples) {
            if (!std::isfinite(v)) {
                continue;
            }
            ++finite_count;
            if (v < vmin) {
                vmin = v;
            }
            if (v > vmax) {
                vmax = v;
            }
        }
        if (finite_count < 4) {
            return std::nullopt;
        }
        const double vpp = static_cast<double>(vmax) - static_cast<double>(vmin);
        if (vpp < MIN_TIMING_PEAK_TO_PEAK_V) {
            return std::nullopt;
        }

        const double low_thresh = static_cast<double>(vmin) + vpp * 0.10;
        const double high_thresh = static_cast<double>(vmin) + vpp * 0.90;

        double sum_rise = 0.0;
        size_t count_rise = 0;
        double rise_start = -1.0;

        for (size_t i = 1; i < samples.size(); ++i) {
            if (!std::isfinite(samples[i - 1]) || !std::isfinite(samples[i])) {
                rise_start = -1.0;
                continue;
            }
            const double prev = samples[i - 1];
            const double curr = samples[i];
            const auto crossing = [&](double level) {
                return static_cast<double>(i - 1) + (level - prev) / (curr - prev);
            };

            if (curr > prev) {
                if (prev <= low_thresh && curr > low_thresh) {
                    rise_start = crossing(low_thresh);
                }
                if (rise_start >= 0.0 && prev < high_thresh && curr >= high_thresh) {
                    sum_rise += (crossing(high_thresh) - rise_start) * dt;
                    ++count_rise;
                    rise_start = -1.0;
                }
            } else if (curr < prev) {
                if (curr <= low_thresh) {
                    rise_start = -1.0;
                }
            }
        }

        if (count_rise > 0) {
            return sum_rise / static_cast<double>(count_rise);
        }
        return std::nullopt;
    }

    /**
     * @brief Mede o tempo médio de descida (Fall Time) de 90% a 10% da amplitude
     * com interpolação linear contínua, seguro contra NaN e transições largas.
     */
    static std::optional<double> calculate_fall_time(
        std::span<const float> samples,
        double dt
    ) {
        if (samples.size() < 4 || !std::isfinite(dt) || dt <= 0.0) {
            return std::nullopt;
        }
        float vmin = std::numeric_limits<float>::infinity();
        float vmax = -std::numeric_limits<float>::infinity();
        size_t finite_count = 0;
        for (float v : samples) {
            if (!std::isfinite(v)) {
                continue;
            }
            ++finite_count;
            if (v < vmin) {
                vmin = v;
            }
            if (v > vmax) {
                vmax = v;
            }
        }
        if (finite_count < 4) {
            return std::nullopt;
        }
        const double vpp = static_cast<double>(vmax) - static_cast<double>(vmin);
        if (vpp < MIN_TIMING_PEAK_TO_PEAK_V) {
            return std::nullopt;
        }

        const double low_thresh = static_cast<double>(vmin) + vpp * 0.10;
        const double high_thresh = static_cast<double>(vmin) + vpp * 0.90;

        double sum_fall = 0.0;
        size_t count_fall = 0;
        double fall_start = -1.0;

        for (size_t i = 1; i < samples.size(); ++i) {
            if (!std::isfinite(samples[i - 1]) || !std::isfinite(samples[i])) {
                fall_start = -1.0;
                continue;
            }
            const double prev = samples[i - 1];
            const double curr = samples[i];
            const auto crossing = [&](double level) {
                return static_cast<double>(i - 1) + (level - prev) / (curr - prev);
            };

            if (curr < prev) {
                if (prev >= high_thresh && curr < high_thresh) {
                    fall_start = crossing(high_thresh);
                }
                if (fall_start >= 0.0 && prev > low_thresh && curr <= low_thresh) {
                    sum_fall += (crossing(low_thresh) - fall_start) * dt;
                    ++count_fall;
                    fall_start = -1.0;
                }
            } else if (curr > prev) {
                if (curr >= high_thresh) {
                    fall_start = -1.0;
                }
            }
        }

        if (count_fall > 0) {
            return sum_fall / static_cast<double>(count_fall);
        }
        return std::nullopt;
    }

    // Calcula Duty Cycle e larguras de pulso com limiar de 50% entre Vmin e Vmax
    static std::optional<PulseMeasurements> measure_pulse(
        std::span<const float> samples,
        double sample_rate_hz
    ) {
        constexpr int MIN_PULSE_WINDOW_SAMPLES = 10;
        if (samples.size() < MIN_PULSE_WINDOW_SAMPLES ||
            !std::isfinite(sample_rate_hz) || sample_rate_hz <= 0.0) {
            return std::nullopt;
        }

        float min_v = std::numeric_limits<float>::infinity();
        float max_v = -std::numeric_limits<float>::infinity();
        size_t finite_count = 0;
        for (float v : samples) {
            if (!std::isfinite(v)) {
                continue;
            }
            ++finite_count;
            if (v < min_v) {
                min_v = v;
            }
            if (v > max_v) {
                max_v = v;
            }
        }
        if (finite_count < 4) {
            return std::nullopt;
        }
        const double vpp = static_cast<double>(max_v) - static_cast<double>(min_v);
        if (vpp < MIN_TIMING_PEAK_TO_PEAK_V) {
            return std::nullopt; // Sinal muito fraco ou DC
        }

        const double threshold = static_cast<double>(min_v) + vpp * 0.5;
        const double dt = 1.0 / sample_rate_hz;

        double start_idx = -1.0;
        double fall_idx = -1.0;
        double next_rise_idx = -1.0;

        for (size_t i = 1; i < samples.size(); ++i) {
            if (!std::isfinite(samples[i - 1]) || !std::isfinite(samples[i])) {
                start_idx = -1.0;
                fall_idx = -1.0;
                continue;
            }
            const double prev = samples[i - 1];
            const double curr = samples[i];
            const auto crossing = [&](double lvl) {
                return static_cast<double>(i - 1) + (lvl - prev) / (curr - prev);
            };

            if (start_idx < 0.0 && prev <= threshold && curr > threshold) {
                start_idx = crossing(threshold);
            } else if (start_idx >= 0.0 && fall_idx < 0.0 && prev >= threshold && curr < threshold) {
                fall_idx = crossing(threshold);
            } else if (fall_idx >= 0.0 && next_rise_idx < 0.0 && prev <= threshold && curr > threshold) {
                next_rise_idx = crossing(threshold);
                break;
            }
        }

        if (start_idx < 0.0 || fall_idx < 0.0 || next_rise_idx < 0.0) {
            return std::nullopt;
        }

        PulseMeasurements m{};
        m.positive_width_sec = static_cast<float>((fall_idx - start_idx) * dt);
        m.negative_width_sec = static_cast<float>((next_rise_idx - fall_idx) * dt);
        m.period_sec = m.positive_width_sec + m.negative_width_sec;
        if (m.period_sec > 0.0F) {
            m.duty_cycle_percent =
                (m.positive_width_sec / m.period_sec) * 100.0F;
        }

        return m;
    }

    // Localizador de disparo por software (SoftTrigger)
    static std::optional<size_t> find_trigger_point(
        std::span<const float> samples,
        core::TriggerSlope slope,
        float level_volts
    ) {
        if (samples.size() < 2 || !std::isfinite(level_volts)) {
            return std::nullopt;
        }

        for (size_t i = 1; i < samples.size(); ++i) {
            if (!std::isfinite(samples[i - 1]) || !std::isfinite(samples[i])) {
                continue;
            }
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
        if (input.empty() || target_points == 0) {
            return {};
        }
        if (input.size() <= target_points) {
            return std::vector<float>(input.begin(), input.end());
        }

        std::vector<float> output;
        output.reserve(target_points);

        double step = static_cast<double>(input.size()) / static_cast<double>(target_points);
        for (size_t i = 0; i < target_points; ++i) {
            size_t start = static_cast<size_t>(i * step);
            size_t end = std::min(static_cast<size_t>((i + 1) * step), input.size());
            if (start >= end) {
                start = end - 1;
            }

            double sum = 0.0;
            for (size_t j = start; j < end; ++j) {
                if (!std::isfinite(input[j])) {
                    sum = std::numeric_limits<double>::quiet_NaN();
                    break;
                }
                sum += input[j];
            }
            output.push_back(static_cast<float>(sum / static_cast<double>(end - start)));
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

            if (i == target_points - 1) {
                output.push_back(input.back());
            } else if (frac == 0.0) {
                output.push_back(input[idx]);
            } else if (!std::isfinite(input[idx]) || !std::isfinite(input[idx + 1])) {
                output.push_back(std::numeric_limits<float>::quiet_NaN());
            } else {
                float val = static_cast<float>((1.0 - frac) * input[idx] + frac * input[idx + 1]);
                output.push_back(val);
            }
        }

        return output;
    }

    static std::vector<float> interpolate_linear_2x(std::span<const float> input) {
        if (input.empty()) {
            return {};
        }
        if (input.size() == 1) {
            return {input[0]};
        }
        return interpolate_linear(input, input.size() * 2 - 1);
    }
};

} // namespace hantek::dsp

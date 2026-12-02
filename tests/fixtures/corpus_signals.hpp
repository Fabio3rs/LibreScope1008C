#pragma once

#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <cstdint>
#include <span>

namespace hantek::test {

struct AnalyticalSignal {
    std::string name;
    std::vector<float> volts;
    std::vector<int16_t> raw_adc;
    double sample_rate_hz;
    
    // Valores analíticos teóricos esperados
    double expected_vpp;
    double expected_vmax;
    double expected_vmin;
    double expected_vmean;
    double expected_vrms;
    double expected_freq_hz;
    double expected_duty_cycle_percent;
};

class SignalCorpusGenerator {
public:
    // 1. Sinal DC constante (ex: +2.5V)
    static AnalyticalSignal generate_dc(float voltage, size_t num_points = 1000, double fs = 100000.0) {
        AnalyticalSignal sig;
        sig.name = "DC_" + std::to_string(voltage) + "V";
        sig.sample_rate_hz = fs;
        sig.volts.assign(num_points, voltage);
        sig.raw_adc.resize(num_points);
        for (size_t i = 0; i < num_points; ++i) {
            sig.raw_adc[i] = static_cast<int16_t>(
                std::clamp((voltage / 20.0F) * 2047.0F, -2048.0F, 2047.0F));
        }
        sig.expected_vpp = 0.0;
        sig.expected_vmax = voltage;
        sig.expected_vmin = voltage;
        sig.expected_vmean = voltage;
        sig.expected_vrms = std::abs(voltage);
        sig.expected_freq_hz = 0.0;
        sig.expected_duty_cycle_percent = 0.0;
        return sig;
    }

    // 2. Senoide analítica coerente
    static AnalyticalSignal generate_sine(double freq, double amplitude_v, double offset_v = 0.0,
                                         size_t num_points = 2000, double fs = 100000.0) {
        AnalyticalSignal sig;
        sig.name = "SINE_" + std::to_string(static_cast<int>(freq)) + "Hz";
        sig.sample_rate_hz = fs;
        sig.volts.resize(num_points);
        sig.raw_adc.resize(num_points);
        for (size_t i = 0; i < num_points; ++i) {
            double t = static_cast<double>(i) / fs;
            double v = offset_v + amplitude_v * std::sin(2.0 * std::numbers::pi * freq * t);
            sig.volts[i] = static_cast<float>(v);
            sig.raw_adc[i] = static_cast<int16_t>(std::clamp((v / 20.0) * 2047.0, -2048.0, 2047.0));
        }
        sig.expected_vpp = 2.0 * amplitude_v;
        sig.expected_vmax = offset_v + amplitude_v;
        sig.expected_vmin = offset_v - amplitude_v;
        sig.expected_vmean = offset_v;
        sig.expected_vrms = std::sqrt(offset_v * offset_v + (amplitude_v * amplitude_v) / 2.0);
        sig.expected_freq_hz = freq;
        sig.expected_duty_cycle_percent = 50.0;
        return sig;
    }

    // 3. Rampa linear monotônica crescente
    static AnalyticalSignal generate_ramp_increasing(float v_start, float v_end, size_t num_points = 1000, double fs = 100000.0) {
        AnalyticalSignal sig;
        sig.name = "RAMP_INC";
        sig.sample_rate_hz = fs;
        sig.volts.resize(num_points);
        sig.raw_adc.resize(num_points);
        float step = (v_end - v_start) / static_cast<float>(num_points - 1);
        for (size_t i = 0; i < num_points; ++i) {
            float v = v_start + step * static_cast<float>(i);
            sig.volts[i] = v;
            sig.raw_adc[i] = static_cast<int16_t>(
                std::clamp((v / 20.0F) * 2047.0F, -2048.0F, 2047.0F));
        }
        sig.expected_vpp = v_end - v_start;
        sig.expected_vmax = v_end;
        sig.expected_vmin = v_start;
        sig.expected_vmean = (v_start + v_end) / 2.0;
        sig.expected_vrms = std::sqrt((v_start * v_start + v_start * v_end + v_end * v_end) / 3.0);
        sig.expected_freq_hz = 0.0;
        sig.expected_duty_cycle_percent = 0.0;
        return sig;
    }

    // 4. Rampa linear monotônica decrescente
    static AnalyticalSignal generate_ramp_decreasing(float v_start, float v_end, size_t num_points = 1000, double fs = 100000.0) {
        AnalyticalSignal sig;
        sig.name = "RAMP_DEC";
        sig.sample_rate_hz = fs;
        sig.volts.resize(num_points);
        sig.raw_adc.resize(num_points);
        float step = (v_end - v_start) / static_cast<float>(num_points - 1);
        for (size_t i = 0; i < num_points; ++i) {
            float v = v_start + step * static_cast<float>(i);
            sig.volts[i] = v;
            sig.raw_adc[i] = static_cast<int16_t>(
                std::clamp((v / 20.0F) * 2047.0F, -2048.0F, 2047.0F));
        }
        sig.expected_vpp = v_start - v_end;
        sig.expected_vmax = v_start;
        sig.expected_vmin = v_end;
        sig.expected_vmean = (v_start + v_end) / 2.0;
        sig.expected_vrms = std::sqrt((v_start * v_start + v_start * v_end + v_end * v_end) / 3.0);
        sig.expected_freq_hz = 0.0;
        sig.expected_duty_cycle_percent = 0.0;
        return sig;
    }

    // 5. Trem de pulsos com Duty Cycle controlado
    static AnalyticalSignal generate_pulse(double freq, double v_high, double v_low, double duty_percent,
                                          size_t num_cycles = 5, double fs = 100000.0) {
        AnalyticalSignal sig;
        sig.name = "PULSE_" + std::to_string(static_cast<int>(duty_percent)) + "PCT";
        sig.sample_rate_hz = fs;
        size_t samples_per_cycle = static_cast<size_t>(fs / freq);
        size_t high_samples = static_cast<size_t>((samples_per_cycle * duty_percent) / 100.0);
        size_t num_points = num_cycles * samples_per_cycle;
        sig.volts.reserve(num_points);
        sig.raw_adc.reserve(num_points);
        for (size_t c = 0; c < num_cycles; ++c) {
            for (size_t i = 0; i < samples_per_cycle; ++i) {
                float v = (i < high_samples) ? static_cast<float>(v_high) : static_cast<float>(v_low);
                sig.volts.push_back(v);
                sig.raw_adc.push_back(static_cast<int16_t>(
                    std::clamp((v / 20.0F) * 2047.0F, -2048.0F, 2047.0F)));
            }
        }
        sig.expected_vpp = v_high - v_low;
        sig.expected_vmax = v_high;
        sig.expected_vmin = v_low;
        double d = duty_percent / 100.0;
        sig.expected_vmean = d * v_high + (1.0 - d) * v_low;
        sig.expected_vrms = std::sqrt(d * v_high * v_high + (1.0 - d) * v_low * v_low);
        sig.expected_freq_hz = freq;
        sig.expected_duty_cycle_percent = duty_percent;
        return sig;
    }

    // 6. Sinal com clipping (saturação nos limites)
    static AnalyticalSignal generate_clipped_sine(double freq, double nominal_amplitude_v, double clip_limit_v,
                                                 size_t num_points = 2000, double fs = 100000.0) {
        AnalyticalSignal sig;
        sig.name = "CLIPPED_SINE";
        sig.sample_rate_hz = fs;
        sig.volts.resize(num_points);
        sig.raw_adc.resize(num_points);
        for (size_t i = 0; i < num_points; ++i) {
            double t = static_cast<double>(i) / fs;
            double v = nominal_amplitude_v * std::sin(2.0 * std::numbers::pi * freq * t);
            v = std::clamp(v, -clip_limit_v, clip_limit_v);
            sig.volts[i] = static_cast<float>(v);
            sig.raw_adc[i] = static_cast<int16_t>(std::clamp((v / 20.0) * 2047.0, -2048.0, 2047.0));
        }
        sig.expected_vpp = 2.0 * clip_limit_v;
        sig.expected_vmax = clip_limit_v;
        sig.expected_vmin = -clip_limit_v;
        sig.expected_vmean = 0.0;
        sig.expected_vrms = 0.0; // Não-senoidal puro
        sig.expected_freq_hz = freq;
        sig.expected_duty_cycle_percent = 50.0;
        return sig;
    }

    // 7. Conjunto de poucos pontos (< 5 pontos)
    static AnalyticalSignal generate_few_points() {
        AnalyticalSignal sig;
        sig.name = "FEW_POINTS";
        sig.sample_rate_hz = 10000.0;
        sig.volts = {1.0F, 3.0F, 2.0F};
        sig.raw_adc = {100, 300, 200};
        sig.expected_vpp = 2.0;
        sig.expected_vmax = 3.0;
        sig.expected_vmin = 1.0;
        sig.expected_vmean = 2.0;
        sig.expected_vrms = std::sqrt((1.0 + 9.0 + 4.0) / 3.0);
        sig.expected_freq_hz = 0.0; // Insuficiente para frequência
        sig.expected_duty_cycle_percent = 0.0;
        return sig;
    }
};

} // namespace hantek::test

#include "hantek/automotive/ignition_analyzer.hpp"
#include "hantek/core/samples.hpp"
#include <cmath>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <vector>

namespace hantek::automotive {

SecondaryIgnitionResult IgnitionAnalyzer::analyze_secondary(
    std::span<const float> voltage_samples,
    double dt
) {
    SecondaryIgnitionResult result;
    const size_t count = voltage_samples.size();
    constexpr int MIN_SECONDARY_SAMPLES = 100;
    if (count < MIN_SECONDARY_SAMPLES || !std::isfinite(dt) || dt <= 0.0) {
        return result;
    }

    // Passo 1: Localizar o pico máximo e o vale mínimo no domínio físico de Volts
    // Suporte a bobinas waste-spark (centelha perdida com polaridades alternadas)
    size_t idx_max = 0;
    size_t idx_min = 0;
    float val_max = voltage_samples[0];
    float val_min = voltage_samples[0];

    for (size_t i = 1; i < count; ++i) {
        float v = voltage_samples[i];
        if (v > val_max) {
            val_max = v;
            idx_max = i;
        } else if (v < val_min) {
            val_min = v;
            idx_min = i;
        }
    }

    // Se a amplitude negativa for maior que a positiva (pulso invertido), inverte os índices
    size_t idx_peak = idx_max;
    size_t idx_base = idx_min;
    float p_val = val_max;
    float b_val = val_min;

    if (std::abs(val_min) > std::abs(val_max)) {
        idx_peak = idx_min;
        idx_base = idx_max;
        p_val = val_min;
        b_val = val_max;
    }

    const double peak_diff = static_cast<double>(std::abs(p_val - b_val));
    result.fire_peak_voltage = peak_diff;

    // Tempo de subida da centelha (spark duration / rise phase)
    if (idx_base < idx_peak) {
        result.spark_duration_seconds = static_cast<double>(idx_peak - idx_base) * dt;
    } else {
        result.spark_duration_seconds = 0.0;
        idx_base = idx_peak;
    }

    // Passo 2: Saltar o trecho inicial a partir do índice de referência da queima.
    constexpr int BURN_SCAN_START_OFFSET_SAMPLES = 50;
    size_t scan_start = idx_base + BURN_SCAN_START_OFFSET_SAMPLES;
    size_t idx_end_burn = idx_base;

    if (scan_start < count) {
        float max_osc = 0.0F;
        for (size_t i = scan_start; i < count; ++i) {
            float abs_v = std::abs(voltage_samples[i]);
            if (abs_v > max_osc) {
                max_osc = abs_v;
                idx_end_burn = i;
            }
        }
        if (idx_base < idx_end_burn) {
            result.burn_time_seconds = static_cast<double>(idx_end_burn - idx_base) * dt;
        }
    }

    // Passo 3: Média da linha de queima entre idx_base + 1 e idx_end_burn
    if (idx_base < idx_end_burn) {
        double sum = 0.0;
        size_t n_burn = idx_end_burn - idx_base;
        for (size_t i = idx_base + 1; i <= idx_end_burn; ++i) {
            sum += static_cast<double>(std::abs(voltage_samples[i]));
        }
        result.burn_voltage = sum / static_cast<double>(n_burn);
    } else {
        result.burn_voltage = 0.0;
    }

    // Validação física: pico significativo (> 0.1 V) e tempo de queima detectado
    constexpr double MIN_FIRE_PEAK_V = 0.1;
    result.valid = (result.fire_peak_voltage > MIN_FIRE_PEAK_V && result.burn_time_seconds > 0.0);
    return result;
}

SecondaryIgnitionResult IgnitionAnalyzer::analyze_secondary(
    std::span<const float> voltage_samples,
    double dt,
    double /*volt_div*/
) {
    return analyze_secondary(voltage_samples, dt);
}

SecondaryIgnitionResult IgnitionAnalyzer::analyze_secondary(
    std::span<const int16_t> samples,
    double dt,
    double volt_div
) {
    if (samples.empty() || volt_div <= 0.0) {
        return SecondaryIgnitionResult{};
    }

    std::vector<float> volts;
    volts.reserve(samples.size());
    constexpr double LEGACY_VERTICAL_SPAN_DIVISIONS = 8.0;
    constexpr double MAX_ADC_CODE = static_cast<double>(core::MAX_RAW_ADC_CODE);
    const double scale = (volt_div * LEGACY_VERTICAL_SPAN_DIVISIONS) / MAX_ADC_CODE;
    for (int16_t s : samples) {
        volts.push_back(static_cast<float>(static_cast<double>(s) * scale));
    }
    auto res = analyze_secondary(volts, dt);
    res.peak_adc_counts = static_cast<int16_t>(std::clamp(res.fire_peak_voltage / scale, 0.0, MAX_ADC_CODE));
    res.burn_adc_counts = static_cast<int16_t>(std::clamp(res.burn_voltage / scale, 0.0, MAX_ADC_CODE));
    return res;
}

std::string SecondaryIgnitionResult::format_diagnosis(int channel_number) const {
    constexpr double MILLISECONDS_PER_SECOND = 1000.0;
    std::ostringstream ss;
    ss << "CH" << channel_number << " Automotive: FIRE=";
    if (!valid || fire_peak_voltage <= 0.0) {
        ss << "******";
    } else {
        ss << std::fixed << std::setprecision(2) << fire_peak_voltage << "V";
    }

    ss << ", BURN VOLT=";
    if (!valid || burn_voltage <= 0.0) {
        ss << "******";
    } else {
        ss << std::fixed << std::setprecision(2) << burn_voltage << "V";
    }

    ss << ", BURN TIME=";
    if (!valid || burn_time_seconds <= 0.0) {
        ss << "******";
    } else {
        ss << std::fixed << std::setprecision(3) << (burn_time_seconds * MILLISECONDS_PER_SECOND) << "ms";
    }

    ss << ", DUR=";
    if (!valid || spark_duration_seconds <= 0.0) {
        ss << "******";
    } else {
        ss << std::fixed << std::setprecision(3) << (spark_duration_seconds * MILLISECONDS_PER_SECOND) << "ms";
    }

    return ss.str();
}

} // namespace hantek::automotive

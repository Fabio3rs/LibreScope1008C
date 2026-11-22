#include "hantek/automotive/ignition_analyzer.hpp"
#include <cmath>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <vector>

namespace hantek::automotive {

SecondaryIgnitionResult IgnitionAnalyzer::analyze_secondary(
    std::span<const int16_t> samples,
    double dt,
    double volt_div
) {
    SecondaryIgnitionResult result;
    const size_t count = samples.size();
    if (count < 100 || dt <= 0.0) {
        return result;
    }

    // Passo 1: Localizar o pico positivo máximo e o vale negativo mínimo
    // Suporte a bobinas de centelha perdida (waste-spark) onde cilindros pares/ímpares têm polaridades opostas
    size_t idx_max = 0;
    size_t idx_min = 0;
    int16_t val_max = -4095;
    int16_t val_min = 4095;

    for (size_t i = 0; i < count; ++i) {
        int16_t s = samples[i];
        if (s > val_max) {
            val_max = s;
            idx_max = i;
        } else if (s < val_min) {
            val_min = s;
            idx_min = i;
        }
    }

    // Se a amplitude negativa for maior que a positiva (pulso invertido), inverte os índices
    size_t idx_peak = idx_max;
    size_t idx_base = idx_min;
    int16_t p_val = val_max;
    int16_t b_val = val_min;

    if (std::abs(val_min) > std::abs(val_max)) {
        idx_peak = idx_min;
        idx_base = idx_max;
        p_val = val_min;
        b_val = val_max;
    }

    int16_t peak_diff = static_cast<int16_t>(std::abs(p_val - b_val));
    result.peak_adc_counts = peak_diff;

    // Tempo de subida da centelha (spark duration / rise phase)
    if (idx_base < idx_peak) {
        result.spark_duration_seconds = static_cast<double>(idx_peak - idx_base) * dt;
    } else {
        result.spark_duration_seconds = 0.0;
        idx_base = idx_peak;
    }

    // Passo 2: Avançar 50 amostras (0x32) após o pico de disparo para entrar na linha de queima
    size_t scan_start = idx_base + 50;
    size_t idx_end_burn = idx_base;

    if (scan_start < count) {
        int16_t max_osc = 0;
        for (size_t i = scan_start; i < count; ++i) {
            int16_t abs_s = static_cast<int16_t>(std::abs(samples[i]));
            if (abs_s > max_osc) {
                max_osc = abs_s;
                idx_end_burn = i;
            }
        }
        if (idx_base < idx_end_burn) {
            result.burn_time_seconds = static_cast<double>(idx_end_burn - idx_base) * dt;
        }
    }

    // Passo 3: Média da linha de queima entre idx_base + 1 e idx_end_burn
    if (idx_base < idx_end_burn) {
        int64_t sum = 0;
        size_t n_burn = idx_end_burn - idx_base;
        for (size_t i = idx_base + 1; i <= idx_end_burn; ++i) {
            sum += samples[i];
        }
        result.burn_adc_counts = static_cast<int16_t>(sum / static_cast<int64_t>(n_burn));
    } else {
        result.burn_adc_counts = 0;
    }

    // Passo 4: Conversão para unidades de engenharia usando a fórmula do Scope.exe (0x00401360):
    // V = (adc_counts * volt_div * 8.0) / 4095.0
    result.fire_peak_voltage = (static_cast<double>(result.peak_adc_counts) * volt_div * 8.0) / 4095.0;
    result.burn_voltage = (static_cast<double>(std::abs(result.burn_adc_counts)) * volt_div * 8.0) / 4095.0;

    result.valid = (result.peak_adc_counts > 50 && result.burn_time_seconds > 0.0);
    return result;
}

SecondaryIgnitionResult IgnitionAnalyzer::analyze_secondary(
    std::span<const float> voltage_samples,
    double dt,
    double volt_div
) {
    if (voltage_samples.empty() || volt_div <= 0.0) {
        return SecondaryIgnitionResult{};
    }

    std::vector<int16_t> adc_samples;
    adc_samples.reserve(voltage_samples.size());
    const double scale = 4095.0 / (volt_div * 8.0);

    for (float v : voltage_samples) {
        double counts = std::round(static_cast<double>(v) * scale);
        counts = std::clamp(counts, -4095.0, 4095.0);
        adc_samples.push_back(static_cast<int16_t>(counts));
    }

    return analyze_secondary(adc_samples, dt, volt_div);
}

std::string SecondaryIgnitionResult::format_diagnosis(int channel_number) const {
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
        ss << std::fixed << std::setprecision(3) << (burn_time_seconds * 1000.0) << "ms";
    }

    ss << ", DUR=";
    if (!valid || spark_duration_seconds <= 0.0) {
        ss << "******";
    } else {
        ss << std::fixed << std::setprecision(3) << (spark_duration_seconds * 1000.0) << "ms";
    }

    return ss.str();
}

} // namespace hantek::automotive

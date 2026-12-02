#include "hantek/automotive/automotive_analyzer.hpp"
#include <cmath>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <numeric>

namespace hantek::automotive {

std::string IgnitionDiagnostic::format_report(int channel_idx) const {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "CH" << (channel_idx + 1) << " Ignição: ";
    if (!valid) {
        ss << "Inválido (" << quality_assessment << ")";
        return ss.str();
    }
    ss << "DISPARO=" << fire_peak_voltage << " " << unit
       << ", QUEIMA=" << burn_voltage << " " << unit
       << ", TEMPO=" << burn_time_ms << " ms"
       << ", OSCILAÇÕES=" << coil_oscillations;
    if (dwell_time_ms > 0.0) {
        ss << ", DWELL=" << dwell_time_ms << " ms";
    }
    if (estimated_rpm > 0.0) {
        ss << ", RPM=" << std::setprecision(0) << estimated_rpm;
    }
    ss << " [" << quality_assessment << "]";
    return ss.str();
}

std::string CrankshaftDiagnostic::format_report(int channel_idx) const {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(1);
    ss << "CH" << (channel_idx + 1) << " CKP (" << sensor_type << "): ";
    if (!valid) {
        ss << "Inválido (" << quality_assessment << ")";
        return ss.str();
    }
    ss << "PADRÃO=" << detected_pattern
       << ", RPM=" << std::setprecision(0) << engine_rpm
       << ", VPP=" << std::setprecision(2) << vpp_volts << " V"
       << " [" << quality_assessment << "]";
    return ss.str();
}

std::string CkpCmpCorrelation::format_report() const {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(1);
    ss << "Sincronismo CKP(CH" << (ckp_channel + 1) << ") x CMP(CH" << (cmp_channel + 1) << "): ";
    if (!valid) {
        ss << "Inválido (" << diagnostic_summary << ")";
        return ss.str();
    }
    ss << "DEFASAGEM=" << phase_offset_deg << "° (" << tooth_offset << " dentes)"
       << ", RPM=" << std::setprecision(0) << engine_rpm
       << " [" << diagnostic_summary << "]";
    return ss.str();
}

std::string InjectorDiagnostic::format_report(int channel_idx) const {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "CH" << (channel_idx + 1) << " Injetor: ";
    if (!valid) {
        ss << "Inválido (" << quality_assessment << ")";
        return ss.str();
    }
    ss << "TEMPO INJEÇÃO=" << injection_time_ms << " ms"
       << ", PICO CORTE=" << flyback_voltage_v << " V"
       << ", TENSÃO BATERIA=" << supply_voltage_v << " V";
    if (peak_current_a > 0.0) {
        ss << ", CORRENTE PICO=" << peak_current_a << " A";
    }
    ss << " [" << quality_assessment << "]";
    return ss.str();
}

IgnitionDiagnostic AutomotiveAnalyzer::analyze_ignition(
    std::span<const float> samples,
    double sample_rate_hz,
    core::PhysicalUnit unit,
    IgnitionPolarity polarity)
{
    IgnitionDiagnostic diag;
    diag.unit = (unit == core::PhysicalUnit::Kilovolts) ? "kV" : "V";

    const size_t n = samples.size();
    if (n < 60 || sample_rate_hz <= 0.0) {
        diag.quality_assessment = "Buffer de amostras insuficiente";
        return diag;
    }

    const double dt = 1.0 / sample_rate_hz;

    // Determinar extremos e polaridade
    float v_max = samples[0];
    float v_min = samples[0];
    size_t idx_max = 0;
    size_t idx_min = 0;

    int clip_count_max = 0;
    int clip_count_min = 0;
    for (size_t i = 0; i < n; ++i) {
        if (samples[i] > v_max) { v_max = samples[i]; idx_max = i; }
        if (samples[i] < v_min) { v_min = samples[i]; idx_min = i; }
    }
    for (size_t i = 0; i < n; ++i) {
        if (std::abs(samples[i] - v_max) < 1e-4F) {
            ++clip_count_max;
        }
        if (std::abs(samples[i] - v_min) < 1e-4F) {
            ++clip_count_min;
        }
    }

    bool is_negative = false;
    if (polarity == IgnitionPolarity::Negative) {
        is_negative = true;
    } else if (polarity == IgnitionPolarity::Positive) {
        is_negative = false;
    } else { // Auto
        is_negative = (std::abs(v_min) > std::abs(v_max) * 1.2F);
    }
    diag.polarity = is_negative ? IgnitionPolarity::Negative : IgnitionPolarity::Positive;

    if ((is_negative ? clip_count_min : clip_count_max) > 15 &&
        (std::abs(is_negative ? v_min : v_max) > 18.0F)) {
        diag.quality_assessment = "Sinal com saturação (clipping) no pico de disparo - Atenuação recomendada";
    }

    // Normalizar vetor temporário considerando sinal da polaridade
    std::vector<float> work(n);
    for (size_t i = 0; i < n; ++i) {
        work[i] = is_negative ? -samples[i] : samples[i];
    }

    size_t idx_peak = is_negative ? idx_min : idx_max;
    float peak_val = work[idx_peak];

    // Localizar base / início do disparo (antes do pico)
    size_t idx_base = idx_peak;
    while (idx_base > 0 && work[idx_base] > work[idx_peak] * 0.2F) {
        --idx_base;
    }

    diag.fire_peak_voltage = std::abs(peak_val - work[idx_base]);

    // Dwell time: antes do disparo, a bobina é carregada
    if (idx_peak > 20) {
        size_t dwell_start = idx_peak;
        while (dwell_start > 5 &&
               std::abs(work[dwell_start - 1] - work[dwell_start]) < 0.5F) {
            --dwell_start;
        }
        if (dwell_start < idx_peak) {
            diag.dwell_time_ms = static_cast<double>(idx_peak - dwell_start) * dt * 1000.0;
        }
    }

    // Localizar patamar da linha de queima (burn line) após o pico
    size_t burn_start = idx_peak + 5;
    size_t burn_end = burn_start;

    if (burn_start < n) {
        // Encontrar patamar de queima (queda rápida após o pico e estabilização)
        float max_drop_search = peak_val * 0.4F;
        while (burn_start < n && work[burn_start] > max_drop_search) {
            ++burn_start;
        }

        // A linha de queima termina onde ocorrem as oscilações residuais da bobina
        burn_end = burn_start;
        float ref_burn = (burn_start < n) ? work[burn_start] : 0.0F;
        while (burn_end + 5 < n) {
            float diff = std::abs(work[burn_end] - ref_burn);
            // Quebra de patamar sinaliza fim da queima
            if (work[burn_end] < 0.0F ||
                diff > std::abs(ref_burn) * 1.5F + 0.5F) {
                break;
            }
            ++burn_end;
        }
    }

    if (burn_end > burn_start && burn_start < n) {
        diag.burn_time_ms = static_cast<double>(burn_end - burn_start) * dt * 1000.0;
        double sum_burn = 0.0;
        for (size_t i = burn_start; i <= burn_end; ++i) {
            sum_burn += static_cast<double>(work[i]);
        }
        diag.burn_voltage = sum_burn / static_cast<double>(burn_end - burn_start + 1);
    }

    // Contar oscilações residuais da bobina após burn_end
    int osc_count = 0;
    if (burn_end + 10 < n) {
        bool rising = false;
        for (size_t i = burn_end; i + 1 < std::min(n, burn_end + 200); ++i) {
            if (!rising && work[i + 1] > work[i] + 0.1F) {
                rising = true;
            } else if (rising && work[i + 1] < work[i] - 0.1F) {
                ++osc_count;
                rising = false;
            }
        }
    }
    diag.coil_oscillations = osc_count;

    // Procurar segundo pico de disparo para estimar RPM
    size_t second_peak = 0;
    float threshold = peak_val * 0.6F;
    for (size_t i = idx_peak + 50; i < n; ++i) {
        if (work[i] > threshold && (i + 1 == n || work[i] >= work[i + 1]) && work[i] >= work[i - 1]) {
            second_peak = i;
            break;
        }
    }
    if (second_peak > idx_peak) {
        double t_spark_sec = static_cast<double>(second_peak - idx_peak) * dt;
        if (t_spark_sec > 0.005) {
            diag.estimated_rpm = 120.0 / t_spark_sec;
        }
    }

    // Avaliação qualitativa do diagnóstico
    double min_peak = (unit == core::PhysicalUnit::Kilovolts) ? 0.2 : 20.0;
    if (diag.fire_peak_voltage < min_peak) {
        diag.valid = false;
        diag.quality_assessment = "Sem pico de disparo nítido";
    } else {
        diag.valid = true;
        if (diag.burn_time_ms > 0.0 && diag.burn_time_ms < 0.8) {
            diag.quality_assessment = "Tempo de queima curto (< 0.8 ms) - Mistura pobre ou folga excessiva de vela";
        } else if (diag.burn_time_ms > 2.5) {
            diag.quality_assessment = "Tempo de queima longo (> 2.5 ms) - Vela em curto ou mistura rica";
        } else if (diag.coil_oscillations < 2 && diag.burn_time_ms > 0.0) {
            diag.quality_assessment = "Poucas oscilações residuais (< 2) - Possível fuga no enrolamento da bobina";
        } else if (diag.quality_assessment.empty()) {
            diag.quality_assessment = "Centelha e queima estáveis";
        }
    }

    return diag;
}

CrankshaftDiagnostic AutomotiveAnalyzer::analyze_crankshaft(
    std::span<const float> samples,
    double sample_rate_hz)
{
    CrankshaftDiagnostic diag;
    const size_t n = samples.size();
    if (n < 200 || sample_rate_hz <= 0.0) {
        diag.quality_assessment = "Buffer de amostras insuficiente";
        return diag;
    }

    // Identificar tipo de sensor: Hall vs Indutivo
    float v_min = *std::min_element(samples.begin(), samples.end());
    float v_max = *std::max_element(samples.begin(), samples.end());
    diag.vpp_volts = v_max - v_min;

    if (v_min >= -0.5F && v_max >= 3.5F) {
        diag.sensor_type = "Hall (Digital)";
    } else {
        diag.sensor_type = "Indutivo (CA)";
    }

    if (diag.vpp_volts < 0.2F) {
        diag.quality_assessment = "Amplitude insuficiente ou sinal ausente";
        diag.valid = false;
        return diag;
    }

    int clipped_count = 0;
    for (float s : samples) {
        if (std::abs(s - v_max) < 1e-4F || std::abs(s - v_min) < 1e-4F) {
            ++clipped_count;
        }
    }
    if (clipped_count > 25 && (v_max > 18.0F || v_min < -18.0F)) {
        diag.quality_assessment = "Sinal com saturação (clipping) - Atenue o canal";
        diag.valid = false;
        return diag;
    }

    const float mid = (v_max + v_min) * 0.5F;
    const float hyst = diag.vpp_volts * 0.15F;

    // Detectar cruzamentos de limiar para medir dentes
    std::vector<size_t> tooth_edges;
    bool above = (samples[0] > mid);
    for (size_t i = 1; i < n; ++i) {
        if (!above && samples[i] > mid + hyst) {
            above = true;
            tooth_edges.push_back(i);
        } else if (above && samples[i] < mid - hyst) {
            above = false;
        }
    }

    if (tooth_edges.size() < 10) {
        diag.quality_assessment = "Número insuficiente de dentes detectados";
        return diag;
    }

    // Calcular períodos entre dentes consecutivos
    std::vector<double> intervals;
    intervals.reserve(tooth_edges.size() - 1);
    for (size_t i = 1; i < tooth_edges.size(); ++i) {
        intervals.push_back(static_cast<double>(tooth_edges[i] - tooth_edges[i - 1]));
    }

    // Calcular período mediano
    std::vector<double> sorted_intervals = intervals;
    std::sort(sorted_intervals.begin(), sorted_intervals.end());
    const double median_interval = sorted_intervals[sorted_intervals.size() / 2];

    if (median_interval <= 0.0) {
        diag.quality_assessment = "Período de dente inconsistente";
        return diag;
    }

    // Procurar a falha de dentes de sincronismo
    size_t missing_idx = 0;
    double max_ratio = 1.0;
    for (size_t i = 0; i < intervals.size(); ++i) {
        double ratio = intervals[i] / median_interval;
        if (ratio > max_ratio) {
            max_ratio = ratio;
            missing_idx = i;
        }
    }

    // Um dente ausente produz um intervalo de dois períodos. A margem
    // acomoda a quantização dos cruzamentos e pequenas variações de rotação.
    if (max_ratio >= 1.75) {
        diag.missing_tooth_detected = true;
        diag.missing_tooth_index = tooth_edges[missing_idx];
        diag.detected_pattern = (max_ratio >= 2.5) ? "60-2" : "36-1";

        // Estimar RPM
        const double teeth_per_rev = (diag.detected_pattern == "60-2") ? 60.0 : 36.0;
        const double tooth_period_sec = median_interval / sample_rate_hz;
        const double rev_period_sec = tooth_period_sec * teeth_per_rev;
        if (rev_period_sec > 0.0) {
            diag.engine_rpm = 60.0 / rev_period_sec;
        }

        diag.valid = (diag.engine_rpm > 50.0 && diag.engine_rpm < 12000.0);
        diag.quality_assessment = "Sincronismo identificado (" + diag.detected_pattern + ")";
    } else {
        diag.detected_pattern = "Regular (Sem falha)";
        diag.valid = false;
        diag.quality_assessment = "Falha de dentes de sincronismo não detectada";
    }

    return diag;
}

CkpCmpCorrelation AutomotiveAnalyzer::correlate_ckp_cmp(
    std::span<const float> ckp_samples,
    std::span<const float> cmp_samples,
    double sample_rate_hz,
    int ckp_channel,
    int cmp_channel)
{
    CkpCmpCorrelation corr;
    corr.ckp_channel = ckp_channel;
    corr.cmp_channel = cmp_channel;

    if (ckp_samples.size() != cmp_samples.size() || ckp_samples.size() < 200 || sample_rate_hz <= 0.0) {
        corr.diagnostic_summary = "Lotes de tamanhos divergentes ou insuficientes";
        return corr;
    }

    auto ckp_diag = analyze_crankshaft(ckp_samples, sample_rate_hz);
    if (!ckp_diag.valid || !ckp_diag.missing_tooth_detected) {
        corr.diagnostic_summary = "Não foi possível sincronizar no canal CKP";
        return corr;
    }

    corr.engine_rpm = ckp_diag.engine_rpm;

    // Detectar borda principal no sinal CMP (Hall ou indutivo)
    float cmp_min = *std::min_element(cmp_samples.begin(), cmp_samples.end());
    float cmp_max = *std::max_element(cmp_samples.begin(), cmp_samples.end());
    float cmp_mid = (cmp_min + cmp_max) * 0.5F;

    size_t cmp_edge_idx = 0;
    bool found_cmp = false;
    for (size_t i = 1; i < cmp_samples.size(); ++i) {
        if (cmp_samples[i - 1] < cmp_mid && cmp_samples[i] >= cmp_mid) {
            cmp_edge_idx = i;
            found_cmp = true;
            break;
        }
    }

    if (!found_cmp) {
        corr.diagnostic_summary = "Borda de fase não identificada no canal CMP";
        return corr;
    }

    // Calcular diferença de tempo e defasagem em graus de virabrequim
    double dt_sec = static_cast<double>(cmp_edge_idx > ckp_diag.missing_tooth_index ?
        (cmp_edge_idx - ckp_diag.missing_tooth_index) :
        (ckp_diag.missing_tooth_index - cmp_edge_idx)) / sample_rate_hz;

    const double rev_sec = 60.0 / std::max(corr.engine_rpm, 100.0);
    double deg = (dt_sec / rev_sec) * 360.0;
    while (deg > 720.0) {
        deg -= 720.0;
    }

    corr.phase_offset_deg = deg;
    corr.tooth_offset = static_cast<int>(std::round(deg / (360.0 / 60.0)));
    corr.valid = true;
    corr.in_tolerance = true;
    corr.diagnostic_summary = "Sincronismo angular coerente (" + std::to_string(static_cast<int>(deg)) + "°)";

    return corr;
}

InjectorDiagnostic AutomotiveAnalyzer::analyze_injector(
    std::span<const float> voltage_samples,
    double sample_rate_hz,
    std::span<const float> current_samples)
{
    InjectorDiagnostic diag;
    const size_t n = voltage_samples.size();
    if (n < 50 || sample_rate_hz <= 0.0) {
        diag.quality_assessment = "Buffer de amostras insuficiente";
        return diag;
    }

    const double dt_ms = (1.0 / sample_rate_hz) * 1000.0;

    // Calcular tensão de repouso / bateria média nos primeiros pontos
    size_t baseline_samples = std::min(n, size_t(30));
    double sum_base = 0.0;
    for (size_t i = 0; i < baseline_samples; ++i) {
        sum_base += voltage_samples[i];
    }
    diag.supply_voltage_v = sum_base / static_cast<double>(baseline_samples);

    // Encontrar queda de chaveamento para o terra (início de injeção)
    size_t idx_drop = 0;
    bool found_drop = false;
    for (size_t i = 0; i < n; ++i) {
        if (voltage_samples[i] < 3.0F) {
            idx_drop = i;
            found_drop = true;
            break;
        }
    }

    // Encontrar pico indutivo de corte (flyback spike)
    float max_spike = 0.0F;
    size_t idx_spike = 0;
    for (size_t i = idx_drop; i < n; ++i) {
        if (voltage_samples[i] > max_spike) {
            max_spike = voltage_samples[i];
            idx_spike = i;
        }
    }

    diag.flyback_voltage_v = max_spike;

    if (found_drop && idx_spike > idx_drop) {
        diag.injection_time_ms = static_cast<double>(idx_spike - idx_drop) * dt_ms;
        diag.valid = (diag.injection_time_ms > 0.5 && diag.injection_time_ms < 25.0 && diag.flyback_voltage_v > 20.0);

        // Estimar período e duty cycle se houver repetição de injeção
        size_t next_drop = 0;
        for (size_t i = idx_spike + 10; i < n; ++i) {
            if (voltage_samples[i] < 3.0F) {
                next_drop = i;
                break;
            }
        }
        if (next_drop > idx_drop) {
            double period_ms = static_cast<double>(next_drop - idx_drop) * dt_ms;
            if (period_ms > diag.injection_time_ms) {
                diag.duty_cycle_percent = (diag.injection_time_ms / period_ms) * 100.0;
            }
        }
    }

    // Analisar canal de corrente caso fornecido
    if (!current_samples.empty()) {
        float max_curr = 0.0F;
        for (float a : current_samples) {
            if (a > max_curr) {
                max_curr = a;
            }
        }
        diag.peak_current_a = max_curr;
    }

    if (diag.valid) {
        if (diag.flyback_voltage_v < 40.0) {
            diag.quality_assessment = "Pico de corte indutivo baixo (< 40V) - Possível desgaste da bobina";
        } else {
            diag.quality_assessment = "Injeção normal - Tempo e corte indutivo adequados";
        }
    } else {
        diag.quality_assessment = "Pulso de injeção não identificado";
    }

    return diag;
}

} // namespace hantek::automotive

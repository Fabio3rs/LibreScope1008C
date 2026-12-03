#include "hantek/automotive/automotive_analyzer.hpp"
#include <cmath>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <numeric>

namespace hantek::automotive {
namespace {

constexpr double MILLISECONDS_PER_SECOND = 1000.0;
constexpr double SECONDS_PER_MINUTE = 60.0;
constexpr int MIN_CKP_SAMPLES = 200;
constexpr double WHEEL_60_2_POSITIONS_PER_REV = 60.0;

} // namespace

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
    constexpr int MIN_IGNITION_SAMPLES = 60;
    constexpr float CLIP_SAMPLE_DISTANCE = 1e-4F;
    constexpr float NEGATIVE_PEAK_DOMINANCE_RATIO = 1.2F;
    constexpr int CLIP_COUNT_THRESHOLD = 15;
    constexpr float CLIP_PEAK_THRESHOLD = 18.0F;
    constexpr float FIRING_BASE_PEAK_FRACTION = 0.2F;

    IgnitionDiagnostic diag;
    diag.unit = (unit == core::PhysicalUnit::Kilovolts) ? "kV" : "V";

    const size_t n = samples.size();
    if (n < MIN_IGNITION_SAMPLES || sample_rate_hz <= 0.0) {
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
        if (std::abs(samples[i] - v_max) < CLIP_SAMPLE_DISTANCE) {
            ++clip_count_max;
        }
        if (std::abs(samples[i] - v_min) < CLIP_SAMPLE_DISTANCE) {
            ++clip_count_min;
        }
    }

    bool is_negative = false;
    if (polarity == IgnitionPolarity::Negative) {
        is_negative = true;
    } else if (polarity == IgnitionPolarity::Positive) {
        is_negative = false;
    } else { // Auto
        is_negative = (std::abs(v_min) > std::abs(v_max) * NEGATIVE_PEAK_DOMINANCE_RATIO);
    }
    diag.polarity = is_negative ? IgnitionPolarity::Negative : IgnitionPolarity::Positive;

    if ((is_negative ? clip_count_min : clip_count_max) > CLIP_COUNT_THRESHOLD &&
        (std::abs(is_negative ? v_min : v_max) > CLIP_PEAK_THRESHOLD)) {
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
    while (idx_base > 0 && work[idx_base] > work[idx_peak] * FIRING_BASE_PEAK_FRACTION) {
        --idx_base;
    }

    diag.fire_peak_voltage = std::abs(peak_val - work[idx_base]);

    // Dwell time: antes do disparo, a bobina é carregada
    constexpr int DWELL_MIN_PEAK_INDEX = 20;
    if (idx_peak > DWELL_MIN_PEAK_INDEX) {
        size_t dwell_start = idx_peak;
        constexpr int DWELL_SEARCH_FLOOR_INDEX = 5;
        constexpr float DWELL_MAX_STEP = 0.5F;
        while (dwell_start > DWELL_SEARCH_FLOOR_INDEX &&
               std::abs(work[dwell_start - 1] - work[dwell_start]) < DWELL_MAX_STEP) {
            --dwell_start;
        }
        if (dwell_start < idx_peak) {
            diag.dwell_time_ms = static_cast<double>(idx_peak - dwell_start) * dt * MILLISECONDS_PER_SECOND;
        }
    }

    // Localizar patamar da linha de queima (burn line) após o pico
    constexpr int POST_PEAK_SKIP_SAMPLES = 5;
    size_t burn_start = idx_peak + POST_PEAK_SKIP_SAMPLES;
    size_t burn_end = burn_start;

    if (burn_start < n) {
        // Encontrar patamar de queima (queda rápida após o pico e estabilização)
        constexpr float BURN_PLATEAU_PEAK_FRACTION = 0.4F;
        float max_drop_search = peak_val * BURN_PLATEAU_PEAK_FRACTION;
        while (burn_start < n && work[burn_start] > max_drop_search) {
            ++burn_start;
        }

        // A linha de queima termina onde ocorrem as oscilações residuais da bobina
        burn_end = burn_start;
        float ref_burn = (burn_start < n) ? work[burn_start] : 0.0F;
        constexpr int BURN_SEARCH_TAIL_SAMPLES = 5;
        constexpr float BURN_BREAK_RATIO = 1.5F;
        constexpr float BURN_BREAK_MARGIN = 0.5F;
        while (burn_end + BURN_SEARCH_TAIL_SAMPLES < n) {
            float diff = std::abs(work[burn_end] - ref_burn);
            // Quebra de patamar sinaliza fim da queima
            if (work[burn_end] < 0.0F ||
                diff > std::abs(ref_burn) * BURN_BREAK_RATIO + BURN_BREAK_MARGIN) {
                break;
            }
            ++burn_end;
        }
    }

    if (burn_end > burn_start && burn_start < n) {
        diag.burn_time_ms = static_cast<double>(burn_end - burn_start) * dt * MILLISECONDS_PER_SECOND;
        double sum_burn = 0.0;
        for (size_t i = burn_start; i <= burn_end; ++i) {
            sum_burn += static_cast<double>(work[i]);
        }
        diag.burn_voltage = sum_burn / static_cast<double>(burn_end - burn_start + 1);
    }

    // Contar oscilações residuais da bobina após burn_end
    int osc_count = 0;
    constexpr int MIN_OSCILLATION_TAIL_SAMPLES = 10;
    constexpr int OSCILLATION_SEARCH_SAMPLES = 200;
    constexpr float OSCILLATION_MIN_STEP = 0.1F;
    if (burn_end + MIN_OSCILLATION_TAIL_SAMPLES < n) {
        bool rising = false;
        for (size_t i = burn_end; i + 1 < std::min(n, burn_end + OSCILLATION_SEARCH_SAMPLES); ++i) {
            if (!rising && work[i + 1] > work[i] + OSCILLATION_MIN_STEP) {
                rising = true;
            } else if (rising && work[i + 1] < work[i] - OSCILLATION_MIN_STEP) {
                ++osc_count;
                rising = false;
            }
        }
    }
    diag.coil_oscillations = osc_count;

    // Procurar segundo pico de disparo para estimar RPM
    size_t second_peak = 0;
    constexpr float SECOND_SPARK_MIN_PEAK_FRACTION = 0.6F;
    constexpr int SECOND_SPARK_SKIP_SAMPLES = 50;
    float threshold = peak_val * SECOND_SPARK_MIN_PEAK_FRACTION;
    for (size_t i = idx_peak + SECOND_SPARK_SKIP_SAMPLES; i < n; ++i) {
        if (work[i] > threshold && (i + 1 == n || work[i] >= work[i + 1]) && work[i] >= work[i - 1]) {
            second_peak = i;
            break;
        }
    }
    if (second_peak > idx_peak) {
        double t_spark_sec = static_cast<double>(second_peak - idx_peak) * dt;
        constexpr double MIN_SPARK_PERIOD_S = 0.005;
        if (t_spark_sec > MIN_SPARK_PERIOD_S) {
            constexpr double CRANK_REVOLUTIONS_PER_SPARK = 2.0;
            diag.estimated_rpm = (CRANK_REVOLUTIONS_PER_SPARK * SECONDS_PER_MINUTE) / t_spark_sec;
        }
    }

    // Avaliação qualitativa do diagnóstico
    constexpr double MIN_FIRE_PEAK_KV = 0.2;
    constexpr double MIN_FIRE_PEAK_V = 20.0;
    double min_peak = (unit == core::PhysicalUnit::Kilovolts) ? MIN_FIRE_PEAK_KV : MIN_FIRE_PEAK_V;
    if (diag.fire_peak_voltage < min_peak) {
        diag.valid = false;
        diag.quality_assessment = "Sem pico de disparo nítido";
    } else {
        diag.valid = true;
        constexpr double SHORT_BURN_THRESHOLD_MS = 0.8;
        constexpr double LONG_BURN_THRESHOLD_MS = 2.5;
        if (diag.burn_time_ms > 0.0 && diag.burn_time_ms < SHORT_BURN_THRESHOLD_MS) {
            diag.quality_assessment = "Tempo de queima curto (< 0.8 ms) - Mistura pobre ou folga excessiva de vela";
        } else if (diag.burn_time_ms > LONG_BURN_THRESHOLD_MS) {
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
    if (n < MIN_CKP_SAMPLES || sample_rate_hz <= 0.0) {
        diag.quality_assessment = "Buffer de amostras insuficiente";
        return diag;
    }

    // Identificar tipo de sensor: Hall vs Indutivo
    float v_min = *std::ranges::min_element(samples);
    float v_max = *std::ranges::max_element(samples);
    diag.vpp_volts = v_max - v_min;

    constexpr float HALL_MIN_LOW_LEVEL_V = -0.5F;
    constexpr float HALL_MIN_HIGH_LEVEL_V = 3.5F;
    if (v_min >= HALL_MIN_LOW_LEVEL_V && v_max >= HALL_MIN_HIGH_LEVEL_V) {
        diag.sensor_type = "Hall (Digital)";
    } else {
        diag.sensor_type = "Indutivo (CA)";
    }

    constexpr float MIN_SIGNAL_VPP = 0.2F;
    if (diag.vpp_volts < MIN_SIGNAL_VPP) {
        diag.quality_assessment = "Amplitude insuficiente ou sinal ausente";
        diag.valid = false;
        return diag;
    }

    constexpr float EXTREMUM_TOLERANCE_V = 1e-4F;
    constexpr int MAX_REPEATED_EXTREMUM_SAMPLES = 25;
    constexpr float CLIPPING_LEVEL_V = 18.0F;
    int clipped_count = 0;
    for (float s : samples) {
        if (std::abs(s - v_max) < EXTREMUM_TOLERANCE_V || std::abs(s - v_min) < EXTREMUM_TOLERANCE_V) {
            ++clipped_count;
        }
    }
    if (clipped_count > MAX_REPEATED_EXTREMUM_SAMPLES &&
        (v_max > CLIPPING_LEVEL_V || v_min < -CLIPPING_LEVEL_V)) {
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

    constexpr int MIN_DETECTED_TOOTH_EDGES = 10;
    if (tooth_edges.size() < MIN_DETECTED_TOOTH_EDGES) {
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
    std::ranges::sort(sorted_intervals);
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
    constexpr double MISSING_TOOTH_MIN_PERIOD_RATIO = 1.75;
    constexpr double TWO_MISSING_TEETH_MIN_PERIOD_RATIO = 2.5;
    if (max_ratio >= MISSING_TOOTH_MIN_PERIOD_RATIO) {
        diag.missing_tooth_detected = true;
        diag.missing_tooth_index = tooth_edges[missing_idx];
        diag.detected_pattern = (max_ratio >= TWO_MISSING_TEETH_MIN_PERIOD_RATIO) ? "60-2" : "36-1";

        // Estimar RPM
        constexpr double WHEEL_36_1_POSITIONS_PER_REV = 36.0;
        const double teeth_per_rev = (diag.detected_pattern == "60-2")
            ? WHEEL_60_2_POSITIONS_PER_REV : WHEEL_36_1_POSITIONS_PER_REV;
        const double tooth_period_sec = median_interval / sample_rate_hz;
        const double rev_period_sec = tooth_period_sec * teeth_per_rev;
        if (rev_period_sec > 0.0) {
            diag.engine_rpm = SECONDS_PER_MINUTE / rev_period_sec;
        }

        constexpr double MIN_VALID_CKP_RPM = 50.0;
        constexpr double MAX_VALID_CKP_RPM = 12000.0;
        diag.valid = diag.engine_rpm > MIN_VALID_CKP_RPM && diag.engine_rpm < MAX_VALID_CKP_RPM;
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

    if (ckp_samples.size() != cmp_samples.size() || ckp_samples.size() < MIN_CKP_SAMPLES || sample_rate_hz <= 0.0) {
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
    float cmp_min = *std::ranges::min_element(cmp_samples);
    float cmp_max = *std::ranges::max_element(cmp_samples);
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

    constexpr double MIN_PHASE_CALCULATION_RPM = 100.0;
    constexpr double DEGREES_PER_REVOLUTION = 360.0;
    constexpr double DEGREES_PER_FOUR_STROKE_CYCLE = 720.0;
    const double rev_sec = SECONDS_PER_MINUTE / std::max(corr.engine_rpm, MIN_PHASE_CALCULATION_RPM);
    double deg = (dt_sec / rev_sec) * DEGREES_PER_REVOLUTION;
    while (deg > DEGREES_PER_FOUR_STROKE_CYCLE) {
        deg -= DEGREES_PER_FOUR_STROKE_CYCLE;
    }

    corr.phase_offset_deg = deg;
    // Report the phase offset in 60-2 tooth units even when CKP detects a 36-1 wheel.
    corr.tooth_offset = static_cast<int>(std::round(deg / (DEGREES_PER_REVOLUTION / WHEEL_60_2_POSITIONS_PER_REV)));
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
    constexpr int MIN_INJECTOR_SAMPLES = 50;
    constexpr size_t BASELINE_WINDOW_SAMPLES = 30;
    constexpr float SWITCH_ON_THRESHOLD_V = 3.0F;
    constexpr double MIN_INJECTION_TIME_MS = 0.5;
    constexpr double MAX_INJECTION_TIME_MS = 25.0;
    constexpr double MIN_FLYBACK_V = 20.0;
    constexpr int POST_FLYBACK_SKIP_SAMPLES = 10;
    constexpr double LOW_FLYBACK_THRESHOLD_V = 40.0;

    InjectorDiagnostic diag;
    const size_t n = voltage_samples.size();
    if (n < MIN_INJECTOR_SAMPLES || sample_rate_hz <= 0.0) {
        diag.quality_assessment = "Buffer de amostras insuficiente";
        return diag;
    }

    const double dt_ms = (1.0 / sample_rate_hz) * MILLISECONDS_PER_SECOND;

    // Calcular tensão de repouso / bateria média nos primeiros pontos
    size_t baseline_samples = std::min(n, BASELINE_WINDOW_SAMPLES);
    double sum_base = 0.0;
    for (size_t i = 0; i < baseline_samples; ++i) {
        sum_base += voltage_samples[i];
    }
    diag.supply_voltage_v = sum_base / static_cast<double>(baseline_samples);

    // Encontrar queda de chaveamento para o terra (início de injeção)
    size_t idx_drop = 0;
    bool found_drop = false;
    for (size_t i = 0; i < n; ++i) {
        if (voltage_samples[i] < SWITCH_ON_THRESHOLD_V) {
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
        diag.valid = diag.injection_time_ms > MIN_INJECTION_TIME_MS &&
                     diag.injection_time_ms < MAX_INJECTION_TIME_MS &&
                     diag.flyback_voltage_v > MIN_FLYBACK_V;

        // Estimar período e duty cycle se houver repetição de injeção
        size_t next_drop = 0;
        for (size_t i = idx_spike + POST_FLYBACK_SKIP_SAMPLES; i < n; ++i) {
            if (voltage_samples[i] < SWITCH_ON_THRESHOLD_V) {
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
        if (diag.flyback_voltage_v < LOW_FLYBACK_THRESHOLD_V) {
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

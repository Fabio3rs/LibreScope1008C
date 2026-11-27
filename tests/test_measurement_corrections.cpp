#include <iostream>
#include <vector>
#include <cmath>
#include <cassert>
#include <numbers>
#include "hantek/dsp/measurements.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;
using namespace hantek::dsp;
using namespace hantek::automotive;

namespace {

int total_tests = 0;
int passed_tests = 0;

void run_test(const char* name, void (*test_func)()) {
    ++total_tests;
    std::cout << "[RUN ] " << name << " ... ";
    try {
        test_func();
        std::cout << "OK\n";
        ++passed_tests;
    } catch (const std::exception& e) {
        std::cout << "FAILED: " << e.what() << "\n";
    } catch (...) {
        std::cout << "FAILED: unknown exception\n";
    }
}

#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            throw std::runtime_error(std::string("Assertion failed: ") + #cond + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

#define TEST_ASSERT_NEAR(a, b, eps) \
    do { \
        if (std::abs((a) - (b)) > (eps)) { \
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " - " + #b + "| <= " + #eps + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

void test_pre_meas_increasing_ramp_minimum_defect_fixed() {
    // Defeito G10 confirmado: na implementação original de MeasDll.dll, qualquer amostra
    // maior que top_peaks[4] entrava no ramo de pico e executava 'jmp', saltando completamente
    // a avaliação de vales. Em uma rampa crescente, top_troughs permanecia em 32767.
    const std::vector<int16_t> ramp = { 10, 20, 30, 40, 50, 60, 70, 80, 90, 100 };
    auto pt = SignalProcessor::pre_meas(ramp);

    // O mínimo absoluto deve ser exatamente 10 (não 32767!)
    TEST_ASSERT(pt.min_trough() == 10);
    // O máximo absoluto deve ser 100
    TEST_ASSERT(pt.max_peak() == 100);
    // Os 5 maiores picos em ordem decrescente: 100, 90, 80, 70, 60 -> trimmed peak = 60
    TEST_ASSERT(pt.trimmed_peak() == 60);
    // Os 5 menores vales em ordem crescente: 10, 20, 30, 40, 50 -> trimmed trough = 50
    TEST_ASSERT(pt.trimmed_trough() == 50);

    // Vpp calibrado deve ser positivo e proporcional a (100 - 10) = 90
    double vpp = SignalProcessor::calculate_calibrated_vpp(pt.max_peak(), pt.min_trough(), 1.0, 4095);
    TEST_ASSERT(vpp > 0.0);
    TEST_ASSERT_NEAR(vpp, (8.0 / 4095.0) * 90.0, 1e-4);
}

// Observed in the vendor MeasDll.dll (SHA-256 b082bf76...) with
// tools/vendor_meas_probe.cpp: when the global minimum is among the first
// five samples, it is stored in a maximum slot (initialised to -32767) and
// later overwritten, so the DLL reports min -500 instead of -2000.
void test_pre_meas_early_minimum() {
    std::vector<int16_t> samples = {-2000, 0, 0, 0, 0};
    for (int i = 0; i < 2000; ++i)
        samples.push_back(static_cast<int16_t>(std::lround(500 * std::sin(2 * std::numbers::pi * i / 100.0))));
    const auto pt = SignalProcessor::pre_meas(samples);
    TEST_ASSERT(pt.min_trough() == -2000);
    TEST_ASSERT(pt.max_peak() == 500);
}

// The vendor FindPeriod measures one period sampling every second point, so a
// 101-sample period reads 980.4 Hz (-1.0%) and a 37-sample period 2631.6 Hz
// (-2.6%). The LibreScope estimate must stay within 0.1%.
void test_frequency_non_integer_period() {
    constexpr double rate = 100'000.0;
    for (const double period : {101.0, 37.0, 100.5}) {
        std::vector<float> samples(4000);
        for (size_t i = 0; i < samples.size(); ++i)
            samples[i] = static_cast<float>(std::sin(2 * std::numbers::pi * static_cast<double>(i) / period));
        const auto st = SignalProcessor::calculate_all_measurements(samples, rate);
        const double expected = rate / period;
        TEST_ASSERT(st.freq_valid);
        TEST_ASSERT_NEAR(st.estimated_freq_hz, expected, expected * 1e-3);
    }
}

void test_pre_meas_decreasing_ramp() {
    const std::vector<int16_t> ramp = { 100, 90, 80, 70, 60, 50, 40, 30, 20, 10 };
    auto pt = SignalProcessor::pre_meas(ramp);

    TEST_ASSERT(pt.min_trough() == 10);
    TEST_ASSERT(pt.max_peak() == 100);
    TEST_ASSERT(pt.trimmed_peak() == 60);
    TEST_ASSERT(pt.trimmed_trough() == 50);
}

void test_pre_meas_constant_and_small_series() {
    // Série constante
    const std::vector<int16_t> constant_data = { 500, 500, 500, 500, 500, 500, 500 };
    auto pt_const = SignalProcessor::pre_meas(constant_data);
    TEST_ASSERT(pt_const.min_trough() == 500);
    TEST_ASSERT(pt_const.max_peak() == 500);
    TEST_ASSERT(pt_const.trimmed_peak() == 500);
    TEST_ASSERT(pt_const.trimmed_trough() == 500);

    // Série pequena com menos de 5 amostras (ex: 2 amostras)
    const std::vector<int16_t> small_data = { 120, 480 };
    auto pt_small = SignalProcessor::pre_meas(small_data);
    TEST_ASSERT(pt_small.min_trough() == 120);
    TEST_ASSERT(pt_small.max_peak() == 480);
    // Elementos adicionais devem ser preenchidos pelos extremos, sem sentinelas -32767 ou 32767
    TEST_ASSERT(pt_small.trimmed_peak() == 120 || pt_small.trimmed_peak() == 480);
    TEST_ASSERT(pt_small.trimmed_trough() == 120 || pt_small.trimmed_trough() == 480);

    // Série vazia
    const std::vector<int16_t> empty_data = {};
    auto pt_empty = SignalProcessor::pre_meas(empty_data);
    TEST_ASSERT(pt_empty.max_peak() == 0);
    TEST_ASSERT(pt_empty.min_trough() == 0);
}

void test_pre_meas_saturated_series() {
    // Saturação positiva do ADC (4095)
    std::vector<int16_t> sat_high(50, 4095);
    auto pt_high = SignalProcessor::pre_meas(sat_high);
    TEST_ASSERT(pt_high.max_peak() == 4095);
    TEST_ASSERT(pt_high.min_trough() == 4095);

    // Saturação negativa (-4095)
    std::vector<int16_t> sat_low(50, -4095);
    auto pt_low = SignalProcessor::pre_meas(sat_low);
    TEST_ASSERT(pt_low.max_peak() == -4095);
    TEST_ASSERT(pt_low.min_trough() == -4095);
}

void test_ignition_analysis_decoupled_from_volt_div() {
    // Cria sinal de ignição realista em Volts físicos (de 0 a 12 kV)
    std::vector<float> spark_waveform(600, 0.0f);
    size_t idx = 100;

    // Disparo (pico de ionização até 12 kV)
    for (size_t i = 0; i < 10; ++i) {
        spark_waveform[idx + i] = static_cast<float>(i) * 1200.0f;
    }
    idx += 10;
    // Ringing inicial pós-disparo
    for (size_t i = 0; i < 50; ++i) {
        float decay = std::exp(-static_cast<float>(i) * 0.1f);
        spark_waveform[idx + i] = 1500.0f + std::sin(static_cast<float>(i)) * 2500.0f * decay;
    }
    idx += 50;
    // Linha de queima estável (~1.8 kV durante 1.5 ms a 100 kSa/s = 150 amostras)
    for (size_t i = 0; i < 150; ++i) {
        spark_waveform[idx + i] = 1800.0f + (static_cast<float>(i) * 1.5f);
    }
    idx += 150;
    // Oscilação final da bobina
    for (size_t i = 0; i < 100; ++i) {
        float decay = std::exp(-static_cast<float>(i) * 0.05f);
        spark_waveform[idx + i] = std::sin(static_cast<float>(i) * 0.5f) * 2000.0f * decay;
    }

    const double dt = 1.0 / 100'000.0; // 100 kSa/s

    // G10: Analisa com o método decoupled direto
    auto res_pure = IgnitionAnalyzer::analyze_secondary(spark_waveform, dt);
    TEST_ASSERT(res_pure.valid);
    TEST_ASSERT(res_pure.fire_peak_voltage > 10'000.0);
    TEST_ASSERT(res_pure.burn_time_seconds > 0.001);

    // Agora analisa variando o volt_div visual da UI entre 0.5 V/div e 5000.0 V/div
    for (double test_volt_div : {0.5, 1.0, 5.0, 10.0, 100.0, 1000.0, 5000.0}) {
        auto res_div = IgnitionAnalyzer::analyze_secondary(spark_waveform, dt, test_volt_div);
        TEST_ASSERT(res_div.valid);
        // Os resultados físicos DEVEM SER 100% IDÊNTICOS independente do zoom visual da UI!
        TEST_ASSERT_NEAR(res_pure.fire_peak_voltage, res_div.fire_peak_voltage, 1e-4);
        TEST_ASSERT_NEAR(res_pure.burn_voltage, res_div.burn_voltage, 1e-4);
        TEST_ASSERT_NEAR(res_pure.burn_time_seconds, res_div.burn_time_seconds, 1e-6);
        TEST_ASSERT_NEAR(res_pure.spark_duration_seconds, res_div.spark_duration_seconds, 1e-6);
    }
}

void test_ignition_invalidation_when_signal_lost() {
    // Testa que o controlador invalida imediatamente o texto de diagnóstico
    // quando o sinal analógico cessa, em vez de reter o último diagnóstico obsoleto
    presentation::OscilloscopeController controller;

    // 1. Envia sinal de centelha válido
    std::vector<float> spark_waveform(600, 0.0f);
    size_t idx = 100;
    for (size_t i = 0; i < 10; ++i) spark_waveform[idx + i] = static_cast<float>(i) * 1200.0f;
    idx += 60;
    for (size_t i = 0; i < 150; ++i) spark_waveform[idx + i] = 1800.0f;
    idx += 150;
    for (size_t i = 0; i < 100; ++i) spark_waveform[idx + i] = std::sin(static_cast<float>(i)) * 2000.0f;

    controller.analyze_ignition(spark_waveform, 100'000.0);
    TEST_ASSERT(!controller.diagnostic_text().isEmpty());
    TEST_ASSERT(controller.diagnostic_text().contains("CH1 Automotive: FIRE="));

    // 2. Agora o sinal analógico desaparece (motor desligado, ponta desconectada = ruído 0V)
    std::vector<float> flat_noise(600, 0.01f);
    controller.analyze_ignition(flat_noise, 100'000.0);

    // G10: Diagnóstico DEVE SER INVALIDADO (limpo), sem reter a centelha anterior!
    TEST_ASSERT(controller.diagnostic_text().isEmpty());

    // 3. Taxa de amostragem desconhecida/inválida também deve invalidar imediatamente
    controller.analyze_ignition(spark_waveform, 0.0);
    TEST_ASSERT(controller.diagnostic_text().isEmpty());
}

void test_pre_meas_full_signed_range() {
    const auto lowest = std::numeric_limits<int16_t>::min();
    const auto highest = std::numeric_limits<int16_t>::max();
    const std::array<int16_t, 6> signal{lowest, highest, lowest, lowest, lowest, lowest};
    const auto extrema = SignalProcessor::pre_meas(signal);
    TEST_ASSERT((extrema.top_peaks == std::array<int16_t, 5>{highest, lowest, lowest, lowest, lowest}));
    TEST_ASSERT((extrema.top_troughs == std::array<int16_t, 5>{lowest, lowest, lowest, lowest, lowest}));
    const auto constant = SignalProcessor::pre_meas(std::span(signal).first(1));
    TEST_ASSERT(constant.max_peak() == lowest && constant.trimmed_peak() == lowest);
}

int main() {
    std::cout << "=== Hantek 1008C - Measurement Calculations & Ignition Corrections (G10) ===\n";

    run_test("PreMeas increasing ramp minimum bug reproduction & fix", test_pre_meas_increasing_ramp_minimum_defect_fixed);
    run_test("PreMeas minimum inside the first five samples", test_pre_meas_early_minimum);
    run_test("Frequency with non-integer sample period", test_frequency_non_integer_period);
    run_test("PreMeas decreasing ramp validation", test_pre_meas_decreasing_ramp);
    run_test("PreMeas constant and small series resilience", test_pre_meas_constant_and_small_series);
    run_test("PreMeas saturated series boundaries", test_pre_meas_saturated_series);
    run_test("PreMeas full signed range", test_pre_meas_full_signed_range);
    run_test("Ignition analysis decoupled from presentation V/div", test_ignition_analysis_decoupled_from_volt_div);
    run_test("Ignition diagnostic invalidation upon signal loss", test_ignition_invalidation_when_signal_lost);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All G10 calculation correction tests passed successfully!\n";
    return 0;
}

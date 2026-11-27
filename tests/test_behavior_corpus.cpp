#include <iostream>
#include <vector>
#include <cmath>
#include <cassert>
#include <fstream>
#include "fixtures/corpus_signals.hpp"
#include "fixtures/vendor_measurement_signals.hpp"
#include "hantek/dsp/measurements.hpp"
#include "hantek/core/samples.hpp"
#include "vendor/json11/json11.hpp"

using namespace hantek;
using namespace hantek::dsp;
using namespace hantek::test;

namespace {

int total_tests = 0;
int passed_tests = 0;

void run_test(const char* name, void (*test_func)()) {
    ++total_tests;
    std::cout << "[CORPUS] " << name << " ... ";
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
        if (!(std::abs((a) - (b)) <= (eps))) { \
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " (" + std::to_string(a) + ") - " + \
                                     #b + " (" + std::to_string(b) + ")| <= " + std::to_string(eps) + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

// 1. Caso CORP-DC-01: Sinal DC Puro (+2.5 V)
void test_corpus_dc() {
    auto sig = SignalCorpusGenerator::generate_dc(2.5f, 1000, 100000.0);
    
    // Análise estatística de lote
    core::SampleBatch batch{};
    batch.sample_rate_hz = sig.sample_rate_hz;
    batch.channels[0] = sig.volts;
    auto stats = batch.calculate_statistics(0);
    
    TEST_ASSERT(stats.valid);
    TEST_ASSERT_NEAR(stats.max_volts, sig.expected_vmax, 1e-4);
    TEST_ASSERT_NEAR(stats.min_volts, sig.expected_vmin, 1e-4);
    TEST_ASSERT_NEAR(stats.vpp_volts, sig.expected_vpp, 1e-4);
    TEST_ASSERT_NEAR(stats.rms_volts, sig.expected_vrms, 1e-3);
    TEST_ASSERT(stats.estimated_freq_hz == 0.0); // DC não deve reportar frequência espúria
    
    // Algoritmo PreMeas em ADC
    auto pt = SignalProcessor::pre_meas(sig.raw_adc);
    TEST_ASSERT_NEAR(pt.max_peak(), sig.raw_adc[0], 1);
    TEST_ASSERT_NEAR(pt.min_trough(), sig.raw_adc[0], 1);
}

// 2. Caso CORP-SINE-01: Senoide Analítica Coerente (1 kHz, 2.0 Vpp, 100 kSa/s)
void test_corpus_sine_coherent() {
    auto sig = SignalCorpusGenerator::generate_sine(1000.0, 1.0, 0.0, 2000, 100000.0);
    
    core::SampleBatch batch{};
    batch.sample_rate_hz = sig.sample_rate_hz;
    batch.channels[0] = sig.volts;
    auto stats = batch.calculate_statistics(0);
    
    TEST_ASSERT(stats.valid);
    TEST_ASSERT_NEAR(stats.max_volts, sig.expected_vmax, 0.02);
    TEST_ASSERT_NEAR(stats.min_volts, sig.expected_vmin, 0.02);
    TEST_ASSERT_NEAR(stats.vpp_volts, sig.expected_vpp, 0.04);
    TEST_ASSERT_NEAR(stats.rms_volts, sig.expected_vrms, 0.02);
    TEST_ASSERT_NEAR(stats.estimated_freq_hz, sig.expected_freq_hz, 2.0);
    
    // PreMeas em ADC
    auto pt = SignalProcessor::pre_meas(sig.raw_adc);
    int16_t expected_adc_peak = static_cast<int16_t>((1.0f / 20.0f) * 2047.0f);
    TEST_ASSERT_NEAR(pt.max_peak(), expected_adc_peak, 2);
    TEST_ASSERT_NEAR(pt.min_trough(), -expected_adc_peak, 2);
}

// 3. Caso CORP-RAMP-01: Rampa Crescente Monotônica (Extremos e Vpp)
void test_corpus_ramp_monotonic() {
    auto sig_inc = SignalCorpusGenerator::generate_ramp_increasing(-10.0f, 10.0f, 1000, 100000.0);
    
    core::SampleBatch batch_inc{};
    batch_inc.sample_rate_hz = sig_inc.sample_rate_hz;
    batch_inc.channels[0] = sig_inc.volts;
    auto stats_inc = batch_inc.calculate_statistics(0);
    
    TEST_ASSERT(stats_inc.valid);
    TEST_ASSERT_NEAR(stats_inc.min_volts, sig_inc.expected_vmin, 1e-3);
    TEST_ASSERT_NEAR(stats_inc.max_volts, sig_inc.expected_vmax, 1e-3);
    TEST_ASSERT_NEAR(stats_inc.vpp_volts, sig_inc.expected_vpp, 1e-3);
    TEST_ASSERT_NEAR(stats_inc.mean_volts, sig_inc.expected_vmean, 1e-2);
    TEST_ASSERT(stats_inc.estimated_freq_hz == 0.0);
    
    // Rampa decrescente
    auto sig_dec = SignalCorpusGenerator::generate_ramp_decreasing(10.0f, -10.0f, 1000, 100000.0);
    core::SampleBatch batch_dec{};
    batch_dec.sample_rate_hz = sig_dec.sample_rate_hz;
    batch_dec.channels[0] = sig_dec.volts;
    auto stats_dec = batch_dec.calculate_statistics(0);
    
    TEST_ASSERT(stats_dec.valid);
    TEST_ASSERT_NEAR(stats_dec.min_volts, sig_dec.expected_vmin, 1e-3);
    TEST_ASSERT_NEAR(stats_dec.max_volts, sig_dec.expected_vmax, 1e-3);
    TEST_ASSERT_NEAR(stats_dec.vpp_volts, sig_dec.expected_vpp, 1e-3);
}

// 4. Caso CORP-PULSE-01: Trem de Pulsos com Duty Cycle 20% e 80%
void test_corpus_pulse_duty_cycles() {
    // Duty cycle 20%
    auto sig20 = SignalCorpusGenerator::generate_pulse(1000.0, 5.0, 0.0, 20.0, 10, 100000.0);
    auto meas20 = SignalProcessor::measure_pulse(sig20.volts, sig20.sample_rate_hz);
    TEST_ASSERT(meas20.has_value());
    TEST_ASSERT_NEAR(meas20->duty_cycle_percent, 20.0f, 1.0f);
    TEST_ASSERT_NEAR(meas20->period_sec, 0.001f, 1e-5f);
    TEST_ASSERT_NEAR(meas20->positive_width_sec, 0.0002f, 1e-5f);
    TEST_ASSERT_NEAR(meas20->negative_width_sec, 0.0008f, 1e-5f);
    
    // Duty cycle 80%
    auto sig80 = SignalCorpusGenerator::generate_pulse(1000.0, 5.0, 0.0, 80.0, 10, 100000.0);
    auto meas80 = SignalProcessor::measure_pulse(sig80.volts, sig80.sample_rate_hz);
    TEST_ASSERT(meas80.has_value());
    TEST_ASSERT_NEAR(meas80->duty_cycle_percent, 80.0f, 1.0f);
    TEST_ASSERT_NEAR(meas80->positive_width_sec, 0.0008f, 1e-5f);
    TEST_ASSERT_NEAR(meas80->negative_width_sec, 0.0002f, 1e-5f);
}

// 5. Caso CORP-CLIP-01: Sinal Saturado / Clipping
void test_corpus_clipped_sine() {
    auto sig = SignalCorpusGenerator::generate_clipped_sine(1000.0, 5.0, 2.5, 2000, 100000.0);
    
    core::SampleBatch batch{};
    batch.sample_rate_hz = sig.sample_rate_hz;
    batch.channels[0] = sig.volts;
    auto stats = batch.calculate_statistics(0);
    
    TEST_ASSERT(stats.valid);
    TEST_ASSERT_NEAR(stats.max_volts, 2.5, 1e-3);
    TEST_ASSERT_NEAR(stats.min_volts, -2.5, 1e-3);
    TEST_ASSERT_NEAR(stats.vpp_volts, 5.0, 1e-3);
    TEST_ASSERT_NEAR(stats.estimated_freq_hz, 1000.0, 5.0);
}

// 6. Caso CORP-FEW-01: Conjunto Pequeno de Pontos e Ciclos Incompletos
void test_corpus_few_points_and_incomplete() {
    auto sig = SignalCorpusGenerator::generate_few_points();
    
    core::SampleBatch batch{};
    batch.sample_rate_hz = sig.sample_rate_hz;
    batch.channels[0] = sig.volts;
    auto stats = batch.calculate_statistics(0);
    
    TEST_ASSERT(stats.valid);
    TEST_ASSERT_NEAR(stats.max_volts, 3.0, 1e-4);
    TEST_ASSERT_NEAR(stats.min_volts, 1.0, 1e-4);
    TEST_ASSERT_NEAR(stats.vpp_volts, 2.0, 1e-4);
    TEST_ASSERT_NEAR(stats.mean_volts, 2.0, 1e-4);
    TEST_ASSERT(stats.estimated_freq_hz == 0.0); // Poucos pontos não podem inventar frequência!
    
    // Pulso não pode ser medido com menos de 10 amostras
    auto meas = SignalProcessor::measure_pulse(sig.volts, sig.sample_rate_hz);
    TEST_ASSERT(!meas.has_value());
}

void test_versioned_vendor_measurement_inputs() {
    std::ifstream corpus("docs/reverse-engineering/fixtures/vendor-meas-20261125.jsonl");
    TEST_ASSERT(corpus);
    for (const auto& input : vendor_measurements::cases()) {
        std::string line;
        TEST_ASSERT(std::getline(corpus, line));
        std::string error;
        const auto observed = json11::Json::parse(line, error);
        TEST_ASSERT(error.empty() && observed["case"].string_value() == input.name);
        TEST_ASSERT(observed["samples"].number_value() == input.data.size());
        std::vector<float> volts;
        volts.reserve(input.data.size());
        for (auto count : input.data) volts.push_back(count * 0.001f);
        const auto stats = SignalProcessor::calculate_all_measurements(volts, input.sample_rate_hz);
        const auto extrema = SignalProcessor::pre_meas(input.data);
        TEST_ASSERT(stats.valid);
        TEST_ASSERT(extrema.min_trough() == observed["expected_min"].number_value());
        TEST_ASSERT(extrema.max_peak() == observed["expected_max"].number_value());
        TEST_ASSERT_NEAR(stats.min_volts, input.expected_min * 0.001, 1e-6);
        TEST_ASSERT_NEAR(stats.max_volts, input.expected_max * 0.001, 1e-6);
        TEST_ASSERT_NEAR(stats.mean_volts, observed["expected_mean"].number_value() * 0.001, 1e-6);
        if (input.expected_frequency_hz > 0) {
            TEST_ASSERT(stats.freq_valid);
            TEST_ASSERT_NEAR(stats.estimated_freq_hz, input.expected_frequency_hz,
                             input.expected_frequency_hz * 0.001);
        } else {
            TEST_ASSERT(!stats.freq_valid);
        }
    }
    std::string extra;
    TEST_ASSERT(!std::getline(corpus, extra) && corpus.eof());
}

int main() {
    std::cout << "=== LibreScope1008C - Behavior Corpus Validation Suite (G05) ===\n";
    
    run_test("CORP-DC-01: DC Constant Signal Measurement", test_corpus_dc);
    run_test("CORP-SINE-01: Coherent Sine Wave Parametric Analysis", test_corpus_sine_coherent);
    run_test("CORP-RAMP-01: Monotonic Ramp Extremes and Mean", test_corpus_ramp_monotonic);
    run_test("CORP-PULSE-01: Pulse Width and Duty Cycle Accuracy (20% & 80%)", test_corpus_pulse_duty_cycles);
    run_test("CORP-CLIP-01: Saturated and Clipped Waveform Handling", test_corpus_clipped_sine);
    run_test("CORP-FEW-01: Small Sample Sets and Incomplete Cycles", test_corpus_few_points_and_incomplete);
    run_test("Versioned MeasDll cases against LibreScope measurements", test_versioned_vendor_measurement_inputs);
    
    std::cout << "\nCorpus Results: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All corpus tests passed!\n";
    return 0;
}

#include <iostream>
#include <vector>
#include <cmath>
#include <numbers>
#include <cassert>
#include "hantek/core/samples.hpp"
#include "hantek/dsp/measurements.hpp"
#include "hantek/dsp/fft_processor.hpp"

using namespace hantek;
using namespace hantek::dsp;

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
        const auto difference = std::abs((a) - (b)); \
        if (!(difference <= (eps))) { \
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " - " + #b + "| <= " + #eps + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

void test_duty_cycle_measurement() {
    // 1 kHz square wave sampled at 100 kSa/s (100 samples per period)
    // 50 samples HIGH (5V), 50 samples LOW (0V) -> 50% duty cycle
    std::vector<float> samples;
    samples.reserve(300);
    for (int cycle = 0; cycle < 3; ++cycle) {
        for (int i = 0; i < 50; ++i) samples.push_back(5.0f);
        for (int i = 0; i < 50; ++i) samples.push_back(0.0f);
    }

    auto meas = SignalProcessor::measure_pulse(samples, 100'000.0);
    TEST_ASSERT(meas.has_value());
    TEST_ASSERT_NEAR(meas->duty_cycle_percent, 50.0f, 1.0f);
    TEST_ASSERT_NEAR(meas->period_sec, 0.001f, 1e-4f);
}

void test_pulse_width_25_percent() {
    // 25 samples HIGH, 75 samples LOW -> 25% duty cycle
    std::vector<float> samples;
    samples.reserve(300);
    for (int cycle = 0; cycle < 3; ++cycle) {
        for (int i = 0; i < 25; ++i) samples.push_back(12.0f);
        for (int i = 0; i < 75; ++i) samples.push_back(0.0f);
    }

    auto meas = SignalProcessor::measure_pulse(samples, 100'000.0);
    TEST_ASSERT(meas.has_value());
    TEST_ASSERT_NEAR(meas->duty_cycle_percent, 25.0f, 1.0f);
}

void test_pulse_does_not_cross_invalid_samples() {
    const auto gap = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> samples{0, 0, 1, 1, gap, 1, 0, 0, 1, 1};
    TEST_ASSERT(!SignalProcessor::measure_pulse(samples, 1000.0));
    samples.insert(samples.end(), {0, 0, 1});
    const auto measured = SignalProcessor::measure_pulse(samples, 1000.0);
    TEST_ASSERT(measured);
    TEST_ASSERT_NEAR(measured->period_sec, 0.004, 1e-8);
    TEST_ASSERT_NEAR(measured->duty_cycle_percent, 50.0, 1e-6);
    TEST_ASSERT(!SignalProcessor::measure_pulse(samples, std::numeric_limits<double>::infinity()));
}

void test_soft_trigger_detection() {
    std::vector<float> sine = {-2.0f, -1.0f, 0.1f, 1.5f, 2.0f, 1.5f, -0.5f, -2.0f};

    // Trigger de subida no nível 0.0V
    auto trig_rise = SignalProcessor::find_trigger_point(sine, core::TriggerSlope::Rising, 0.0f);
    TEST_ASSERT(trig_rise.has_value());
    TEST_ASSERT(*trig_rise == 2); // Transição de -1.0V para +0.1V

    // Trigger de descida no nível 0.0V
    auto trig_fall = SignalProcessor::find_trigger_point(sine, core::TriggerSlope::Falling, 0.0f);
    TEST_ASSERT(trig_fall.has_value());
    TEST_ASSERT(*trig_fall == 6); // Transição de +1.5V para -0.5V
}

void test_decimation_and_interpolation() {
    std::vector<float> in = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};

    auto dec = SignalProcessor::decimate(in, 3);
    TEST_ASSERT(dec.size() == 3);
    TEST_ASSERT_NEAR(dec[0], 1.0f, 0.1f);
    TEST_ASSERT_NEAR(dec[1], 2.5f, 0.1f);
    TEST_ASSERT_NEAR(dec[2], 4.5f, 0.1f);

    std::vector<float> pair = {0.0f, 10.0f};
    auto interp = SignalProcessor::interpolate_linear_2x(pair);
    TEST_ASSERT(interp.size() == 3);
    TEST_ASSERT_NEAR(interp[0], 0.0f, 1e-6f);
    TEST_ASSERT_NEAR(interp[1], 5.0f, 1e-6f); // Ponto intermediário interpolado
    TEST_ASSERT_NEAR(interp[2], 10.0f, 1e-6f);
}

void test_pre_meas_and_calibrated_vpp() {
    std::vector<int16_t> adc_data = {
        100, 500, 2048, -100, -500, -2048, 1500, -1500, 2000, -2000
    };
    auto pt = SignalProcessor::pre_meas(adc_data);
    TEST_ASSERT(pt.max_peak() == 2048);
    TEST_ASSERT(pt.min_trough() == -2048);

    double vpp = SignalProcessor::calculate_calibrated_vpp(pt.max_peak(), pt.min_trough(), 1.0, 4095);
    TEST_ASSERT(vpp > 0.0);
    TEST_ASSERT_NEAR(vpp, (8.0 / 4095.0) * 4096.0, 0.1);

    std::vector<float> step = {0.0f, 0.0f, 0.1f, 0.5f, 0.9f, 1.0f, 1.0f};
    auto rise = SignalProcessor::calculate_rise_time(step, 1e-6);
    TEST_ASSERT(rise.has_value());
    TEST_ASSERT(*rise > 0.0);
}

void test_fft_sine_peak() {
    // 1000 Hz sine wave sampled at 16000 Hz, 1024 points
    const double fs = 16000.0;
    const double f_target = 1000.0;
    const size_t n = 1024;
    std::vector<float> sine(n);
    for (size_t i = 0; i < n; ++i) {
        double t = static_cast<double>(i) / fs;
        sine[i] = static_cast<float>(2.5 * std::sin(2.0 * std::numbers::pi * f_target * t));
    }

    auto res = FftProcessor::compute(sine, fs, FftWindowType::Hanning, FftScaleType::Linear, n);
    TEST_ASSERT(!res.magnitudes.empty());
    TEST_ASSERT(res.peak_frequency > 0.0);
    // Deve detectar o pico em 1000 Hz (+- 1 bin, step = 16000/1024 = 15.625 Hz)
    TEST_ASSERT_NEAR(res.peak_frequency, f_target, res.frequency_step * 1.5);
    TEST_ASSERT(res.peak_magnitude > 1.0); // Sinal forte
}

void test_fft_dbv_scaling_and_windows() {
    // 1 V peak sine wave at 1000 Hz, sample rate 16000 Hz, 1024 points
    const double fs = 16000.0;
    const double f_target = 1000.0;
    const size_t n = 1024;
    std::vector<float> sine_1v_peak(n);
    for (size_t i = 0; i < n; ++i) {
        double t = static_cast<double>(i) / fs;
        sine_1v_peak[i] = static_cast<float>(1.0 * std::sin(2.0 * std::numbers::pi * f_target * t));
    }

    // 1. Escala HTFFTDll (20 * log10(V_peak)): senoide de 1 V de pico deve medir ~0.0 dB (com Flattop)
    auto res_flattop_peak = FftProcessor::compute(sine_1v_peak, fs, FftWindowType::Flattop, FftScaleType::Decibels, n);
    TEST_ASSERT_NEAR(res_flattop_peak.peak_magnitude, 0.0, 0.2); // ~0 dB (margem de interpolação da janela)

    // 2. Escala Padrão dBV (20 * log10(V_rms)): senoide de 1 V de pico (V_rms = 1 / sqrt(2) = 0.7071 V) deve medir -3.01 dBV
    auto res_flattop_rms = FftProcessor::compute(sine_1v_peak, fs, FftWindowType::Flattop, FftScaleType::DecibelsRms, n);
    TEST_ASSERT_NEAR(res_flattop_rms.peak_magnitude, -3.0103, 0.2); // ~ -3.01 dBV

    // 3. Diferença entre HTFFTDll peak dB e RMS dBV deve ser exatamente ~3.01 dB
    double delta_db = res_flattop_peak.peak_magnitude - res_flattop_rms.peak_magnitude;
    TEST_ASSERT_NEAR(delta_db, 3.0103, 0.05);

    // 4. Teste de componente DC: 2.0 V constante
    std::vector<float> dc_signal(n, 2.0f);
    auto res_dc = FftProcessor::compute(dc_signal, fs, FftWindowType::Rectangular, FftScaleType::Linear, n);
    TEST_ASSERT_NEAR(res_dc.magnitudes[0], 2.0, 1e-4); // Bin 0 (DC) deve medir exatamente 2.0 V
}

void test_fft_two_coherent_tones() {
    constexpr size_t n = 1024;
    constexpr double fs = 64'000.0;
    constexpr size_t first_bin = 16, second_bin = 23;
    std::vector<float> samples(n);
    for (size_t i = 0; i < n; ++i) {
        const auto phase = 2 * std::numbers::pi * i / n;
        samples[i] = static_cast<float>(0.25 + std::sin(first_bin * phase) +
                                        0.4 * std::cos(second_bin * phase));
    }
    const auto result = FftProcessor::compute(samples, fs, FftWindowType::Rectangular,
                                               FftScaleType::Linear, n);
    TEST_ASSERT(result.valid && result.magnitudes.size() == n / 2 + 1);
    TEST_ASSERT(result.peak_bin_index == first_bin);
    TEST_ASSERT_NEAR(result.peak_frequency, first_bin * fs / n, 1e-5);
    TEST_ASSERT_NEAR(result.magnitudes[0], 0.25, 1e-6);
    TEST_ASSERT_NEAR(result.magnitudes[first_bin], 1.0, 1e-6);
    TEST_ASSERT_NEAR(result.magnitudes[second_bin], 0.4, 1e-6);
    for (size_t bin = 1; bin < result.magnitudes.size(); ++bin) {
        if (bin != first_bin && bin != second_bin)
            TEST_ASSERT_NEAR(result.magnitudes[bin], 0.0, 1e-6);
    }
}

void test_fft_nyquist_bin_scaling() {
    constexpr size_t n = 256;
    constexpr double fs = 16'000.0;
    std::vector<float> samples(n);
    for (size_t i = 0; i < n; ++i)
        samples[i] = i % 2 == 0 ? 1.0f : -1.0f;

    for (const auto scale : {FftScaleType::Linear, FftScaleType::Decibels, FftScaleType::DecibelsRms}) {
        const bool linear = scale == FftScaleType::Linear;
        const auto result = FftProcessor::compute(samples, fs, FftWindowType::Rectangular, scale, n);
        TEST_ASSERT(result.valid && result.magnitudes.size() == n / 2 + 1);
        TEST_ASSERT(result.peak_bin_index == n / 2 && result.peak_frequency == fs / 2);
        TEST_ASSERT(result.magnitudes.back() == (linear ? 1.0 : 0.0));
        for (size_t bin = 0; bin < n / 2; ++bin)
            TEST_ASSERT(result.magnitudes[bin] == (linear ? 0.0 : -120.0));
    }
}

void test_batch_frequency_partial_periods() {
    core::SampleBatch batch{};
    batch.sample_rate_hz = 100000;
    for (size_t phase : {0, 25, 73}) {
        auto& samples = batch.channels[0];
        samples.clear();
        for (size_t i = 0; i < 348; ++i)
            samples.push_back((i + phase) % 100 < 50 ? 1.8f : -0.2f);
        TEST_ASSERT_NEAR(batch.calculate_statistics(0).estimated_freq_hz, 1000.0, 0.01);
    }
    batch.channels[0] = {-0.2f, 1.8f, 1.8f, -0.2f};
    TEST_ASSERT(batch.calculate_statistics(0).estimated_freq_hz == 0);
    // Two falling edges four samples apart, with only one rising edge.
    batch.channels[0] = {1, 0, 0, 0, 1, 0, 0};
    TEST_ASSERT_NEAR(batch.calculate_statistics(0).estimated_freq_hz, 25000.0, 0.01);
    batch.channels[0] = {0.5f, 1, 0, 0, 1};
    TEST_ASSERT(batch.calculate_statistics(0).estimated_freq_hz == 0);
}

void test_edge_measurements_reject_nonfinite_input() {
    const std::array<float, 6> pulse{0, 0, 1, 1, 0, 0};
    for (const double dt : {std::numeric_limits<double>::infinity(),
                            std::numeric_limits<double>::quiet_NaN()}) {
        TEST_ASSERT(!SignalProcessor::calculate_rise_time(pulse, dt));
        TEST_ASSERT(!SignalProcessor::calculate_fall_time(pulse, dt));
    }
    const auto inf = std::numeric_limits<float>::infinity();
    const std::array<float, 5> signal{-1, inf, -1, 1, -1};
    TEST_ASSERT(SignalProcessor::find_trigger_point(signal, core::TriggerSlope::Rising, 0) == 3);
    TEST_ASSERT(SignalProcessor::find_trigger_point(signal, core::TriggerSlope::Falling, 0) == 4);
    TEST_ASSERT(!SignalProcessor::find_trigger_point(signal, core::TriggerSlope::Falling, inf));
}

void test_resampling_preserves_gaps_and_finite_values() {
    const auto high = std::numeric_limits<float>::max();
    const auto gap = std::numeric_limits<float>::quiet_NaN();
    const std::array<float, 4> samples{high, high, 1.0f, gap};
    const auto reduced = SignalProcessor::decimate(samples, 2);
    TEST_ASSERT(reduced.size() == 2 && reduced[0] == high && std::isnan(reduced[1]));

    const std::array<float, 4> trace{1.0f, gap, 3.0f, 5.0f};
    const auto expanded = SignalProcessor::interpolate_linear_2x(trace);
    TEST_ASSERT(expanded.size() == 7);
    TEST_ASSERT(expanded[0] == 1 && expanded[4] == 3 && expanded[5] == 4 && expanded[6] == 5);
    TEST_ASSERT(std::isnan(expanded[1]) && std::isnan(expanded[2]) && std::isnan(expanded[3]));
}

int main() {
    std::cout << "=== Hantek 1008C - DSP & Measurements Tests ===\n";

    run_test("Frequency in windows with partial periods", test_batch_frequency_partial_periods);
    run_test("Square Wave 50% Duty Cycle Measurement", test_duty_cycle_measurement);
    run_test("Pulse 25% Duty Cycle & Width Measurement", test_pulse_width_25_percent);
    run_test("Pulse measurement requires a complete cycle between gaps", test_pulse_does_not_cross_invalid_samples);
    run_test("Software Trigger Point Edge Detection", test_soft_trigger_detection);
    run_test("Edge measurements reject non-finite input", test_edge_measurements_reject_nonfinite_input);
    run_test("Signal Decimation and Linear Interpolation", test_decimation_and_interpolation);
    run_test("Resampling preserves gaps and finite values", test_resampling_preserves_gaps_and_finite_values);
    run_test("PreMeas Outlier Rejection and Calibrated Vpp", test_pre_meas_and_calibrated_vpp);
    run_test("FFT 1000 Hz Sine Peak Detection (Hanning)", test_fft_sine_peak);
    run_test("FFT dBV Scaling (Peak vs RMS -3.01 dB) & DC Validation", test_fft_dbv_scaling_and_windows);
    run_test("FFT Nyquist bin scaling", test_fft_nyquist_bin_scaling);
    run_test("FFT resolves two coherent tones and DC", test_fft_two_coherent_tones);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All DSP tests passed successfully!\n";
    return 0;
}

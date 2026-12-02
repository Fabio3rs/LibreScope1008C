#include <gtest/gtest.h>
#include <iostream>
#include <vector>
#include <cmath>
#include <numbers>
#include <cassert>

#include "hantek/core/samples.hpp"
#include "hantek/dsp/measurements.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;
using namespace hantek::core;
using namespace hantek::dsp;


namespace {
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
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " - " + #b + "| = " + \
                                     std::to_string(std::abs((a) - (b))) + " > " + std::to_string(eps) + \
                                     " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

// 1. Senoide Pura: Validacao das 20 medidas em sinal analitico
void test_sine_wave_all_twenty_measurements() {
    constexpr double rate = 100'000.0;
    constexpr double freq = 1000.0;
    constexpr float amp = 2.5F;
    constexpr size_t n = 5000; // 50 ciclos completos

    std::vector<float> sine(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / rate;
        sine[i] = amp * static_cast<float>(std::sin(2.0 * std::numbers::pi * freq * t));
    }

    auto stats = SignalProcessor::calculate_all_measurements(sine, rate);
    TEST_ASSERT(stats.valid);

    // 12 Medidas de Nível / Tensão
    TEST_ASSERT_NEAR(stats.max_volts, 2.5F, 0.05F);
    TEST_ASSERT_NEAR(stats.min_volts, -2.5F, 0.05F);
    TEST_ASSERT_NEAR(stats.vpp_volts, 5.0F, 0.05F);
    TEST_ASSERT_NEAR(stats.mean_volts, 0.0F, 0.05F);
    TEST_ASSERT_NEAR(stats.vamp_volts, 5.0F, 0.1F);
    TEST_ASSERT_NEAR(stats.top_volts, 2.5F, 0.1F);
    TEST_ASSERT_NEAR(stats.base_volts, -2.5F, 0.1F);
    TEST_ASSERT_NEAR(stats.mid_volts, 0.0F, 0.05F);
    TEST_ASSERT_NEAR(stats.rms_volts, amp / std::sqrt(2.0F), 0.05F);
    TEST_ASSERT(stats.cycle_rms_valid);
    TEST_ASSERT_NEAR(stats.cycle_rms_volts, amp / std::sqrt(2.0F), 0.05F);
    TEST_ASSERT(stats.overshoot_valid);
    TEST_ASSERT_NEAR(stats.overshoot_percent, 0.0F, 1.0F);
    TEST_ASSERT_NEAR(stats.preshoot_percent, 0.0F, 1.0F);

    // 8 Medidas Temporais
    TEST_ASSERT(stats.freq_valid);
    TEST_ASSERT_NEAR(stats.estimated_freq_hz, 1000.0F, 5.0F);
    TEST_ASSERT_NEAR(stats.period_sec, 0.001F, 0.00002F);
    TEST_ASSERT(stats.pulse_valid);
    TEST_ASSERT_NEAR(stats.pos_width_sec, 0.0005F, 0.00002F);
    TEST_ASSERT_NEAR(stats.neg_width_sec, 0.0005F, 0.00002F);
    TEST_ASSERT_NEAR(stats.pos_duty_cycle, 50.0F, 2.0F);
    TEST_ASSERT_NEAR(stats.neg_duty_cycle, 50.0F, 2.0F);
}

// 2. Onda Quadrada com Overshoot e Preshoot intencionais
void test_square_wave_with_overshoot_and_preshoot() {
    constexpr double rate = 100'000.0; // 10 us por amostra
    constexpr size_t period_pts = 200; // 2 ms (500 Hz)
    constexpr size_t n = 2000;         // 10 periodos

    std::vector<float> sq(n);
    for (size_t i = 0; i < n; ++i) {
        size_t phase = i % period_pts;
        if (phase < 60) {
            // Nivel alto nominal = 3.0 V (duty 30%)
            // Simula overshoot de 20% no inicio do pulso (pico de 3.4 V sobre Vamp = 2.0 V)
            if (phase < 5) {
                sq[i] = 3.4F;
            } else {
                sq[i] = 3.0F;
            }
        } else {
            // Nivel baixo nominal = 1.0 V
            // Simula preshoot de 10% pouco antes da subida (vale de 0.8 V)
            if (phase >= period_pts - 5) {
                sq[i] = 0.8F;
            } else {
                sq[i] = 1.0F;
            }
        }
    }

    auto stats = SignalProcessor::calculate_all_measurements(sq, rate);
    TEST_ASSERT(stats.valid);

    // Verificacao do Top e Base por histograma modal
    TEST_ASSERT_NEAR(stats.top_volts, 3.0F, 0.08F);
    TEST_ASSERT_NEAR(stats.base_volts, 1.0F, 0.08F);
    TEST_ASSERT_NEAR(stats.vamp_volts, 2.0F, 0.15F);
    TEST_ASSERT_NEAR(stats.mid_volts, 2.0F, 0.1F);

    // Overshoot e Preshoot
    TEST_ASSERT(stats.overshoot_valid);
    TEST_ASSERT_NEAR(stats.max_volts, 3.4F, 0.05F);
    TEST_ASSERT_NEAR(stats.min_volts, 0.8F, 0.05F);
    // Overshoot = (3.4 - 3.0)/2.0 * 100% = 20%
    TEST_ASSERT_NEAR(stats.overshoot_percent, 20.0F, 4.0F);
    // Preshoot = (1.0 - 0.8)/2.0 * 100% = 10%
    TEST_ASSERT_NEAR(stats.preshoot_percent, 10.0F, 4.0F);

    // Duty Cycle nominal de 30%
    TEST_ASSERT(stats.pulse_valid);
    TEST_ASSERT_NEAR(stats.pos_duty_cycle, 30.0F, 2.0F);
    TEST_ASSERT_NEAR(stats.neg_duty_cycle, 70.0F, 2.0F);
    TEST_ASSERT_NEAR(stats.estimated_freq_hz, 500.0F, 5.0F);
}

// 3. Sinal DC constante: Invalidação de medidas temporais e coerência estatística
void test_dc_signal_invalidation() {
    std::vector<float> dc(1000, 4.25F);
    auto stats = SignalProcessor::calculate_all_measurements(dc, 50'000.0);

    TEST_ASSERT(stats.valid);
    TEST_ASSERT_NEAR(stats.min_volts, 4.25F, 1e-4);
    TEST_ASSERT_NEAR(stats.max_volts, 4.25F, 1e-4);
    TEST_ASSERT_NEAR(stats.mean_volts, 4.25F, 1e-4);
    TEST_ASSERT_NEAR(stats.rms_volts, 4.25F, 1e-4);
    TEST_ASSERT_NEAR(stats.vpp_volts, 0.0F, 1e-4);

    // Em DC, medidas de tempo e frequência DEVEM ser estritamente inválidas!
    TEST_ASSERT(!stats.freq_valid);
    TEST_ASSERT(!stats.pulse_valid);
    TEST_ASSERT(!stats.transitions_valid);
    TEST_ASSERT(!stats.cycle_rms_valid);
}

// 4. Razão cíclica assimétrica e larguras de pulso
void test_duty_cycle_asymmetry() {
    constexpr double rate = 100'000.0;
    constexpr size_t period_pts = 400; // 4 ms = 250 Hz
    constexpr size_t n = 2000;

    std::vector<float> sq(n);
    for (size_t i = 0; i < n; ++i) {
        size_t phase = i % period_pts;
        // 25% nivel alto (100 pts), 75% nivel baixo (300 pts)
        sq[i] = (phase < 100) ? 5.0F : 0.0F;
    }

    auto stats = SignalProcessor::calculate_all_measurements(sq, rate);
    TEST_ASSERT(stats.valid);
    TEST_ASSERT(stats.freq_valid);
    TEST_ASSERT_NEAR(stats.estimated_freq_hz, 250.0F, 2.0F);

    TEST_ASSERT(stats.pulse_valid);
    TEST_ASSERT_NEAR(stats.pos_width_sec, 0.001F, 0.00005F); // 1.0 ms
    TEST_ASSERT_NEAR(stats.neg_width_sec, 0.003F, 0.00005F); // 3.0 ms
    TEST_ASSERT_NEAR(stats.pos_duty_cycle, 25.0F, 1.5F);
    TEST_ASSERT_NEAR(stats.neg_duty_cycle, 75.0F, 1.5F);
}

// 5. Tempos de transição: Rise Time e Fall Time
void test_rise_and_fall_time_linear_edges() {
    constexpr double rate = 100'000.0; // 10 us por amostra
    constexpr size_t period_pts = 200;
    constexpr size_t n = 1000;

    std::vector<float> sig(n, 0.0F);
    for (size_t i = 0; i < n; ++i) {
        size_t phase = i % period_pts;
        if (phase < 10) {
            // Rampa linear de subida de 0 a 4V em 10 amostras (100 us)
            sig[i] = static_cast<float>(phase) * 0.4F;
        } else if (phase < 100) {
            sig[i] = 4.0F;
        } else if (phase < 110) {
            // Rampa linear de descida de 4 a 0V em 10 amostras (100 us)
            sig[i] = 4.0F - static_cast<float>(phase - 100) * 0.4F;
        } else {
            sig[i] = 0.0F;
        }
    }

    auto stats = SignalProcessor::calculate_all_measurements(sig, rate);
    TEST_ASSERT(stats.valid);
    TEST_ASSERT(stats.transitions_valid);

    // 10% (0.4V) a 90% (3.6V) de uma rampa de 10 amostras corresponde a 8 amostras = 80 us
    TEST_ASSERT_NEAR(stats.rise_time_sec, 0.000080F, 0.000015F);
    TEST_ASSERT_NEAR(stats.fall_time_sec, 0.000080F, 0.000015F);
}

// 6. Detecção de Saturação / Clipping do ADC
void test_pulse_measurement_ignores_incomplete_cycle() {
    std::vector<float> signal(190, 0.0F);
    std::fill(signal.begin() + 10, signal.begin() + 50, 4.0F);
    std::fill(signal.begin() + 110, signal.begin() + 180, 4.0F);
    const auto stats = SignalProcessor::calculate_all_measurements(signal, 1000.0);
    TEST_ASSERT(stats.pulse_valid);
    TEST_ASSERT_NEAR(stats.pos_width_sec, 0.040F, 1e-6F);
    TEST_ASSERT_NEAR(stats.neg_width_sec, 0.060F, 1e-6F);
    TEST_ASSERT_NEAR(stats.pos_duty_cycle, 40.0F, 0.01F);
}

void test_cycle_rms_integrates_linear_segments() {
    std::vector<float> signal;
    for (int i = 0; i < 10; ++i) {
        signal.insert(signal.end(), {-0.5F, 0.5F, 1.5F, 0.5F});
    }
    const auto stats = SignalProcessor::calculate_all_measurements(signal, 4000.0);
    TEST_ASSERT(stats.cycle_rms_valid);
    TEST_ASSERT_NEAR(stats.cycle_rms_volts, std::sqrt(0.25F + 1.0F / 3.0F),
                     1e-6F);

    signal.clear();
    for (int i = 0; i < 10; ++i) {
        signal.insert(signal.end(), {-1.0F, -0.25F, 1.0F, 0.75F});
    }
    signal.insert(signal.end(),
                  {std::numeric_limits<float>::quiet_NaN(), 10.0F});
    const auto fractional = SignalProcessor::calculate_all_measurements(signal, 4000.0);
    TEST_ASSERT(fractional.cycle_rms_valid);
    TEST_ASSERT_NEAR(fractional.cycle_rms_volts, std::sqrt(7.0F / 16.0F),
                     1e-6F);
}

void test_pulse_width_uses_interpolated_midpoint() {
    std::vector<float> signal(5000);
    for (size_t i = 0; i < signal.size(); ++i) {
        const size_t phase = i % 1000;
        if (phase < 400) {
            signal[i] = float(phase) / 100.0F;
        } else if (phase < 550) {
            signal[i] = 4.0F;
        } else if (phase < 650) {
            signal[i] = float(650 - phase) / 25.0F;
        } else {
            signal[i] = 0.0F;
        }
    }
    const auto stats = SignalProcessor::calculate_all_measurements(signal, 100'000.0);
    TEST_ASSERT(stats.pulse_valid);
    TEST_ASSERT_NEAR(stats.pos_width_sec, 0.004F, 0.000001F);
    TEST_ASSERT_NEAR(stats.pos_duty_cycle, 40.0F, 0.01F);
}

void test_triangle_long_transition_times() {
    constexpr double rate = 100'000.0;
    std::vector<float> signal(5000);
    for (size_t i = 0; i < signal.size(); ++i) {
        const size_t phase = i % 1000;
        signal[i] = static_cast<float>(std::min(phase, 1000 - phase)) / 125.0F;
    }
    const auto stats = SignalProcessor::calculate_all_measurements(signal, rate);
    TEST_ASSERT(stats.transitions_valid && stats.freq_valid);
    TEST_ASSERT_NEAR(stats.estimated_freq_hz, 100.0F, 0.01F);
    TEST_ASSERT_NEAR(stats.rise_time_sec, 0.004F, 0.000001F);
    TEST_ASSERT_NEAR(stats.fall_time_sec, 0.004F, 0.000001F);

    auto rise_direct = SignalProcessor::calculate_rise_time(signal, 1.0 / rate);
    auto fall_direct = SignalProcessor::calculate_fall_time(signal, 1.0 / rate);
    TEST_ASSERT(rise_direct.has_value());
    TEST_ASSERT(fall_direct.has_value());
    TEST_ASSERT_NEAR(*rise_direct, 0.004, 0.000001);
    TEST_ASSERT_NEAR(*fall_direct, 0.004, 0.000001);

    const auto single_rise = SignalProcessor::calculate_all_measurements(
        std::span<const float>(signal).first(501), rate);
    TEST_ASSERT(single_rise.rise_valid && !single_rise.fall_valid);
    TEST_ASSERT_NEAR(single_rise.rise_time_sec, 0.004F, 0.000001F);

    signal[1500] = std::numeric_limits<float>::quiet_NaN();
    std::fill_n(signal.begin(), 1500, 20.0F);
    const auto gapped = SignalProcessor::calculate_all_measurements(signal, rate);
    TEST_ASSERT(gapped.freq_valid && gapped.rise_valid && gapped.fall_valid);
    TEST_ASSERT_NEAR(gapped.estimated_freq_hz, 100.0F, 0.01F);
    TEST_ASSERT_NEAR(gapped.rise_time_sec, 0.004F, 0.000001F);
    TEST_ASSERT_NEAR(gapped.max_volts, 20.0F, 0.001F);
}

void test_measurement_gaps_keep_voltage_statistics() {
    std::vector<float> signal(80, 2.0F);
    signal[0] = std::numeric_limits<float>::quiet_NaN();
    signal[39] = std::numeric_limits<float>::infinity();
    signal[40] = -2.0F;
    const auto stats = SignalProcessor::calculate_all_measurements(signal, 1000.0);
    TEST_ASSERT(stats.valid);
    TEST_ASSERT_NEAR(stats.min_volts, -2.0F, 1e-6F);
    TEST_ASSERT_NEAR(stats.max_volts, 2.0F, 1e-6F);
    TEST_ASSERT_NEAR(stats.rms_volts, 2.0F, 1e-6F);
    TEST_ASSERT(!stats.freq_valid && !stats.cycle_rms_valid);
}

void test_saturation_clipping_detection() {
    SampleBatch batch;
    batch.channels[0] = {0.0F, 1.0F, 2.0F, 3.0F};
    // Palavras brutas de ADC atingindo saturação máxima (4095)
    batch.raw_channels[0] = { 2048, 3000, 4000, 4095 };

    auto stats = batch.calculate_statistics(0);
    TEST_ASSERT(stats.valid);
    TEST_ASSERT(stats.saturated); // Detectou saturação!
}

// 7. Formatação de todas as 20 medidas no OscilloscopeController
void test_oscilloscope_controller_get_measurement_all_twenty() {
    presentation::OscilloscopeController controller;

    // Constrói lote artificial de 1000 Hz, 3.0 Vpp
    SampleBatch batch;
    batch.sample_rate_hz = 100'000.0;
    batch.time_quality = TimeQuality::HardwareClock;
    batch.channels[0].resize(2000);
    for (size_t i = 0; i < 2000; ++i) {
        batch.channels[0][i] =
            1.5F * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1000.0 *
                                               (i / 100'000.0)));
    }

    // Injeta lote no controlador para calcular e atualizar medidas
    controller.update_channel_measurements(batch);

    // Testa as 12 medidas de tensão
    TEST_ASSERT(controller.getMeasurement(0, "vpp") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "vmax") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "vmin") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "vmean") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "vamp") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "vtop") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "vbase") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "vmid") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "vrms") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "vcrms") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "overshoot") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "preshoot") != "---");

    // Testa as 8 medidas temporais
    TEST_ASSERT(controller.getMeasurement(0, "freq") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "period") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "rise") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "fall") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "pos_width") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "neg_width") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "pos_duty") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "neg_duty") != "---");

    // Canal inexistente ou inválido deve retornar "---"
    TEST_ASSERT(controller.getMeasurement(99, "vpp") == "---");

    batch.channels[0].resize(501);
    for (size_t i = 0; i < batch.channels[0].size(); ++i) {
        batch.channels[0][i] = static_cast<float>(i) / 125.0F;
    }
    controller.update_channel_measurements(batch);
    TEST_ASSERT(controller.getMeasurement(0, "rise") != "---");
    TEST_ASSERT(controller.getMeasurement(0, "fall") == "---");
}

void test_midpoint_of_large_finite_samples() {
    const float high = std::numeric_limits<float>::max();
    const float low = high * 0.75F;
    for (const size_t count : {2, 20}) {
        std::vector<float> signal(count, low);
        std::fill(signal.begin() + count / 2, signal.end(), high);
        const auto stats = hantek::core::SampleBatch::calculate_voltage_statistics(
            signal, 0, hantek::core::TimeQuality::Unknown);
        TEST_ASSERT(stats.valid && std::isfinite(stats.mid_volts));
        TEST_ASSERT(std::abs(static_cast<double>(stats.mid_volts) / high - 0.875) < 1e-6);
    }
}

} // namespace

TEST(TwentyMeasurementsTest, SineWaveAllTwentyMeasurements) {
    test_sine_wave_all_twenty_measurements();
}

TEST(TwentyMeasurementsTest, SquareWaveWithOvershootAndPreshoot) {
    test_square_wave_with_overshoot_and_preshoot();
}

TEST(TwentyMeasurementsTest, DcSignalInvalidation) {
    test_dc_signal_invalidation();
}

TEST(TwentyMeasurementsTest, MidpointOfLargeFiniteSamples) {
    test_midpoint_of_large_finite_samples();
}

TEST(TwentyMeasurementsTest, DutyCycleAsymmetry) {
    test_duty_cycle_asymmetry();
}

TEST(TwentyMeasurementsTest, RiseAndFallTimeLinearEdges) {
    test_rise_and_fall_time_linear_edges();
}

TEST(TwentyMeasurementsTest, SaturationClippingDetection) {
    test_saturation_clipping_detection();
}

TEST(TwentyMeasurementsTest, MeasurementGapsKeepVoltageStatistics) {
    test_measurement_gaps_keep_voltage_statistics();
}

TEST(TwentyMeasurementsTest, TriangleLongTransitionTimes) {
    test_triangle_long_transition_times();
}

TEST(TwentyMeasurementsTest, PulseWidthUsesInterpolatedMidpoint) {
    test_pulse_width_uses_interpolated_midpoint();
}

TEST(TwentyMeasurementsTest, CycleRmsIntegratesLinearSegments) {
    test_cycle_rms_integrates_linear_segments();
}

TEST(TwentyMeasurementsTest, PulseMeasurementIgnoresIncompleteCycle) {
    test_pulse_measurement_ignores_incomplete_cycle();
}

TEST(TwentyMeasurementsTest, OscilloscopeControllerGetMeasurementAllTwenty) {
    test_oscilloscope_controller_get_measurement_all_twenty();
}

#include <gtest/gtest.h>
#include <iostream>
#include <vector>
#include <cmath>
#include <numbers>
#include <cassert>
#include <string>
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

#include "hantek/dsp/xy_plot.hpp"
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;
using namespace hantek::dsp;
using namespace hantek::core;


namespace {
constexpr double LISSAJOUS_TONE_HZ = 50.0;
constexpr double EQUAL_CHANNEL_AMPLITUDE_V = 5.0;

static int total_tests = 0;
static int passed_tests = 0;

#define TEST_ASSERT(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAILED: Assertion failed: " #cond " at line " << __LINE__ << std::endl; \
        return; \
    } \
} while(0)

#define TEST_ASSERT_NEAR(val, target, tol) do { \
    double diff = std::abs((val) - (target)); \
    if (diff > (tol)) { \
        std::cerr << "FAILED: Assertion failed: |" #val " - " #target "| = " << diff \
                  << " > " << (tol) << " at line " << __LINE__ << std::endl; \
        return; \
    } \
} while(0)

template <typename Func>
void run_test(const char* name, Func f) {
    total_tests++;
    std::cout << "[RUN ] " << name << " ... " << std::flush;
    try {
        f();
        passed_tests++;
        std::cout << "OK\n";
    } catch (const std::exception& e) {
        std::cout << "EXCEPTION: " << e.what() << "\n";
    } catch (...) {
        std::cout << "UNKNOWN EXCEPTION\n";
    }
}

// 1. Reta a 45 graus para sinais exatamente em fase (0 deg)
void test_xy_in_phase_line() {
    constexpr double rate = 10'000.0;
    constexpr size_t n = 1000;
    std::vector<float> x(n), y(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = i / rate;
        x[i] = static_cast<float>(EQUAL_CHANNEL_AMPLITUDE_V * std::sin(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t));
        y[i] = x[i]; // Em fase (phi = 0)
    }

    auto res = XyProcessor::compute(x, rate, PhysicalUnit::Volts, y, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.points.size() == n);
    TEST_ASSERT(res.phase_valid);
    TEST_ASSERT_NEAR(res.estimated_phase_deg, 0.0, 0.1);

    for (const auto& pt : res.points) {
        TEST_ASSERT(pt.valid);
        TEST_ASSERT_NEAR(pt.x, pt.y, 1e-4);
    }
}

// 2. Reta a -45 graus para sinais em oposição de fase (180 deg)
void test_xy_anti_phase_line() {
    constexpr double rate = 10'000.0;
    constexpr size_t n = 1000;
    std::vector<float> x(n), y(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = i / rate;
        x[i] = static_cast<float>(EQUAL_CHANNEL_AMPLITUDE_V * std::sin(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t));
        y[i] = -x[i]; // Oposição de fase (phi = 180)
    }

    auto res = XyProcessor::compute(x, rate, PhysicalUnit::Volts, y, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.points.size() == n);
    TEST_ASSERT(res.phase_valid);
    TEST_ASSERT_NEAR(res.estimated_phase_deg, 180.0, 0.1);

    for (const auto& pt : res.points) {
        TEST_ASSERT(pt.valid);
        TEST_ASSERT_NEAR(pt.x, -pt.y, 1e-4);
    }
}

// 3. Círculo perfeito para sinais em quadratura (90 deg) com amplitudes iguais
void test_xy_quadrature_circle() {
    constexpr double rate = 10'000.0;
    constexpr size_t n = 1000;
    constexpr float radius = 4.0F;
    std::vector<float> x(n), y(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = i / rate;
        x[i] = static_cast<float>(radius * std::sin(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t));
        y[i] = static_cast<float>(radius * std::cos(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t)); // 90 deg shift
    }

    auto res = XyProcessor::compute(x, rate, PhysicalUnit::Volts, y, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.phase_valid);
    TEST_ASSERT_NEAR(res.estimated_phase_deg, 90.0, 0.1);

    // Todos os pontos devem pertencer à circunferência x^2 + y^2 = R^2
    for (const auto& pt : res.points) {
        TEST_ASSERT(pt.valid);
        float r = std::sqrt(pt.x * pt.x + pt.y * pt.y);
        TEST_ASSERT_NEAR(r, radius, 1e-3);
    }
}

// 4. Elipse de Lissajous em quadratura com amplitudes diferentes
void test_xy_quadrature_ellipse_different_amplitudes() {
    constexpr double rate = 10'000.0;
    constexpr size_t n = 1000;
    constexpr float a = 3.0F;
    constexpr float b = 7.0F;
    std::vector<float> x(n), y(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = i / rate;
        x[i] = static_cast<float>(a * std::sin(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t));
        y[i] = static_cast<float>(b * std::cos(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t));
    }

    auto res = XyProcessor::compute(x, rate, PhysicalUnit::Volts, y, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.phase_valid);
    TEST_ASSERT_NEAR(res.estimated_phase_deg, 90.0, 0.1);
    TEST_ASSERT_NEAR(res.max_x, a, 0.05);
    TEST_ASSERT_NEAR(res.max_y, b, 0.05);
}

// 5. Elipse inclinada com defasagem intermediária de 45 graus
void test_xy_intermediate_phase_lissajous() {
    constexpr double rate = 10'000.0;
    constexpr size_t n = 1000;
    constexpr double PHASE_SHIFT_RAD = std::numbers::pi / 4.0;
    std::vector<float> x(n), y(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = i / rate;
        x[i] = static_cast<float>(EQUAL_CHANNEL_AMPLITUDE_V * std::sin(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t));
        y[i] = static_cast<float>(
            EQUAL_CHANNEL_AMPLITUDE_V * std::sin(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t + PHASE_SHIFT_RAD));
    }

    auto res = XyProcessor::compute(x, rate, PhysicalUnit::Volts, y, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.phase_valid);
    TEST_ASSERT_NEAR(res.estimated_phase_deg, 45.0, 0.5);
}

// 6. Tratamento de gaps e descontinuidades (interrupção do traço sem linhas cruzadas)
void test_xy_gap_and_discontinuity_handling() {
    constexpr double rate = 1'000.0;
    std::vector<float> x = {1.0F, 2.0F, std::numeric_limits<float>::quiet_NaN(),
                            4.0F, 5.0F};
    std::vector<float> y = {1.0F, 2.0F, 3.0F, 4.0F, 5.0F};

    auto res = XyProcessor::compute(x, rate, PhysicalUnit::Volts, y, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.points.size() == 5);
    TEST_ASSERT(res.points[0].valid);
    TEST_ASSERT(res.points[1].valid);
    TEST_ASSERT(!res.points[2].valid); // Gap de amostragem no ponto 2
    TEST_ASSERT(res.points[3].valid);
    TEST_ASSERT(res.points[4].valid);
}

void test_xy_phase_uses_one_contiguous_run() {
    constexpr auto rate = 1000.0;
    constexpr auto unit = PhysicalUnit::Volts;
    constexpr int WINDOW_SAMPLES = 49;
    constexpr int PHASE_TRANSITION_INDEX = 32;
    std::vector<float> x(WINDOW_SAMPLES), y(WINDOW_SAMPLES);
    for (size_t i = 0; i < x.size(); ++i) {
        x[i] = i % 2 ? 1.0F : -1.0F;
        y[i] = i < PHASE_TRANSITION_INDEX ? x[i] : -x[i];
    }
    y[PHASE_TRANSITION_INDEX] = std::numeric_limits<float>::quiet_NaN();
    const auto mixed = XyProcessor::compute(x, rate, unit, y, rate, unit);
    TEST_ASSERT(mixed.valid && mixed.phase_valid && !mixed.points[32].valid);
    TEST_ASSERT_NEAR(mixed.estimated_phase_deg, 0.0, 1e-6);

    for (size_t i : {size_t{15}, size_t{47}}) {
        y[i] = std::numeric_limits<float>::quiet_NaN();
    }
    y[31] = std::numeric_limits<float>::quiet_NaN();
    const auto fragmented = XyProcessor::compute(x, rate, unit, y, rate, unit);
    TEST_ASSERT(fragmented.valid && !fragmented.phase_valid);
}

// 7. Compensação de atraso de multiplexação ADC (Deskew)
void test_xy_interpolation_at_gap_boundary() {
    using core::PhysicalUnit;
    const std::vector<float> x(5, 1.0F);
    const std::vector<float> y{2.0F, std::numeric_limits<float>::quiet_NaN(),
                               4.0F};
    const auto result = dsp::XyProcessor::compute(
        x, 2000.0, PhysicalUnit::Volts, y, 1000.0, PhysicalUnit::Volts, 0.0);
    TEST_ASSERT(result.points.size() == 5);
    TEST_ASSERT(result.points[0].valid && result.points[0].y == 2.0F);
    TEST_ASSERT(!result.points[1].valid && !result.points[2].valid && !result.points[3].valid);
    TEST_ASSERT(result.points[4].valid && result.points[4].y == 4.0F);
}

void test_xy_multiplexing_deskew_compensation() {
    constexpr double rate = 10'000.0;
    constexpr size_t n = 1000;
    // Atraso de 50 microssegundos introduzido na amostragem sequencial
    constexpr double skew_s = 50e-6;
    constexpr double freq = 500.0; // 500 Hz: período = 2 ms -> 50 us = 9 graus de atraso

    std::vector<float> x(n), y(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = i / rate;
        x[i] = static_cast<float>(5.0 * std::sin(2.0 * std::numbers::pi * freq * t));
        // Y amostrado com atraso de hardware
        y[i] = static_cast<float>(5.0 * std::sin(2.0 * std::numbers::pi * freq * (t + skew_s)));
    }

    // Sem correção de deskew: fase aparente é ~9 graus
    auto res_raw = XyProcessor::compute(x, rate, PhysicalUnit::Volts, y, rate, PhysicalUnit::Volts, 0.0);
    TEST_ASSERT(res_raw.valid);
    TEST_ASSERT(res_raw.estimated_phase_deg > 5.0);

    // Com compensação de deskew exata: fase é restabelecida para ~0 graus (sinais em fase)
    auto res_comp = XyProcessor::compute(x, rate, PhysicalUnit::Volts, y, rate, PhysicalUnit::Volts, skew_s);
    TEST_ASSERT(res_comp.valid);
    TEST_ASSERT_NEAR(res_comp.estimated_phase_deg, 0.0, 0.2);
}

// 8. Preservação de unidades físicas heterogêneas (Curva V-I: Volts vs Amperes)
void test_xy_heterogeneous_physical_units() {
    constexpr double rate = 1'000.0;
    std::vector<float> v = {0.0F, 1.0F, 2.0F, 3.0F, 4.0F};
    std::vector<float> i_arr = {0.0F, 0.2F, 0.4F, 0.6F, 0.8F};

    auto res = XyProcessor::compute(v, rate, PhysicalUnit::Volts, i_arr, rate, PhysicalUnit::Amperes);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.unit_x == PhysicalUnit::Volts);
    TEST_ASSERT(res.unit_y == PhysicalUnit::Amperes);
    TEST_ASSERT(core::to_string(res.unit_x) == "V");
    TEST_ASSERT(core::to_string(res.unit_y) == "A");
}

// 9. Integração completa do Modo X-Y com OscilloscopeController
void test_oscilloscope_controller_xy_integration() {
    constexpr double SAMPLE_RATE_HZ = 10'000.0;
    constexpr int WINDOW_SAMPLES = 1000;
    constexpr double VOLTAGE_AMPLITUDE_V = 5.0;
    constexpr double CURRENT_AMPLITUDE_A = 2.0;
    presentation::OscilloscopeController controller;
    controller.stop(); // Isola canal simulado de fundo

    // Configura sondas: CH0 = Tensão (V), CH1 = Corrente (A)
    controller.setChannelProbe(0, "1X (Direta)");
    controller.setChannelProbe(1, "Pinça CC-65 (10 mA/mV)");

    // Configura modo X-Y
    controller.xy().set_channel_x(0);
    controller.xy().set_channel_y(1);
    controller.xy().set_enabled(true);

    TEST_ASSERT(controller.xy().enabled());
    TEST_ASSERT(controller.xy().channel_x() == 0);
    TEST_ASSERT(controller.xy().channel_y() == 1);

    // Injeta lote de dados em quadratura (90 deg)
    SampleBatch batch;
    batch.sample_rate_hz = SAMPLE_RATE_HZ;
    batch.time_quality = TimeQuality::HardwareClock;
    batch.channels[0].resize(WINDOW_SAMPLES);
    batch.channels[1].resize(WINDOW_SAMPLES);
    for (size_t k = 0; k < WINDOW_SAMPLES; ++k) {
        const double t = k / SAMPLE_RATE_HZ;
        batch.channels[0][k] = static_cast<float>(
            VOLTAGE_AMPLITUDE_V * std::sin(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t));
        batch.channels[1][k] = static_cast<float>(
            CURRENT_AMPLITUDE_A * std::cos(2.0 * std::numbers::pi * LISSAJOUS_TONE_HZ * t));
    }
    batch.transforms[0].unit = PhysicalUnit::Volts;
    batch.transforms[1].unit = PhysicalUnit::Amperes;

    bool updated = false;
    QObject::connect(&controller.xy(), &hantek::presentation::XyEngine::dataUpdated, [&]() {
        updated = true;
    });

    controller.update_channel_measurements(batch);

    TEST_ASSERT(updated);
    TEST_ASSERT(controller.xy().valid());
    TEST_ASSERT(controller.xy().phase_valid());
    TEST_ASSERT_NEAR(controller.xy().estimated_phase_deg(), 90.0, 0.5);
    TEST_ASSERT(controller.xy().unit_x() == "V");
    TEST_ASSERT(controller.xy().unit_y() == "A");

    auto points = controller.xy().points();
    TEST_ASSERT(!points.isEmpty());
    TEST_ASSERT(points.size() == 1000);

    // Testa reset do gráfico X-Y
    controller.xy().reset();
    TEST_ASSERT(controller.xy().points().isEmpty());
}

void test_xy_rejects_unusable_alignment() {
    const std::vector<float> samples{1.0F, 2.0F, 3.0F};
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    const auto unit = core::PhysicalUnit::Volts;
    TEST_ASSERT(!dsp::XyProcessor::compute(samples, nan, unit, samples, 1000, unit, 0).valid);
    TEST_ASSERT(!dsp::XyProcessor::compute(samples, 1000, unit, samples, 1000, unit, nan).valid);
    TEST_ASSERT(!dsp::XyProcessor::compute(samples, 1000, unit, samples, 1000, unit, 1).valid);
    const float limit = std::numeric_limits<float>::max();
    const std::vector<float> extremes{-limit, limit};
    const auto aligned = dsp::XyProcessor::compute(samples, 2000, unit, extremes, 1000, unit, 0);
    TEST_ASSERT(aligned.valid && aligned.points[1].valid &&
                aligned.points[1].y == 0.0F);
}

} // namespace

TEST(XyPlotTest, XyInPhaseLine) {
    test_xy_in_phase_line();
}

TEST(XyPlotTest, XyAntiPhaseLine) {
    test_xy_anti_phase_line();
}

TEST(XyPlotTest, XyQuadratureCircle) {
    test_xy_quadrature_circle();
}

TEST(XyPlotTest, XyQuadratureEllipseDifferentAmplitudes) {
    test_xy_quadrature_ellipse_different_amplitudes();
}

TEST(XyPlotTest, XyIntermediatePhaseLissajous) {
    test_xy_intermediate_phase_lissajous();
}

TEST(XyPlotTest, XyGapAndDiscontinuityHandling) {
    test_xy_gap_and_discontinuity_handling();
}

TEST(XyPlotTest, XyPhaseUsesOneContiguousRun) {
    test_xy_phase_uses_one_contiguous_run();
}

TEST(XyPlotTest, XyInterpolationAtGapBoundary) {
    test_xy_interpolation_at_gap_boundary();
}

TEST(XyPlotTest, XyMultiplexingDeskewCompensation) {
    test_xy_multiplexing_deskew_compensation();
}

TEST(XyPlotTest, XyRejectsUnusableAlignment) {
    test_xy_rejects_unusable_alignment();
}

TEST(XyPlotTest, XyHeterogeneousPhysicalUnits) {
    test_xy_heterogeneous_physical_units();
}

TEST(XyPlotTest, OscilloscopeControllerXyIntegration) {
    test_oscilloscope_controller_xy_integration();
}

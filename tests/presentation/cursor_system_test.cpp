#include <gtest/gtest.h>
#include <iostream>
#include <vector>
#include <cmath>
#include <numbers>
#include <cassert>
#include <string>
#include <QCoreApplication>

#include "hantek/dsp/cursor_system.hpp"
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;
using namespace hantek::dsp;
using namespace hantek::core;


namespace {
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

// 1. Modo Vertical (Tempo, Δt e 1/Δt)
void test_cursor_vertical_mode() {
    constexpr double CURSOR_1_TIME_S = 0.002;
    constexpr double CURSOR_2_TIME_S = 0.007;
    auto res = CursorSystem::update(
        CursorMode::Vertical, 0, PhysicalUnit::Volts,
        CURSOR_1_TIME_S, CURSOR_2_TIME_S, 0.0, 0.0);

    TEST_ASSERT(res.t1_valid);
    TEST_ASSERT(res.t2_valid);
    TEST_ASSERT(res.dt_valid);
    TEST_ASSERT(res.inv_dt_valid);
    TEST_ASSERT_NEAR(res.dt_s, 0.005, 1e-6);
    TEST_ASSERT_NEAR(res.inv_dt_hz, 200.0, 1e-4);

    TEST_ASSERT(res.str_t1 == "2.000 ms");
    TEST_ASSERT(res.str_t2 == "7.000 ms");
    TEST_ASSERT(res.str_dt == "5.000 ms");
    TEST_ASSERT(res.str_inv_dt == "200.0 Hz");

    // No modo vertical, leituras de tensão devem ser explicitamente nulas
    TEST_ASSERT(!res.v1_valid);
    TEST_ASSERT(!res.v2_valid);
    TEST_ASSERT(!res.dv_valid);
    TEST_ASSERT(res.str_v1 == "---");
    TEST_ASSERT(res.str_v2 == "---");
    TEST_ASSERT(res.str_dv == "---");
}

// 2. Modo Horizontal (Tensão e ΔV)
void test_cursor_horizontal_mode() {
    constexpr double CURSOR_1_LEVEL_V = -1.5;
    constexpr double CURSOR_2_LEVEL_V = 3.5;
    constexpr double VOLTAGE_TOLERANCE_V = 1e-5;
    auto res = CursorSystem::update(
        CursorMode::Horizontal, 0, PhysicalUnit::Volts,
        0.0, 0.0, CURSOR_1_LEVEL_V, CURSOR_2_LEVEL_V);

    TEST_ASSERT(res.v1_valid);
    TEST_ASSERT(res.v2_valid);
    TEST_ASSERT(res.dv_valid);
    TEST_ASSERT_NEAR(res.v1, -1.5, VOLTAGE_TOLERANCE_V);
    TEST_ASSERT_NEAR(res.v2, 3.5, VOLTAGE_TOLERANCE_V);
    TEST_ASSERT_NEAR(res.dv, 5.0, VOLTAGE_TOLERANCE_V);

    TEST_ASSERT(res.str_v1 == "-1.500 V");
    TEST_ASSERT(res.str_v2 == "3.500 V");
    TEST_ASSERT(res.str_dv == "5.000 V");

    // No modo horizontal, leituras de tempo devem ser explicitamente nulas
    TEST_ASSERT(!res.t1_valid);
    TEST_ASSERT(!res.t2_valid);
    TEST_ASSERT(!res.dt_valid);
    TEST_ASSERT(!res.inv_dt_valid);
    TEST_ASSERT(res.str_t1 == "---");
    TEST_ASSERT(res.str_t2 == "---");
    TEST_ASSERT(res.str_dt == "---");
    TEST_ASSERT(res.str_inv_dt == "---");
}

// 3. Modo Cruzado (Tempo e corrente simultâneos)
void test_cursor_crosshair_mode() {
    constexpr double CURSOR_1_TIME_S = 0.001;
    constexpr double CURSOR_2_TIME_S = 0.003;
    constexpr double CURSOR_1_LEVEL_A = 2.0;
    constexpr double CURSOR_2_LEVEL_A = 6.0;
    auto res = CursorSystem::update(
        CursorMode::Crosshair, 0, PhysicalUnit::Amperes,
        CURSOR_1_TIME_S, CURSOR_2_TIME_S, CURSOR_1_LEVEL_A, CURSOR_2_LEVEL_A);

    TEST_ASSERT(res.t1_valid && res.t2_valid && res.dt_valid && res.inv_dt_valid);
    TEST_ASSERT(res.v1_valid && res.v2_valid && res.dv_valid);

    TEST_ASSERT_NEAR(res.dt_s, 0.002, 1e-6);
    TEST_ASSERT_NEAR(res.inv_dt_hz, 500.0, 1e-4);
    TEST_ASSERT_NEAR(res.dv, 4.0, 1e-5);

    TEST_ASSERT(res.str_t1 == "1.000 ms");
    TEST_ASSERT(res.str_t2 == "3.000 ms");
    TEST_ASSERT(res.str_dt == "2.000 ms");
    TEST_ASSERT(res.str_inv_dt == "500.0 Hz");

    TEST_ASSERT(res.str_v1 == "2.000 A");
    TEST_ASSERT(res.str_v2 == "6.000 A");
    TEST_ASSERT(res.str_dv == "4.000 A");
}

// 4. Modo de Acompanhamento (Tracking) com interpolação subamostral
void test_cursor_tracking_mode_subsample_interpolation() {
    constexpr double rate = 50'000.0;
    constexpr size_t n = 2000;
    constexpr double TONE_HZ = 100.0;
    constexpr double TONE_PEAK_V = 10.0;
    constexpr double POSITIVE_PEAK_TIME_S = 0.0025;
    constexpr double NEGATIVE_PEAK_TIME_S = 0.0075;
    constexpr double SUBSAMPLE_TIME_S = 0.00125;
    constexpr double TRACKING_TOLERANCE_V = 0.05;
    std::vector<float> samples(n);

    // Senoide de 10 V de pico a 100 Hz (T = 10 ms)
    for (size_t i = 0; i < n; ++i) {
        const double t = i / rate;
        samples[i] = static_cast<float>(TONE_PEAK_V * std::sin(2.0 * std::numbers::pi * TONE_HZ * t));
    }

    // T1 no pico positivo: t = 2.5 ms (1/4 de ciclo) -> y = +10.0 V
    // T2 no vale negativo: t = 7.5 ms (3/4 de ciclo) -> y = -10.0 V
    auto res = CursorSystem::update(
        CursorMode::Tracking, 0, PhysicalUnit::Volts,
        POSITIVE_PEAK_TIME_S, NEGATIVE_PEAK_TIME_S, 0.0, 0.0,
        samples, rate, 0.0);

    TEST_ASSERT(res.t1_valid && res.t2_valid && res.dt_valid);
    TEST_ASSERT(res.v1_valid && res.v2_valid && res.dv_valid);

    TEST_ASSERT_NEAR(res.v1, 10.0, TRACKING_TOLERANCE_V);
    TEST_ASSERT_NEAR(res.v2, -10.0, TRACKING_TOLERANCE_V);
    TEST_ASSERT_NEAR(res.dv, -20.0, 0.1);
    TEST_ASSERT_NEAR(res.dt_s, 0.005, 1e-6);
    TEST_ASSERT_NEAR(res.inv_dt_hz, 200.0, 1e-4);

    // Teste com ponto subamostral arbitrário (t = 1.25 ms -> sin(45°) * 10 = 7.071 V)
    auto [val_sub, valid_sub] = CursorSystem::sample_at_time(samples, rate, SUBSAMPLE_TIME_S);
    TEST_ASSERT(valid_sub);
    TEST_ASSERT_NEAR(val_sub, 10.0 * std::sin(std::numbers::pi / 4.0), TRACKING_TOLERANCE_V);
}

// 5. Proteção contra divisão por zero em Δt = 0
void test_cursor_delta_time_zero_protection() {
    constexpr double SHARED_CURSOR_TIME_S = 0.005;
    auto res = CursorSystem::update(
        CursorMode::Vertical, 0, PhysicalUnit::Volts,
        SHARED_CURSOR_TIME_S, SHARED_CURSOR_TIME_S, 0.0, 0.0);

    TEST_ASSERT(res.dt_valid);
    TEST_ASSERT_NEAR(res.dt_s, 0.0, 1e-9);
    TEST_ASSERT(!res.inv_dt_valid);
    TEST_ASSERT(res.str_inv_dt == "---");
}

// 6. Comportamento em gaps e limites do buffer
void test_cursor_tracking_gap_and_out_of_bounds() {
    constexpr double rate = 1'000.0;
    constexpr double GAP_TIME_S = 0.002;
    constexpr double BEFORE_BUFFER_TIME_S = -0.001;
    constexpr double AFTER_BUFFER_TIME_S = 0.010;
    constexpr double VALID_SAMPLE_TIME_S = 0.001;
    std::vector<float> samples = {
        1.0F, 2.0F, std::numeric_limits<float>::quiet_NaN(), 4.0F, 5.0F};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();
    TEST_ASSERT(!CursorSystem::sample_at_time(samples, nan, 0.0, 0.0).second);
    TEST_ASSERT(!CursorSystem::sample_at_time(samples, infinity, 0.0, 0.0).second);
    TEST_ASSERT(!CursorSystem::sample_at_time(samples, rate, nan, 0.0).second);
    TEST_ASSERT(!CursorSystem::sample_at_time(samples, rate, 0.0, nan).second);

    // Posição fora do buffer à esquerda (t < 0)
    auto [v_neg, ok_neg] = CursorSystem::sample_at_time(samples, rate, BEFORE_BUFFER_TIME_S);
    TEST_ASSERT(!ok_neg);

    // Posição fora do buffer à direita (t > 4 ms)
    auto [v_pos, ok_pos] = CursorSystem::sample_at_time(samples, rate, AFTER_BUFFER_TIME_S);
    TEST_ASSERT(!ok_pos);

    // Posição exatamente em cima da amostra com NaN (gap aos 2 ms)
    auto [v_gap, ok_gap] = CursorSystem::sample_at_time(samples, rate, GAP_TIME_S);
    TEST_ASSERT(!ok_gap);

    auto res = CursorSystem::update(
        CursorMode::Tracking, 0, PhysicalUnit::Volts,
        VALID_SAMPLE_TIME_S, GAP_TIME_S, 0.0, 0.0,
        samples, rate, 0.0);

    TEST_ASSERT(res.v1_valid);
    TEST_ASSERT_NEAR(res.v1, 2.0, 1e-4);
    TEST_ASSERT(!res.v2_valid);
    TEST_ASSERT(res.str_v2 == "---");
    TEST_ASSERT(!res.dv_valid);
    TEST_ASSERT(res.str_dv == "---");
}

// 7. Integração dos cursores com OscilloscopeController
void test_oscilloscope_controller_cursor_integration() {
    constexpr int FIXTURE_SAMPLES = 1000;
    constexpr double FIXTURE_SAMPLE_RATE_HZ = 10'000.0;
    constexpr double INITIAL_CURSOR_1_S = 0.002;
    constexpr double INITIAL_CURSOR_2_S = 0.008;
    constexpr double CURSOR_1_DRAG_STEP_S = 0.001;
    constexpr float FIXTURE_DC_V = 5.0F;
    constexpr double CURSOR_POSITION_TOLERANCE_S = 1e-6;
    presentation::OscilloscopeController controller;
    controller.stop(); // Isola canal simulado de fundo

    controller.setChannelProbe(0, "1X (Direta)");

    // Ativa modo Tracking no CH0
    controller.cursors().set_mode(4); // Tracking
    controller.cursors().set_source_index(0);
    controller.cursors().setPosition(1, INITIAL_CURSOR_1_S, 0.0);
    controller.cursors().setPosition(2, INITIAL_CURSOR_2_S, 0.0);

    TEST_ASSERT(controller.cursors().mode() == 4);
    TEST_ASSERT(controller.cursors().source() == 0);
    TEST_ASSERT_NEAR(controller.cursors().time1(), 0.002, CURSOR_POSITION_TOLERANCE_S);
    TEST_ASSERT_NEAR(controller.cursors().time2(), 0.008, CURSOR_POSITION_TOLERANCE_S);

    // Injeta lote de dados
    SampleBatch batch;
    batch.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
    batch.time_quality = TimeQuality::HardwareClock;
    batch.channels[0].assign(FIXTURE_SAMPLES, FIXTURE_DC_V);
    batch.transforms[0].unit = PhysicalUnit::Volts;

    bool updated = false;
    QObject::connect(&controller, &presentation::OscilloscopeController::cursorReadoutsChanged, [&]() {
        updated = true;
    });

    controller.update_channel_measurements(batch);

    TEST_ASSERT(updated);
    TEST_ASSERT(controller.cursors().valid());
    TEST_ASSERT(controller.cursors().delta_time() == "6.000 ms");
    TEST_ASSERT(controller.cursors().inv_delta_time().contains("166.7 Hz") || controller.cursors().inv_delta_time().contains("166.6"));
    TEST_ASSERT(controller.cursors().volt1_readout().contains("5.000 V"));
    TEST_ASSERT(controller.cursors().volt2_readout().contains("5.000 V"));
    TEST_ASSERT(controller.cursors().delta_voltage().contains("0.000 V"));

    // Move cursor 1 com delta incremental (drag / touch)
    controller.cursors().move(1, CURSOR_1_DRAG_STEP_S, 0.0);
    TEST_ASSERT_NEAR(controller.cursors().time1(), 0.003, CURSOR_POSITION_TOLERANCE_S);
    TEST_ASSERT(controller.cursors().delta_time() == "5.000 ms");

    // Desativa cursores (Off)
    controller.cursors().set_mode(0);
    TEST_ASSERT(controller.cursors().mode() == 0);
    TEST_ASSERT(!controller.cursors().valid());
}

} // namespace

TEST(CursorSystemTest, CursorVerticalMode) {
    test_cursor_vertical_mode();
}

TEST(CursorSystemTest, CursorHorizontalMode) {
    test_cursor_horizontal_mode();
}

TEST(CursorSystemTest, CursorCrosshairMode) {
    test_cursor_crosshair_mode();
}

TEST(CursorSystemTest, CursorTrackingModeSubsampleInterpolation) {
    test_cursor_tracking_mode_subsample_interpolation();
}

TEST(CursorSystemTest, CursorDeltaTimeZeroProtection) {
    test_cursor_delta_time_zero_protection();
}

TEST(CursorSystemTest, CursorTrackingGapAndOutOfBounds) {
    test_cursor_tracking_gap_and_out_of_bounds();
}

TEST(CursorSystemTest, OscilloscopeControllerCursorIntegration) {
    test_oscilloscope_controller_cursor_integration();
}

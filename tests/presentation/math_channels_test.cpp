#include <gtest/gtest.h>
#include <iostream>
#include <vector>
#include <cmath>
#include <numbers>
#include <cassert>
#include <string>
#include <stdexcept>
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

#include "hantek/dsp/math_channel.hpp"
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
        throw std::runtime_error("Assertion failed: " #cond " at line " + std::to_string(__LINE__)); \
    } \
} while(0)

#define TEST_ASSERT_NEAR(val, target, tol) do { \
    const double diff = std::abs(static_cast<double>(val) - static_cast<double>(target)); \
    TEST_ASSERT(std::isfinite(diff) && diff <= (tol)); \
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

// 1. Adição e subtração com mesma unidade física (V +/- V)
void test_math_addition_subtraction_same_units() {
    constexpr double rate = 10'000.0;
    constexpr size_t n = 1000;
    constexpr double TONE_HZ = 100.0;
    constexpr double A_PEAK_V = 5.0;
    constexpr double B_PEAK_V = 3.0;
    std::vector<float> a(n), b(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = i / rate;
        a[i] = static_cast<float>(A_PEAK_V * std::sin(2.0 * std::numbers::pi * TONE_HZ * t));
        b[i] = static_cast<float>(B_PEAK_V * std::sin(2.0 * std::numbers::pi * TONE_HZ * t));
    }

    // Adição: 5V + 3V = 8V de pico (16 Vpp)
    auto add_res = MathProcessor::compute(MathOperator::Add, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Volts);
    TEST_ASSERT(add_res.valid);
    TEST_ASSERT(add_res.status == MathStatus::Success);
    TEST_ASSERT(add_res.unit == PhysicalUnit::Volts);
    TEST_ASSERT(add_res.samples.size() == n);
    TEST_ASSERT_NEAR(add_res.statistics.vpp_volts, 16.0F, 0.2F);
    TEST_ASSERT_NEAR(add_res.statistics.max_volts, 8.0F, 0.1F);
    TEST_ASSERT_NEAR(add_res.statistics.min_volts, -8.0F, 0.1F);

    // Subtração: 5V - 3V = 2V de pico (4 Vpp)
    auto sub_res = MathProcessor::compute(MathOperator::Subtract, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Volts);
    TEST_ASSERT(sub_res.valid);
    TEST_ASSERT(sub_res.status == MathStatus::Success);
    TEST_ASSERT(sub_res.unit == PhysicalUnit::Volts);
    TEST_ASSERT(sub_res.samples.size() == n);
    TEST_ASSERT_NEAR(sub_res.statistics.vpp_volts, 4.0F, 0.1F);
    TEST_ASSERT_NEAR(sub_res.statistics.max_volts, 2.0F, 0.1F);
    TEST_ASSERT_NEAR(sub_res.statistics.min_volts, -2.0F, 0.1F);
}

// 2. Escalonamento automático de prefixos SI (Volts + Millivolts)
void test_math_prefix_scaling() {
    constexpr double rate = 1'000.0;
    constexpr size_t n = 100;
    constexpr float INPUT_A_V = 2.0F;
    constexpr float INPUT_B_MV = 500.0F;
    std::vector<float> a(n, INPUT_A_V);
    std::vector<float> b(n, INPUT_B_MV);

    // 2.0 V + 500 mV = 2.5 V
    auto res_add = MathProcessor::compute(MathOperator::Add, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Millivolts);
    TEST_ASSERT(res_add.valid);
    TEST_ASSERT(res_add.unit == PhysicalUnit::Volts);
    TEST_ASSERT_NEAR(res_add.statistics.mean_volts, 2.5F, 1e-4F);

    // 2.0 V - 500 mV = 1.5 V
    auto res_sub = MathProcessor::compute(MathOperator::Subtract, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Millivolts);
    TEST_ASSERT(res_sub.valid);
    TEST_ASSERT(res_sub.unit == PhysicalUnit::Volts);
    TEST_ASSERT_NEAR(res_sub.statistics.mean_volts, 1.5F, 1e-4F);
}

// 3. Rejeição semântica de unidades incompatíveis (V + A, V - bar)
void test_math_incompatible_units() {
    constexpr double rate = 1'000.0;
    constexpr int INPUT_SAMPLES = 50;
    std::vector<float> a(INPUT_SAMPLES, 1.0F);
    std::vector<float> b(INPUT_SAMPLES, 2.0F);

    // Soma de Tensão com Corrente: proibida fisicamente
    auto res_va = MathProcessor::compute(MathOperator::Add, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Amperes);
    TEST_ASSERT(!res_va.valid);
    TEST_ASSERT(res_va.status == MathStatus::IncompatibleUnits);
    TEST_ASSERT(!res_va.error_message.empty());

    // Subtração de Tensão com Pressão: proibida fisicamente
    auto res_vbar = MathProcessor::compute(MathOperator::Subtract, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Bar);
    TEST_ASSERT(!res_vbar.valid);
    TEST_ASSERT(res_vbar.status == MathStatus::IncompatibleUnits);
    TEST_ASSERT(!res_vbar.error_message.empty());
}

// 4. Multiplicação e propagação de potência (V * A -> Watts)
void test_math_multiplication_power_watts() {
    constexpr double rate = 10'000.0;
    constexpr size_t n = 1000;
    constexpr double TONE_HZ = 100.0;
    constexpr double PEAK_V = 10.0;
    constexpr double PEAK_A = 2.0;
    std::vector<float> v(n), i_arr(n);

    // Tensão 10 Vpk e corrente 2 Apk em fase: p(t) = 20 * sin^2(wt) Watts.
    for (size_t k = 0; k < n; ++k) {
        const double t = k / rate;
        v[k] = static_cast<float>(PEAK_V * std::sin(2.0 * std::numbers::pi * TONE_HZ * t));
        i_arr[k] = static_cast<float>(PEAK_A * std::sin(2.0 * std::numbers::pi * TONE_HZ * t));
    }

    auto p_res = MathProcessor::compute(MathOperator::Multiply, v, rate, PhysicalUnit::Volts, i_arr, rate, PhysicalUnit::Amperes);
    TEST_ASSERT(p_res.valid);
    TEST_ASSERT(p_res.status == MathStatus::Success);
    TEST_ASSERT(p_res.unit == PhysicalUnit::Watts);
    TEST_ASSERT(core::to_string(p_res.unit) == "W");

    // Potência de pico = 20 W, potência média = 10 W, potência mínima = 0 W
    TEST_ASSERT_NEAR(p_res.statistics.max_volts, 20.0F, 0.2F);
    TEST_ASSERT_NEAR(p_res.statistics.min_volts, 0.0F, 0.1F);
    TEST_ASSERT_NEAR(p_res.statistics.mean_volts, 10.0F, 0.2F);
}

// 5. Divisão e propagação de resistência (V / A -> Ohms)
void test_math_division_resistance_ohms() {
    constexpr double rate = 1'000.0;
    constexpr size_t n = 100;
    constexpr float INPUT_V = 12.0F;
    constexpr float INPUT_A = 3.0F;
    std::vector<float> v(n, INPUT_V);
    std::vector<float> i_arr(n, INPUT_A);

    auto r_res = MathProcessor::compute(MathOperator::Divide, v, rate, PhysicalUnit::Volts, i_arr, rate, PhysicalUnit::Amperes);
    TEST_ASSERT(r_res.valid);
    TEST_ASSERT(r_res.status == MathStatus::Success);
    TEST_ASSERT(r_res.unit == PhysicalUnit::Ohms);
    TEST_ASSERT(core::to_string(r_res.unit) == "Ω");
    // 12 V / 3 A = 4 Ω
    TEST_ASSERT_NEAR(r_res.statistics.mean_volts, 4.0F, 1e-4F);
}

// 6. Tratamento robusto de divisão por zero
void test_math_division_by_zero_handling() {
    constexpr double rate = 1'000.0;
    constexpr float NEAR_ZERO_DENOMINATOR_A = 0.00000001F;
    std::vector<float> a = {10.0F, 20.0F, 30.0F, 40.0F};
    std::vector<float> b = {2.0F, 0.0F, 5.0F,
                            NEAR_ZERO_DENOMINATOR_A};

    auto res = MathProcessor::compute(MathOperator::Divide, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Amperes);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.division_by_zero_occurred);
    TEST_ASSERT(res.status == MathStatus::ZeroDivisionWarning);
    TEST_ASSERT(res.unit == PhysicalUnit::Ohms);

    // Amostra 0 válida: 10 / 2 = 5
    TEST_ASSERT_NEAR(res.samples[0], 5.0F, 1e-4F);
    // Amostra 1: divisão por zero -> NaN
    TEST_ASSERT(std::isnan(res.samples[1]));
    // Amostra 2 válida: 30 / 5 = 6
    TEST_ASSERT_NEAR(res.samples[2], 6.0F, 1e-4F);
    // Amostra 3: denominador infinitesimal -> NaN
    TEST_ASSERT(std::isnan(res.samples[3]));

    b = {2.0F, std::numeric_limits<float>::infinity(), 5.0F, 1.0F};
    const auto gapped = MathProcessor::compute(MathOperator::Divide, a, rate, PhysicalUnit::Volts,
        b, rate, PhysicalUnit::Amperes);
    TEST_ASSERT(gapped.valid && !gapped.division_by_zero_occurred);
    TEST_ASSERT(std::isnan(gapped.samples[1]));
    TEST_ASSERT_NEAR(gapped.samples[2], 6.0F, 1e-4F);
}

// 7. Operador de inversão (-A)
void test_math_invert_operator() {
    constexpr double rate = 10'000.0;
    constexpr size_t n = 500;
    constexpr float RAMP_OFFSET_V = 250.0F;
    std::vector<float> a(n);
    for (size_t i = 0; i < n; ++i) {
        a[i] = static_cast<float>(i) - RAMP_OFFSET_V;
    }

    auto res = MathProcessor::compute(MathOperator::Invert, a, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.unit == PhysicalUnit::Volts);
    TEST_ASSERT(res.samples.size() == n);
    for (size_t i = 0; i < n; ++i) {
        TEST_ASSERT_NEAR(res.samples[i], -a[i], 1e-5F);
    }
}

// 8. Reamostragem e alinhamento temporal entre taxas distintas
void test_math_temporal_resampling_and_alignment() {
    constexpr double TONE_HZ = 50.0;
    // Canal A: 20 kSa/s, 1000 amostras (50 ms)
    constexpr double rate_a = 20'000.0;
    constexpr size_t n_a = 1000;
    std::vector<float> a(n_a);

    // Canal B: 10 kSa/s, 500 amostras (50 ms)
    constexpr double rate_b = 10'000.0;
    constexpr size_t n_b = 500;
    std::vector<float> b(n_b);

    // Ambas senoides idênticas de 50 Hz
    for (size_t i = 0; i < n_a; ++i) {
        const double t = i / rate_a;
        a[i] = static_cast<float>(std::sin(2.0 * std::numbers::pi * TONE_HZ * t));
    }
    for (size_t j = 0; j < n_b; ++j) {
        const double t = j / rate_b;
        b[j] = static_cast<float>(std::sin(2.0 * std::numbers::pi * TONE_HZ * t));
    }

    // A - B deve se anular (sinais idênticos interpolados)
    auto res = MathProcessor::compute(MathOperator::Subtract, a, rate_a, PhysicalUnit::Volts, b, rate_b, PhysicalUnit::Volts);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.samples.size() == n_a);
    TEST_ASSERT_NEAR(res.statistics.vpp_volts, 0.0F,
                     0.05F); // tolerância de interpolação linear

    constexpr double REFERENCE_RATE_HZ = 2000.0;
    constexpr double INTERPOLATED_SOURCE_RATE_HZ = 1000.0;
    const std::vector<float> x(5, 1.0F);
    const std::vector<float> y{2.0F, std::numeric_limits<float>::quiet_NaN(),
                               4.0F};
    const auto gapped = MathProcessor::compute(MathOperator::Add, x, REFERENCE_RATE_HZ, PhysicalUnit::Volts,
        y, INTERPOLATED_SOURCE_RATE_HZ, PhysicalUnit::Volts);
    TEST_ASSERT(gapped.valid && gapped.samples.size() == 5);
    TEST_ASSERT(gapped.samples[0] == 3.0F && gapped.samples[4] == 5.0F);
    TEST_ASSERT(std::isnan(gapped.samples[1]) && std::isnan(gapped.samples[2]) && std::isnan(gapped.samples[3]));
    TEST_ASSERT(!MathProcessor::compute(MathOperator::Add, x, REFERENCE_RATE_HZ, PhysicalUnit::Volts,
        y, INTERPOLATED_SOURCE_RATE_HZ, PhysicalUnit::Volts, std::numeric_limits<double>::quiet_NaN()).valid);

    const auto short_b = MathProcessor::compute(MathOperator::Add, x, REFERENCE_RATE_HZ, PhysicalUnit::Volts,
        y, REFERENCE_RATE_HZ, PhysicalUnit::Volts);
    TEST_ASSERT(short_b.valid && short_b.samples.size() == x.size());
    TEST_ASSERT(short_b.samples[0] == 3.0F && short_b.samples[2] == 5.0F);
    TEST_ASSERT(std::isnan(short_b.samples[3]) && std::isnan(short_b.samples[4]));
}

// 9. Cálculo das 20 medições automáticas sobre a série matemática derivada
void test_math_twenty_measurements_on_derived_series() {
    constexpr double rate = 50'000.0;
    constexpr size_t n = 2000;
    constexpr double PULSE_HZ = 100.0;
    constexpr float HIGH_V = 10.0F;
    constexpr float CURRENT_A = 2.0F;
    std::vector<float> v(n), i_arr(n);

    // Pulso quadrado de tensão de 0 a 10V (100 Hz, 50% duty)
    // Corrente constante de 2 A
    for (size_t k = 0; k < n; ++k) {
        const double t = k / rate;
        v[k] = std::sin(2.0 * std::numbers::pi * PULSE_HZ * t) >= 0.0 ? HIGH_V : 0.0F;
        i_arr[k] = CURRENT_A;
    }

    // P(t) = V(t) * I(t): pulso quadrado de potência de 0 a 20 W
    auto res = MathProcessor::compute(MathOperator::Multiply, v, rate, PhysicalUnit::Volts, i_arr, rate, PhysicalUnit::Amperes);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.unit == PhysicalUnit::Watts);

    const auto& s = res.statistics;
    TEST_ASSERT(s.valid);
    TEST_ASSERT(s.freq_valid);
    TEST_ASSERT(s.pulse_valid);

    // Medidas de nível do pulso em Watts
    TEST_ASSERT_NEAR(s.vpp_volts, 20.0F, 0.2F);
    TEST_ASSERT_NEAR(s.max_volts, 20.0F, 0.1F);
    TEST_ASSERT_NEAR(s.min_volts, 0.0F, 0.1F);
    TEST_ASSERT_NEAR(s.top_volts, 20.0F, 0.2F);
    TEST_ASSERT_NEAR(s.base_volts, 0.0F, 0.2F);
    TEST_ASSERT_NEAR(s.vamp_volts, 20.0F, 0.2F);
    TEST_ASSERT_NEAR(s.mean_volts, 10.0F, 0.5F);

    // Medidas temporais
    TEST_ASSERT_NEAR(s.estimated_freq_hz, 100.0F, 2.0F);
    TEST_ASSERT_NEAR(s.period_sec, 0.010F, 0.001F);
    TEST_ASSERT_NEAR(s.pos_duty_cycle, 50.0F, 2.0F);
}

// 10. Integração completa do canal matemático com OscilloscopeController
void test_oscilloscope_controller_math_integration() {
    presentation::OscilloscopeController controller;
    controller.stop(); // Isola canal simulado de fundo

    // Configura sondas: CH0 = Tensão 1X (Volts), CH1 = Pinça CC-65 (Amperes)
    controller.setChannelProbe(0, "1X (Direta)");
    controller.setChannelProbe(1, "Pinça CC-65 (10 mA/mV)");

    // Configura canal matemático: P = CH0 * CH1
    controller.math().set_channel_a(0);
    controller.math().set_channel_b(1);
    controller.math().set_operator(2); // Multiply
    controller.math().set_enabled(true);

    TEST_ASSERT(controller.math().enabled());
    TEST_ASSERT(controller.math().op() == 2);
    TEST_ASSERT(controller.math().channel_a() == 0);
    TEST_ASSERT(controller.math().channel_b() == 1);

    // Injeta lote de dados
    constexpr int CAPTURE_SAMPLES = 1000;
    constexpr double CAPTURE_RATE_HZ = 10'000.0;
    constexpr float INPUT_V = 12.0F;
    constexpr float INPUT_A = 2.5F;
    SampleBatch batch;
    batch.sample_rate_hz = CAPTURE_RATE_HZ;
    batch.time_quality = TimeQuality::HardwareClock;
    batch.channels[0].assign(CAPTURE_SAMPLES, INPUT_V);
    batch.channels[1].assign(CAPTURE_SAMPLES, INPUT_A);
    batch.transforms[0].unit = PhysicalUnit::Volts;
    batch.transforms[1].unit = PhysicalUnit::Amperes;

    bool notified = false;
    QObject::connect(&controller.math(), &hantek::presentation::MathEngine::resultUpdated, [&]() {
        notified = true;
    });

    controller.update_channel_measurements(batch);

    TEST_ASSERT(notified);
    TEST_ASSERT(controller.math().valid());
    TEST_ASSERT(controller.math().unit() == "W");

    auto samples = controller.math().samples();
    TEST_ASSERT(!samples.isEmpty());
    TEST_ASSERT_NEAR(samples[0], 30.0, 1e-3); // 12 * 2.5 = 30 W

    // Medição em Watts
    QString mean_power = controller.math().measurement("vmean");
    TEST_ASSERT(mean_power.contains("30.00 W") || mean_power.contains("30.0 W"));

    // Testa alteração para operação incompatível: CH0 + CH1 (V + A)
    controller.math().set_operator(0); // Add
    controller.update_channel_measurements(batch);
    TEST_ASSERT(!controller.math().valid());
    TEST_ASSERT(controller.math().status().contains("incompat"));
    TEST_ASSERT(controller.math().measurement("vmean") == "---");
}

// 11. Unidades derivadas adicionais (V * V -> V², V / V -> adimensional) e representação em string
void test_math_derived_units_volts_squared_and_ratio() {
    TEST_ASSERT(to_string(MathOperator::Multiply) == "A * B");

    constexpr double rate = 1'000.0;
    std::vector<float> a = {3.0F, 4.0F, 5.0F};
    std::vector<float> b = {2.0F, 2.0F, 2.0F};

    // V * V -> V² (VoltsSquared)
    auto res_v2 = MathProcessor::compute(MathOperator::Multiply, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res_v2.valid);
    TEST_ASSERT(res_v2.unit == PhysicalUnit::VoltsSquared);
    TEST_ASSERT(core::to_string(res_v2.unit) == "V²");
    TEST_ASSERT_NEAR(res_v2.samples[0], 6.0F, 1e-4F);
    TEST_ASSERT_NEAR(res_v2.samples[1], 8.0F, 1e-4F);
    TEST_ASSERT_NEAR(res_v2.samples[2], 10.0F, 1e-4F);

    // V / V -> Unitless (razão adimensional)
    auto res_ratio = MathProcessor::compute(MathOperator::Divide, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res_ratio.valid);
    TEST_ASSERT(res_ratio.unit == PhysicalUnit::Unitless);
    TEST_ASSERT_NEAR(res_ratio.samples[0], 1.5F, 1e-4F);
    TEST_ASSERT_NEAR(res_ratio.samples[1], 2.0F, 1e-4F);
    TEST_ASSERT_NEAR(res_ratio.samples[2], 2.5F, 1e-4F);
}

// 12. Proteção matemática contra overflow, singularidades e propagação de Inf
void test_math_nan_inf_protection() {
    constexpr double rate = 10'000.0;
    constexpr float FINITE_OVERFLOW_OPERAND_V = 1e38F;
    std::vector<float> a = {FINITE_OVERFLOW_OPERAND_V, std::numeric_limits<float>::infinity(), 5.0F,
                            10.0F};
    std::vector<float> b = {FINITE_OVERFLOW_OPERAND_V, 2.0F, 0.0F, -0.0F};

    // Multiplicação com overflow e Inf
    auto res_mul = MathProcessor::compute(MathOperator::Multiply, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res_mul.valid);
    TEST_ASSERT(std::isnan(res_mul.samples[0])); // 1e38 * 1e38 overflows float -> NaN protegido
    TEST_ASSERT(std::isnan(res_mul.samples[1])); // Inf * 2.0 -> NaN protegido
    TEST_ASSERT_NEAR(res_mul.samples[2], 0.0F, 1e-4F);
    TEST_ASSERT_NEAR(res_mul.samples[3], 0.0F, 1e-4F);

    // Divisão com singularidades e zeros
    auto res_div = MathProcessor::compute(MathOperator::Divide, a, rate, PhysicalUnit::Volts, b, rate, PhysicalUnit::Volts);
    TEST_ASSERT(res_div.valid);
    TEST_ASSERT(res_div.division_by_zero_occurred);
    TEST_ASSERT(std::isnan(res_div.samples[2])); // 5 / 0 -> NaN
    TEST_ASSERT(std::isnan(res_div.samples[3])); // 10 / -0 -> NaN

    // Verifica que as estatísticas foram calculadas sem quebrar ou conter Inf
    TEST_ASSERT(res_mul.statistics.valid);
    TEST_ASSERT(std::isfinite(res_mul.statistics.mean_volts));
}

void test_division_overflow_status() {
    constexpr int ALIGNED_RATE_HZ = 1000;
    constexpr int INTERPOLATED_NUMERATOR_RATE_HZ = 2000;
    constexpr float DIVISOR = 0.5F;
    const std::vector<float> input{std::numeric_limits<float>::max(), 1.0F};
    const std::vector<float> denominator{DIVISOR, DIVISOR};
    const auto aligned = MathProcessor::compute(MathOperator::Divide, input, ALIGNED_RATE_HZ, PhysicalUnit::Volts,
                                                denominator, ALIGNED_RATE_HZ, PhysicalUnit::Volts);
    const auto interpolated = MathProcessor::compute(
        MathOperator::Divide, input, INTERPOLATED_NUMERATOR_RATE_HZ, PhysicalUnit::Volts,
        denominator, ALIGNED_RATE_HZ, PhysicalUnit::Volts);
    const auto scalar = MathProcessor::compute_scalar(
        MathOperator::Divide, input, ALIGNED_RATE_HZ, PhysicalUnit::Volts, DIVISOR);
    for (const auto* result : {&aligned, &interpolated, &scalar}) {
        TEST_ASSERT(result->valid && result->samples.size() == 2);
        TEST_ASSERT(result->division_overflow_occurred && !result->division_by_zero_occurred);
        TEST_ASSERT(result->status == MathStatus::DivisionOverflowWarning && !result->error_message.empty());
        TEST_ASSERT(std::isnan(result->samples[0]));
        TEST_ASSERT_NEAR(result->samples[1], 2.0, 1e-6);
    }
}

void test_division_does_not_count_missing_numerator_as_zero_division() {
    const std::vector<float> input{std::numeric_limits<float>::quiet_NaN(),
                                   6.0F};
    const std::vector<float> aligned_divisor{0.0F, 2.0F};
    const std::vector<float> interpolated_divisor{0.0F, 4.0F};
    const auto aligned = MathProcessor::compute(MathOperator::Divide, input, 1000, PhysicalUnit::Volts,
                                                aligned_divisor, 1000, PhysicalUnit::Volts);
    const auto interpolated = MathProcessor::compute(MathOperator::Divide, input, 2000, PhysicalUnit::Volts,
                                                     interpolated_divisor, 1000, PhysicalUnit::Volts);
    for (const auto* result : {&aligned, &interpolated}) {
        TEST_ASSERT(result->valid && result->status == MathStatus::Success);
        TEST_ASSERT(!result->division_by_zero_occurred && !result->division_overflow_occurred);
        TEST_ASSERT(std::isnan(result->samples[0]) &&
                    result->samples[1] == 3.0F);
    }

    const std::span<const float> missing_only(input.data(), 1);
    const auto scalar_missing = MathProcessor::compute_scalar(
        MathOperator::Divide, missing_only, 1000, PhysicalUnit::Volts, 0.0F);
    TEST_ASSERT(scalar_missing.valid && scalar_missing.status == MathStatus::Success);
    TEST_ASSERT(std::isnan(scalar_missing.samples[0]) && !scalar_missing.statistics.valid);
    const auto scalar_mixed = MathProcessor::compute_scalar(
        MathOperator::Divide, input, 1000, PhysicalUnit::Volts, 0.0F);
    TEST_ASSERT(scalar_mixed.valid && scalar_mixed.status == MathStatus::ZeroDivisionWarning);
    TEST_ASSERT(std::isnan(scalar_mixed.samples[0]) && std::isnan(scalar_mixed.samples[1]));
}

void test_math_extreme_finite_amplitude() {
    const float maximum = std::numeric_limits<float>::max();
    const std::vector<float> samples{maximum, -maximum, std::numeric_limits<float>::quiet_NaN()};
    const auto math = MathProcessor::compute_scalar(
        MathOperator::Invert, samples, 1000, PhysicalUnit::Volts, 0.0F);
    const auto& stats = math.statistics;
    TEST_ASSERT(stats.valid && stats.rms_volts == maximum &&
                stats.mean_volts == 0.0F);
    TEST_ASSERT(stats.vpp_volts == 2.0 * maximum && stats.vamp_volts == stats.vpp_volts);
}

} // namespace

TEST(MathChannelsTest, MathAdditionSubtractionSameUnits) {
    test_math_addition_subtraction_same_units();
}

TEST(MathChannelsTest, MathPrefixScaling) {
    test_math_prefix_scaling();
}

TEST(MathChannelsTest, MathIncompatibleUnits) {
    test_math_incompatible_units();
}

TEST(MathChannelsTest, MathMultiplicationPowerWatts) {
    test_math_multiplication_power_watts();
}

TEST(MathChannelsTest, MathDivisionResistanceOhms) {
    test_math_division_resistance_ohms();
}

TEST(MathChannelsTest, MathDivisionByZeroHandling) {
    test_math_division_by_zero_handling();
}

TEST(MathChannelsTest, MathInvertOperator) {
    test_math_invert_operator();
}

TEST(MathChannelsTest, MathTemporalResamplingAndAlignment) {
    test_math_temporal_resampling_and_alignment();
}

TEST(MathChannelsTest, MathTwentyMeasurementsOnDerivedSeries) {
    test_math_twenty_measurements_on_derived_series();
}

TEST(MathChannelsTest, OscilloscopeControllerMathIntegration) {
    test_oscilloscope_controller_math_integration();
}

TEST(MathChannelsTest, MathDerivedUnitsVoltsSquaredAndRatio) {
    test_math_derived_units_volts_squared_and_ratio();
}

TEST(MathChannelsTest, MathNanInfProtection) {
    test_math_nan_inf_protection();
}

TEST(MathChannelsTest, DivisionOverflowStatus) {
    test_division_overflow_status();
}

TEST(MathChannelsTest, MathExtremeFiniteAmplitude) {
    test_math_extreme_finite_amplitude();
}

#include <gtest/gtest.h>
#include <cassert>
#include <iostream>
#include <vector>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <QCoreApplication>
#include "hantek/automotive/automotive_analyzer.hpp"
#include "hantek/automotive/catalog.hpp"
#include "hantek/core/amr_parser.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;
using namespace hantek::automotive;


namespace {
static constexpr double PI = 3.14159265358979323846;
constexpr double SECONDS_PER_MINUTE = 60.0;
constexpr double CKP_REVOLUTIONS = 2.0;
constexpr double CKP_60_2_TOOTH_POSITIONS = 60.0;
constexpr double CKP_60_2_PRESENT_TEETH = 58.0;
constexpr float INDUCTIVE_TOOTH_PEAK_V = 10.0F;

void test_ignition_secondary_synthetic() {
    std::cout << "[TEST] test_ignition_secondary_synthetic..." << std::endl;

    constexpr double SAMPLE_RATE_HZ = 100000.0;
    constexpr size_t WINDOW_SAMPLES = 2000;
    constexpr int DWELL_START_INDEX = 200;
    constexpr int FIRE_SAMPLE_INDEX = 500;
    constexpr float DWELL_LENGTH_SAMPLES = 300.0F;
    constexpr int BURN_END_INDEX = 650;
    constexpr int RING_END_INDEX = 750;
    constexpr double RING_PERIOD_SAMPLES = 25.0;
    std::vector<float> samples(WINDOW_SAMPLES, 0.0F);

    // Gerar disparo sintético em t = 5 ms (índice 500)
    // 1. Dwell de carga: 2 ms a 5 ms (índices 200 a 500)
    for (size_t i = DWELL_START_INDEX; i < FIRE_SAMPLE_INDEX; ++i) {
        samples[i] = -0.5F - 0.5F * static_cast<float>(i - DWELL_START_INDEX) / DWELL_LENGTH_SAMPLES;
    }

    // 2. Pico de disparo (15.0 kV) em idx 500
    samples[FIRE_SAMPLE_INDEX] = 15.0F;

    // 3. Patamar de queima (burn line): 1.5 ms (150 amostras, 1.8 kV)
    for (size_t i = FIRE_SAMPLE_INDEX + 1; i < BURN_END_INDEX; ++i) {
        samples[i] = 1.8F + 0.1F * std::sin(static_cast<float>(i) * 0.2F);
    }

    // 4. Oscilações amortecidas da bobina: 4 períodos
    for (size_t i = BURN_END_INDEX; i < RING_END_INDEX; ++i) {
        const auto offset = static_cast<double>(i - BURN_END_INDEX);
        const auto phase = 2.0 * PI * offset / RING_PERIOD_SAMPLES;
        samples[i] = static_cast<float>(2.0 * std::exp(-0.012 * offset) * std::sin(phase));
    }

    // Caso A: Polaridade Positiva
    auto diag_pos = AutomotiveAnalyzer::analyze_ignition(
        samples, SAMPLE_RATE_HZ, core::PhysicalUnit::Kilovolts, IgnitionPolarity::Positive);
    assert(diag_pos.valid);
    assert(diag_pos.polarity == IgnitionPolarity::Positive);
    assert(diag_pos.fire_peak_voltage >= 14.0 && diag_pos.fire_peak_voltage <= 16.5);
    assert(diag_pos.burn_time_ms >= 1.2 && diag_pos.burn_time_ms <= 1.8);
    assert(diag_pos.burn_voltage >= 1.5 && diag_pos.burn_voltage <= 2.2);
    assert(diag_pos.coil_oscillations >= 2);
    assert(diag_pos.unit == "kV");

    // Caso B: Polaridade Negativa (DIS canal invertido)
    std::vector<float> samples_neg = samples;
    for (auto &s : samples_neg) {
        s = -s;
    }

    auto diag_neg_auto = AutomotiveAnalyzer::analyze_ignition(
        samples_neg, SAMPLE_RATE_HZ, core::PhysicalUnit::Kilovolts, IgnitionPolarity::Auto);
    assert(diag_neg_auto.valid);
    assert(diag_neg_auto.polarity == IgnitionPolarity::Negative);
    assert(diag_neg_auto.fire_peak_voltage >= 14.0 && diag_neg_auto.fire_peak_voltage <= 16.5);
    assert(diag_neg_auto.burn_time_ms >= 1.2 && diag_neg_auto.burn_time_ms <= 1.8);

    std::cout << "  -> PASSED: Synthetic secondary ignition detected (Pos & Neg polarity)" << std::endl;
}

void test_ignition_secondary_real_amr(const std::filesystem::path& directory) {
    std::cout << "[TEST] test_ignition_secondary_real_amr..." << std::endl;
    const auto path = directory / "AM_IGNITION_S_SDPL.amr";
    auto doc = core::AmrParser::parse_file(path);
    assert(doc.has_value());
    assert(doc->channel_count >= 1);
    assert(!doc->channels[0].samples.empty());

    // Amostras do arquivo real
    const auto& ch0 = doc->channels[0].samples;
    double sample_rate = 100000.0;

    auto diag = AutomotiveAnalyzer::analyze_ignition(
        ch0, sample_rate, core::PhysicalUnit::Kilovolts, IgnitionPolarity::Auto);

    assert(diag.valid);
    assert(diag.fire_peak_voltage > 1.0);
    assert(diag.burn_time_ms > 0.3);
    assert(!diag.quality_assessment.empty());

    std::cout << "  -> PASSED: Real AMR secondary ignition analyzed: "
              << diag.format_report(0) << std::endl;
}

void test_crankshaft_pattern_detection() {
    std::cout << "[TEST] test_crankshaft_pattern_detection..." << std::endl;

    const double sample_rate = 50000.0; // 50 kSa/s
    const double target_rpm = 1200.0;
    const double rps = target_rpm / SECONDS_PER_MINUTE; // 20 rev/sec -> 50 ms por volta
    const double rev_samples = sample_rate / rps; // 2500 amostras por volta

    // Caso 1: Roda 60-2 Indutiva (58 dentes reais, 2 dentes ausentes)
    const size_t total_samples = static_cast<size_t>(rev_samples * CKP_REVOLUTIONS);
    std::vector<float> ckp_60_2(total_samples, 0.0F);
    const double tooth_period_samples = rev_samples / CKP_60_2_TOOTH_POSITIONS;

    for (size_t i = 0; i < total_samples; ++i) {
        double pos_in_rev = std::fmod(static_cast<double>(i), rev_samples);
        double tooth_index = pos_in_rev / tooth_period_samples;
        if (tooth_index >= CKP_60_2_PRESENT_TEETH) {
            // Falha de 2 dentes
            ckp_60_2[i] = 0.0F;
        } else {
            // Onda senoidal de dente indutivo (~ ±10V)
            double phase = 2.0 * PI * (tooth_index - std::floor(tooth_index));
            ckp_60_2[i] = INDUCTIVE_TOOTH_PEAK_V * std::sin(phase);
        }
    }

    auto diag_60_2 = AutomotiveAnalyzer::analyze_crankshaft(ckp_60_2, sample_rate);
    assert(diag_60_2.valid);
    assert(diag_60_2.missing_tooth_detected);
    assert(diag_60_2.detected_pattern == "60-2");
    assert(diag_60_2.sensor_type == "Indutivo (CA)");
    assert(std::abs(diag_60_2.engine_rpm - target_rpm) < 100.0);
    assert(diag_60_2.vpp_volts >= 15.0);

    // Caso 2: Roda 36-1 Hall (35 dentes reais, 1 dente ausente, nível 0 a 5V)
    const double target_rpm_hall = 1800.0;
    constexpr double CKP_36_1_TOOTH_POSITIONS = 36.0;
    constexpr double CKP_36_1_PRESENT_TEETH = 35.0;
    const double rps_hall = target_rpm_hall / SECONDS_PER_MINUTE;
    const double rev_samples_hall = sample_rate / rps_hall;
    const size_t total_samples_hall = static_cast<size_t>(rev_samples_hall * CKP_REVOLUTIONS);
    std::vector<float> ckp_36_1(total_samples_hall, 0.0F);
    const double tooth_samples_36 = rev_samples_hall / CKP_36_1_TOOTH_POSITIONS;

    for (size_t i = 0; i < total_samples_hall; ++i) {
        double pos_in_rev = std::fmod(static_cast<double>(i), rev_samples_hall);
        double tooth_index = pos_in_rev / tooth_samples_36;
        if (tooth_index >= CKP_36_1_PRESENT_TEETH) {
            ckp_36_1[i] = 0.0F; // Falha
        } else {
            double frac = tooth_index - std::floor(tooth_index);
            ckp_36_1[i] = (frac < 0.5) ? 5.0F : 0.0F; // Sinal digital Hall
        }
    }

    auto diag_36_1 = AutomotiveAnalyzer::analyze_crankshaft(ckp_36_1, sample_rate);
    assert(diag_36_1.valid);
    assert(diag_36_1.missing_tooth_detected);
    assert(diag_36_1.detected_pattern == "36-1");
    assert(diag_36_1.sensor_type == "Hall (Digital)");
    assert(std::abs(diag_36_1.engine_rpm - target_rpm_hall) < 150.0);

    std::cout << "  -> PASSED: 60-2 Inductive and 36-1 Hall pattern & RPM detection" << std::endl;
}

void test_ckp_cmp_correlation() {
    std::cout << "[TEST] test_ckp_cmp_correlation..." << std::endl;

    const double sample_rate = 50000.0;
    const double target_rpm = 1200.0;
    const double rps = target_rpm / SECONDS_PER_MINUTE;
    const double rev_samples = sample_rate / rps; // 2500 amostras por volta
    const size_t total_samples = static_cast<size_t>(rev_samples * CKP_REVOLUTIONS);

    std::vector<float> ckp(total_samples, 0.0F);
    std::vector<float> cmp(total_samples, 0.0F);
    const double tooth_period_samples = rev_samples / CKP_60_2_TOOTH_POSITIONS;

    // Gerar CKP 60-2
    for (size_t i = 0; i < total_samples; ++i) {
        double pos = std::fmod(static_cast<double>(i), rev_samples);
        double tooth = pos / tooth_period_samples;
        if (tooth < CKP_60_2_PRESENT_TEETH) {
            double phase = 2.0 * PI * (tooth - std::floor(tooth));
            ckp[i] = INDUCTIVE_TOOTH_PEAK_V * std::sin(phase);
        }
    }

    // Gerar sinal CMP: borda positiva na metade da volta (180 graus de virabrequim)
    const size_t cmp_switch_idx = static_cast<size_t>(rev_samples * 0.5);
    for (size_t i = cmp_switch_idx; i < total_samples; ++i) {
        cmp[i] = 5.0F;
    }

    auto corr = AutomotiveAnalyzer::correlate_ckp_cmp(ckp, cmp, sample_rate, 0, 1);
    assert(corr.valid);
    assert(corr.ckp_channel == 0);
    assert(corr.cmp_channel == 1);
    assert(corr.phase_offset_deg >= 0.0 && corr.phase_offset_deg <= 720.0);
    assert(corr.tooth_offset >= 0 && corr.tooth_offset <= 60);
    assert(corr.in_tolerance);

    std::cout << "  -> PASSED: CKP x CMP phase correlation (" << corr.phase_offset_deg
              << "°, " << corr.tooth_offset << " teeth)" << std::endl;
}

void test_injector_synthetic() {
    std::cout << "[TEST] test_injector_synthetic..." << std::endl;

    constexpr double SAMPLE_RATE_HZ = 50000.0;
    constexpr size_t WINDOW_SAMPLES = 2000;
    constexpr float SUPPLY_V = 13.8F;
    constexpr int INJECTION_START_INDEX = 250;
    constexpr int CUTOFF_SAMPLE_INDEX = 400;
    constexpr float INJECTION_LENGTH_SAMPLES = 150.0F;
    std::vector<float> v_inj(WINDOW_SAMPLES, SUPPLY_V);
    std::vector<float> i_inj(WINDOW_SAMPLES, 0.0F);

    // Injeção de 3.0 ms começando em t = 5 ms (idx 250)
    // 3.0 ms = 150 amostras (idx 250 a 400)
    for (size_t i = INJECTION_START_INDEX; i < CUTOFF_SAMPLE_INDEX; ++i) {
        v_inj[i] = 0.8F; // Transistor saturação terra
        i_inj[i] =
            1.2F * static_cast<float>(i - INJECTION_START_INDEX) / INJECTION_LENGTH_SAMPLES; // Rampa de corrente
    }

    // Pico indutivo de corte (flyback spike): 70.0V
    v_inj[CUTOFF_SAMPLE_INDEX] = 70.0F;
    v_inj[CUTOFF_SAMPLE_INDEX + 1] = 45.0F;
    v_inj[CUTOFF_SAMPLE_INDEX + 2] = 20.0F;

    auto diag = AutomotiveAnalyzer::analyze_injector(v_inj, SAMPLE_RATE_HZ, i_inj);
    assert(diag.valid);
    assert(std::abs(diag.injection_time_ms - 3.0) < 0.2);
    assert(diag.flyback_voltage_v >= 65.0);
    assert(std::abs(diag.supply_voltage_v - 13.8) < 1.0);
    assert(std::abs(diag.peak_current_a - 1.2) < 0.1);

}

void test_injector_real_amr(const std::filesystem::path& directory) {
    const auto path = directory / "AM_ACTUATORS_IP_IVC.amr";
    auto doc = core::AmrParser::parse_file(path);
    assert(doc.has_value());
    assert(doc->channel_count >= 1);
    auto diag_real = AutomotiveAnalyzer::analyze_injector(
        doc->channels[0].samples, 100000.0);
    assert(diag_real.valid);
    assert(diag_real.injection_time_ms > 0.5 && diag_real.injection_time_ms < 15.0);
    assert(diag_real.flyback_voltage_v > 20.0);
    std::cout << "  -> PASSED: Real AMR injector analyzed: " << diag_real.format_report(0) << std::endl;
}

void test_quality_and_edge_cases() {
    std::cout << "[TEST] test_quality_and_edge_cases..." << std::endl;

    // 1. Buffer insuficiente
    std::vector<float> small(10, 1.0F);
    auto diag_small = AutomotiveAnalyzer::analyze_ignition(small, 10000.0);
    assert(!diag_small.valid);
    assert(diag_small.quality_assessment.find("insuficiente") != std::string::npos);

    // 2. Sinal com clipping / saturação
    std::vector<float> clipped(500, 20.0F);
    clipped[100] = 20.0F; // Saturação
    auto diag_clip = AutomotiveAnalyzer::analyze_crankshaft(clipped, 10000.0);
    assert(!diag_clip.valid);
    assert(diag_clip.quality_assessment.find("saturação") != std::string::npos ||
           diag_clip.quality_assessment.find("insuficiente") != std::string::npos);

    // 3. Roda fônica sem falha (senoide regular pura)
    std::vector<float> reg_wheel(1000);
    for (size_t i = 0; i < 1000; ++i) {
        reg_wheel[i] = 5.0F * std::sin(static_cast<float>(i) * 0.3F);
    }
    auto diag_no_missing = AutomotiveAnalyzer::analyze_crankshaft(reg_wheel, 20000.0);
    assert(!diag_no_missing.valid);
    assert(!diag_no_missing.missing_tooth_detected);

    std::cout << "  -> PASSED: Explicit rejection on insufficient data, clipping & regular wheel" << std::endl;
}

void test_oscilloscope_controller_automotive_integration() {
    std::cout << "[TEST] test_oscilloscope_controller_automotive_integration..." << std::endl;

    presentation::OscilloscopeController controller;

    // Aplicar procedimento de catálogo
    bool applied = controller.applyProcedure("PROC_IGN_PRI_VI");
    (void)applied;
    assert(applied);
    assert(controller.active_procedure_id() == "PROC_IGN_PRI_VI");

    controller.stop();
    core::SampleBatch batch;
    batch.sample_rate_hz = 20'000.0;
    batch.time_quality = core::TimeQuality::HardwareClock;
    for (size_t i = 0; i < 1000; ++i) {
        const auto sample = 5.0F * std::sin(static_cast<float>(i) * 0.3F);
        batch.channels[0].push_back(sample);
        batch.channels[1].push_back(-sample);
    }
    controller.update_channel_measurements(batch);

    // Executar análise de ignição via Q_INVOKABLE
    auto ign_map = controller.automotive().runIgnitionAnalysis(0, 0);
    assert(ign_map.contains("valid"));
    assert(ign_map.contains("report"));
    assert(!controller.diagnostic_text().isEmpty());

    // Executar análise de sensor de rotação via Q_INVOKABLE
    auto ckp_map = controller.automotive().runCrankshaftAnalysis(0);
    assert(ckp_map.contains("valid"));
    assert(ckp_map.contains("detected_pattern"));

    // Executar correlação CKP x CMP via Q_INVOKABLE
    auto corr_map = controller.automotive().runCkpCmpCorrelation(0, 1);
    assert(corr_map.contains("valid"));
    assert(corr_map.contains("phase_offset_deg"));

    // Executar análise de injetor via Q_INVOKABLE
    auto inj_map = controller.automotive().runInjectorAnalysis(0, -1);
    assert(inj_map.contains("valid"));
    assert(inj_map.contains("injection_time_ms"));

    std::cout << "  -> PASSED: OscilloscopeController automotive invokables integrated cleanly" << std::endl;
}

} // namespace

TEST(AutomotiveAnalyzerTest, IgnitionSecondarySynthetic) {
    test_ignition_secondary_synthetic();
}

TEST(AutomotiveAnalyzerTest, CrankshaftPatternDetection) {
    test_crankshaft_pattern_detection();
}

TEST(AutomotiveAnalyzerTest, CkpCmpCorrelation) {
    test_ckp_cmp_correlation();
}

TEST(AutomotiveAnalyzerTest, InjectorSynthetic) {
    test_injector_synthetic();
}

TEST(AutomotiveAnalyzerTest, QualityAndEdgeCases) {
    test_quality_and_edge_cases();
}

TEST(AutomotiveAnalyzerTest, OscilloscopeControllerAutomotiveIntegration) {
    test_oscilloscope_controller_automotive_integration();
}

TEST(AutomotiveAnalyzerTest, IgnitionSecondaryRealAmr) {
    if (const char* dir = std::getenv("LIBRESCOPE_VENDOR_WFM_DIR")) {
        test_ignition_secondary_real_amr(std::filesystem::path(dir));
    } else {
        GTEST_SKIP() << "LIBRESCOPE_VENDOR_WFM_DIR not set";
    }
}

TEST(AutomotiveAnalyzerTest, InjectorRealAmr) {
    if (const char* dir = std::getenv("LIBRESCOPE_VENDOR_WFM_DIR")) {
        test_injector_real_amr(std::filesystem::path(dir));
    } else {
        GTEST_SKIP() << "LIBRESCOPE_VENDOR_WFM_DIR not set";
    }
}

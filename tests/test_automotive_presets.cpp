#include <iostream>
#include <cassert>
#include <filesystem>
#include <cmath>
#include "hantek/automotive/preset_database.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"
#include "hantek/core/amr_parser.hpp"

using namespace hantek;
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

} // namespace

void test_all_presets_and_categories() {
    const auto& presets = PresetDatabase::get_all_presets();
    TEST_ASSERT(!presets.empty());
    TEST_ASSERT(presets.size() >= 10);

    auto ign = PresetDatabase::get_by_category(DiagnosticCategory::Ignition);
    TEST_ASSERT(!ign.empty());
    for (const auto& p : ign) {
        TEST_ASSERT(p.category == DiagnosticCategory::Ignition);
    }

    auto can = PresetDatabase::get_by_category(DiagnosticCategory::CommunicationBus);
    TEST_ASSERT(!can.empty());

    auto act = PresetDatabase::get_by_category(DiagnosticCategory::Actuators);
    TEST_ASSERT(!act.empty());

    auto sen = PresetDatabase::get_by_category(DiagnosticCategory::Sensors);
    TEST_ASSERT(!sen.empty());
}

void test_preset_lookup() {
    auto can_preset = PresetDatabase::find_by_id("BUS_CAN_HIGH_LOW");
    TEST_ASSERT(can_preset.has_value());
    TEST_ASSERT(can_preset->name == "Rede CAN Bus (CAN-High + CAN-Low)");
    TEST_ASSERT(can_preset->recommended_channels == 2);
    TEST_ASSERT(can_preset->recommended_rate == core::SampleRateCode::Rate_2_4MSa);

    auto bad_preset = PresetDatabase::find_by_id("NON_EXISTENT_PRESET_999");
    TEST_ASSERT(!bad_preset.has_value());
}

void test_preset_reference_waveforms_exist_and_parse() {
    const auto& presets = PresetDatabase::get_all_presets();

    size_t verified_count = 0;
    for (const auto& p : presets) {
        if (!p.reference_wfm_path.empty() && std::filesystem::exists(p.reference_wfm_path)) {
            auto doc = core::AmrParser::parse_file(p.reference_wfm_path);
            TEST_ASSERT(doc.has_value());
            TEST_ASSERT(doc->channel_count >= 1);
            TEST_ASSERT(doc->points_per_channel > 0);
            ++verified_count;
        }
    }
    if (verified_count == 0 && !std::filesystem::exists("Hantek1008C/Auto/wfm")) {
        std::cout << "[SKIPPED: proprietary reference AMR folder not present in CI] ";
        return;
    }
    // Verifica que pelo menos os principais arquivos de referência foram lidos e validados
    TEST_ASSERT(verified_count >= 4);
}

void test_secondary_ignition_analysis() {
    const std::string file_path = "Hantek1008C/Auto/wfm/AM_IGNITION_S_SDPL.amr";
    std::vector<float> voltage_samples;
    double dt = 1.0 / 100'000.0; // 100 kSa/s típico
    double volt_div = 1.25;      // 1.25 V/div (10 V span em 8 divisões)

    if (std::filesystem::exists(file_path)) {
        auto doc = core::AmrParser::parse_file(file_path);
        TEST_ASSERT(doc.has_value());
        TEST_ASSERT(doc->channel_count >= 1);
        TEST_ASSERT(!doc->channels[0].samples.empty());
        voltage_samples = doc->channels[0].samples;
        double span = doc->channels[0].calibration.max_voltage - doc->channels[0].calibration.min_voltage;
        if (span > 0.0) {
            volt_div = span / 8.0;
        }
    } else {
        // Gera forma de onda sintética de ignição secundária com física automotiva realista:
        // 1. Linha de repouso (100 amostras)
        // 2. Disparo de pico de ionização (spark breakdown spike) até 15 kV (10 amostras)
        // 3. Ringing inicial do arco elétrico (50 amostras)
        // 4. Linha de queima (burn line) mantida a ~1.5 kV durante 1.5 ms (150 amostras)
        // 5. Colapso do campo magnético e oscilações da bobina (100 amostras)
        voltage_samples.resize(600, 0.0f);
        size_t idx = 100;
        // Pico de disparo
        for (size_t i = 0; i < 10; ++i) {
            voltage_samples[idx + i] = static_cast<float>(i) * 1500.0f;
        }
        idx += 10;
        // Ringing
        for (size_t i = 0; i < 50; ++i) {
            float decay = std::exp(-static_cast<float>(i) * 0.1f);
            voltage_samples[idx + i] = 1500.0f + std::sin(static_cast<float>(i)) * 3000.0f * decay;
        }
        idx += 50;
        // Linha de queima (burn line ~ 1.5 kV)
        for (size_t i = 0; i < 150; ++i) {
            voltage_samples[idx + i] = 1500.0f + (static_cast<float>(i) * 2.0f);
        }
        idx += 150;
        // Fim de queima e oscilação de bobina
        for (size_t i = 0; i < 100; ++i) {
            float decay = std::exp(-static_cast<float>(i) * 0.05f);
            voltage_samples[idx + i] = std::sin(static_cast<float>(i) * 0.5f) * 2500.0f * decay;
        }
    }

    auto res = IgnitionAnalyzer::analyze_secondary(voltage_samples, dt, volt_div);

    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.fire_peak_voltage > 0.0);
    TEST_ASSERT(res.burn_time_seconds > 0.0);

    std::string diag = res.format_diagnosis(1);
    TEST_ASSERT(!diag.empty());
    TEST_ASSERT(diag.find("CH1 Automotive: FIRE=") != std::string::npos);
    TEST_ASSERT(diag.find("BURN VOLT=") != std::string::npos);
    TEST_ASSERT(diag.find("BURN TIME=") != std::string::npos);
}

int main() {
    std::cout << "=== Hantek 1008C - Automotive Preset Database Tests ===\n";

    run_test("All Presets and Category Filtering", test_all_presets_and_categories);
    run_test("Preset Lookup by Identifier", test_preset_lookup);
    run_test("Reference Waveform Loading & Validation", test_preset_reference_waveforms_exist_and_parse);
    run_test("Secondary Ignition Waveform Analysis", test_secondary_ignition_analysis);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All Automotive Preset tests passed successfully!\n";
    return 0;
}

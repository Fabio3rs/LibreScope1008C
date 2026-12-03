#include <gtest/gtest.h>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "hantek/automotive/ignition_analyzer.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/core/amr_parser.hpp"
#include "support/test_paths.hpp"

using namespace hantek;
using namespace hantek::automotive;

TEST(AutomotivePresetsTest, AllPresetsAndCategories) {
    const auto& presets = PresetDatabase::get_all_presets();
    ASSERT_FALSE(presets.empty());
    EXPECT_GE(presets.size(), 10U);

    auto ign = PresetDatabase::get_by_category(DiagnosticCategory::Ignition);
    ASSERT_FALSE(ign.empty());
    for (const auto& p : ign) {
        EXPECT_EQ(p.category, DiagnosticCategory::Ignition);
    }

    EXPECT_FALSE(PresetDatabase::get_by_category(DiagnosticCategory::CommunicationBus).empty());
    EXPECT_FALSE(PresetDatabase::get_by_category(DiagnosticCategory::Actuators).empty());
    EXPECT_FALSE(PresetDatabase::get_by_category(DiagnosticCategory::Sensors).empty());
}

TEST(AutomotivePresetsTest, PresetLookup) {
    auto can_preset = PresetDatabase::find_by_id("BUS_CAN_HIGH_LOW");
    ASSERT_TRUE(can_preset.has_value());
    EXPECT_EQ(can_preset->name, "Rede CAN Bus (CAN-High + CAN-Low)");
    EXPECT_EQ(can_preset->recommended_channels, 2);
    EXPECT_EQ(can_preset->recommended_rate, core::SampleRateCode::Rate_2_4MSa);

    auto bad_preset = PresetDatabase::find_by_id("NON_EXISTENT_PRESET_999");
    EXPECT_FALSE(bad_preset.has_value());
}

TEST(AutomotivePresetsTest, ReferenceWaveformsExistAndParse) {
    const auto& presets = PresetDatabase::get_all_presets();
    const auto wfm_dir = test::source_dir() / "Hantek1008C/Auto/wfm";
    if (!std::filesystem::exists(wfm_dir)) {
        GTEST_SKIP() << "Proprietary reference AMR folder not present";
    }

    size_t verified_count = 0;
    for (const auto& p : presets) {
        if (!p.reference_wfm_path.empty()) {
            const auto full_path = test::source_dir() / p.reference_wfm_path;
            if (std::filesystem::exists(full_path)) {
                auto doc = core::AmrParser::parse_file(full_path.string());
                ASSERT_TRUE(doc.has_value());
                EXPECT_GE(doc->channel_count, 1);
                EXPECT_GT(doc->points_per_channel, 0U);
                ++verified_count;
            }
        }
    }
    EXPECT_GE(verified_count, 4U);
}

TEST(AutomotivePresetsTest, SecondaryIgnitionAnalysis) {
    constexpr double SAMPLE_RATE_HZ = 100'000.0;
    constexpr double FALLBACK_VOLTS_PER_DIV = 1.25;
    const auto file_path = test::source_dir() / "Hantek1008C/Auto/wfm/AM_IGNITION_S_SDPL.amr";
    std::vector<float> voltage_samples;
    double dt = 1.0 / SAMPLE_RATE_HZ;
    double volt_div = FALLBACK_VOLTS_PER_DIV;

    if (std::filesystem::exists(file_path)) {
        auto doc = core::AmrParser::parse_file(file_path.string());
        ASSERT_TRUE(doc.has_value());
        EXPECT_GE(doc->channel_count, 1);
        ASSERT_FALSE(doc->channels[0].samples.empty());
        voltage_samples = doc->channels[0].samples;
        double span = doc->channels[0].calibration.max_voltage - doc->channels[0].calibration.min_voltage;
        if (span > 0.0) {
            constexpr double VERTICAL_DIVISIONS = 8.0;
            volt_div = span / VERTICAL_DIVISIONS;
        }
    } else {
        constexpr int WINDOW_SAMPLES = 600;
        constexpr int FIRING_START_SAMPLE = 100;
        constexpr int FIRING_RAMP_SAMPLES = 10;
        constexpr float FIRING_RAMP_STEP_V = 1500.0F;
        constexpr int INITIAL_RINGING_SAMPLES = 50;
        constexpr float INITIAL_RINGING_DECAY_PER_SAMPLE = 0.1F;
        constexpr float INITIAL_RINGING_BASELINE_V = 1500.0F;
        constexpr float INITIAL_RINGING_AMPLITUDE_V = 3000.0F;
        constexpr int BURN_SAMPLES = 150;
        constexpr float BURN_BASELINE_V = 1500.0F;
        constexpr float BURN_RAMP_STEP_V = 2.0F;
        constexpr int FINAL_RINGING_SAMPLES = 100;
        constexpr float FINAL_RINGING_DECAY_PER_SAMPLE = 0.05F;
        constexpr float FINAL_RINGING_PHASE_STEP_RAD = 0.5F;
        constexpr float FINAL_RINGING_AMPLITUDE_V = 2500.0F;
        voltage_samples.resize(WINDOW_SAMPLES, 0.0F);
        size_t idx = FIRING_START_SAMPLE;
        for (size_t i = 0; i < FIRING_RAMP_SAMPLES; ++i) {
            voltage_samples[idx + i] = static_cast<float>(i) * FIRING_RAMP_STEP_V;
        }
        idx += FIRING_RAMP_SAMPLES;
        for (size_t i = 0; i < INITIAL_RINGING_SAMPLES; ++i) {
            float decay = std::exp(-static_cast<float>(i) * INITIAL_RINGING_DECAY_PER_SAMPLE);
            voltage_samples[idx + i] =
                INITIAL_RINGING_BASELINE_V + std::sin(static_cast<float>(i)) * INITIAL_RINGING_AMPLITUDE_V * decay;
        }
        idx += INITIAL_RINGING_SAMPLES;
        for (size_t i = 0; i < BURN_SAMPLES; ++i) {
            voltage_samples[idx + i] = BURN_BASELINE_V + (static_cast<float>(i) * BURN_RAMP_STEP_V);
        }
        idx += BURN_SAMPLES;
        for (size_t i = 0; i < FINAL_RINGING_SAMPLES; ++i) {
            float decay = std::exp(-static_cast<float>(i) * FINAL_RINGING_DECAY_PER_SAMPLE);
            voltage_samples[idx + i] =
                std::sin(static_cast<float>(i) * FINAL_RINGING_PHASE_STEP_RAD) * FINAL_RINGING_AMPLITUDE_V * decay;
        }
    }

    auto res = IgnitionAnalyzer::analyze_secondary(voltage_samples, dt, volt_div);
    ASSERT_TRUE(res.valid);
    EXPECT_GT(res.fire_peak_voltage, 0.0);
    EXPECT_GT(res.burn_time_seconds, 0.0);

    std::string diag = res.format_diagnosis(1);
    EXPECT_FALSE(diag.empty());
    EXPECT_NE(diag.find("CH1 Automotive: FIRE="), std::string::npos);
    EXPECT_NE(diag.find("BURN VOLT="), std::string::npos);
    EXPECT_NE(diag.find("BURN TIME="), std::string::npos);
}

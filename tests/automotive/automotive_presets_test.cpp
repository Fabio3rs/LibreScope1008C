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
    const auto file_path = test::source_dir() / "Hantek1008C/Auto/wfm/AM_IGNITION_S_SDPL.amr";
    std::vector<float> voltage_samples;
    double dt = 1.0 / 100'000.0;
    double volt_div = 1.25;

    if (std::filesystem::exists(file_path)) {
        auto doc = core::AmrParser::parse_file(file_path.string());
        ASSERT_TRUE(doc.has_value());
        EXPECT_GE(doc->channel_count, 1);
        ASSERT_FALSE(doc->channels[0].samples.empty());
        voltage_samples = doc->channels[0].samples;
        double span = doc->channels[0].calibration.max_voltage - doc->channels[0].calibration.min_voltage;
        if (span > 0.0) {
            volt_div = span / 8.0;
        }
    } else {
        voltage_samples.resize(600, 0.0F);
        size_t idx = 100;
        for (size_t i = 0; i < 10; ++i) {
            voltage_samples[idx + i] = static_cast<float>(i) * 1500.0F;
        }
        idx += 10;
        for (size_t i = 0; i < 50; ++i) {
            float decay = std::exp(-static_cast<float>(i) * 0.1F);
            voltage_samples[idx + i] =
                1500.0F + std::sin(static_cast<float>(i)) * 3000.0F * decay;
        }
        idx += 50;
        for (size_t i = 0; i < 150; ++i) {
            voltage_samples[idx + i] = 1500.0F + (static_cast<float>(i) * 2.0F);
        }
        idx += 150;
        for (size_t i = 0; i < 100; ++i) {
            float decay = std::exp(-static_cast<float>(i) * 0.05F);
            voltage_samples[idx + i] =
                std::sin(static_cast<float>(i) * 0.5F) * 2500.0F * decay;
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

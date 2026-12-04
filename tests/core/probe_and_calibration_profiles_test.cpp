#include <gtest/gtest.h>
#include <bit>
#include <cstdint>
#include <string>

#include "hantek/calibration/probe_profile.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/core/types.hpp"
#include "hantek/protocol/calibration.hpp"
#include "hantek/protocol/packets.hpp"

using namespace hantek::calibration;
using namespace hantek::core;

TEST(ProbeAndCalibrationProfilesTest, ProbeCatalogAndSpecs) {
    const auto& catalog = standard_probes();
    EXPECT_GE(catalog.size(), 10U);

    auto p1x = get_standard_probe(ProbeType::Voltage1X);
    EXPECT_EQ(p1x.scale_factor, 1.0F);
    EXPECT_EQ(p1x.unit, PhysicalUnit::Volts);
    EXPECT_FALSE(p1x.is_current_clamp);
    EXPECT_FALSE(p1x.is_high_voltage);

    auto p10x = get_standard_probe(ProbeType::Voltage10X);
    EXPECT_EQ(p10x.scale_factor, 10.0F);
    EXPECT_EQ(p10x.unit, PhysicalUnit::Volts);

    auto p20x = get_standard_probe(ProbeType::Voltage20X);
    EXPECT_EQ(p20x.scale_factor, 20.0F);
    EXPECT_EQ(p20x.unit, PhysicalUnit::Volts);
    EXPECT_EQ(p20x.max_physical_range, 400.0F);

    auto cc65_10 = get_standard_probe(ProbeType::CurrentClamp_CC65_10mA);
    EXPECT_EQ(cc65_10.scale_factor, 10.0F);
    EXPECT_EQ(cc65_10.unit, PhysicalUnit::Amperes);
    EXPECT_TRUE(cc65_10.is_current_clamp);

    auto cc65_100 = get_standard_probe(ProbeType::CurrentClamp_CC65_100mA);
    EXPECT_EQ(cc65_100.scale_factor, 100.0F);
    EXPECT_EQ(cc65_100.unit, PhysicalUnit::Amperes);
    EXPECT_TRUE(cc65_100.is_current_clamp);

    auto cc650_1a = get_standard_probe(ProbeType::CurrentClamp_CC650_1A);
    EXPECT_EQ(cc650_1a.scale_factor, 1000.0F);
    EXPECT_EQ(cc650_1a.unit, PhysicalUnit::Amperes);
    EXPECT_TRUE(cc650_1a.is_current_clamp);

    auto ht25 = get_standard_probe(ProbeType::SecondaryIgnition_HT25);
    EXPECT_EQ(ht25.scale_factor, 10000.0F);
    EXPECT_EQ(ht25.unit, PhysicalUnit::Kilovolts);
    EXPECT_TRUE(ht25.is_high_voltage);

    EXPECT_EQ(probe_type_from_string("1X"), ProbeType::Voltage1X);
    EXPECT_EQ(probe_type_from_string("10X"), ProbeType::Voltage10X);
    EXPECT_EQ(probe_type_from_string("20:1"), ProbeType::Voltage20X);
    EXPECT_EQ(probe_type_from_string("cc65-100"), ProbeType::CurrentClamp_CC65_100mA);
    EXPECT_EQ(probe_type_from_string("ht25"), ProbeType::SecondaryIgnition_HT25);
}

TEST(ProbeAndCalibrationProfilesTest, DirectPhysicalTransformPipeline) {
    auto prof_1x = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    EXPECT_NEAR(prof_1x.raw_to_physical(2048), 0.0F, 1e-4F);
    EXPECT_NEAR(prof_1x.raw_to_physical(2548), 5.0F, 1e-4F);
    EXPECT_NEAR(prof_1x.raw_to_physical(1548), -5.0F, 1e-4F);

    auto prof_10x = CalibrationProfile::make_nominal(1, VoltageRange::Range_20V, ProbeType::Voltage10X);
    EXPECT_NEAR(prof_10x.raw_to_physical(2048), 0.0F, 1e-4F);
    EXPECT_NEAR(prof_10x.raw_to_physical(2548), 50.0F, 1e-3F);

    auto prof_20x = CalibrationProfile::make_nominal(2, VoltageRange::Range_20V, ProbeType::Voltage20X);
    EXPECT_NEAR(prof_20x.raw_to_physical(2548), 100.0F, 1e-3F);
    EXPECT_NEAR(prof_20x.raw_to_physical(3548), 300.0F, 1e-3F);

    auto prof_inv = CalibrationProfile::make_nominal(3, VoltageRange::Range_20V, ProbeType::Voltage1X, true);
    EXPECT_NEAR(prof_inv.raw_to_physical(2548), -5.0F, 1e-4F);
    EXPECT_NEAR(prof_inv.raw_to_physical(1548), 5.0F, 1e-4F);

    auto prof_clamp = CalibrationProfile::make_nominal(4, VoltageRange::Range_400mV, ProbeType::CurrentClamp_CC65_100mA);
    EXPECT_NEAR(prof_clamp.raw_to_physical(2048 + 250), 5.0F, 1e-3F);

    constexpr float CLAMP_ZERO_OFFSET_A = -0.30F;
    prof_clamp.user_zero_offset = CLAMP_ZERO_OFFSET_A;
    EXPECT_NEAR(prof_clamp.raw_to_physical(2048 + 250), 4.70F, 1e-3F);
    EXPECT_NEAR(prof_clamp.raw_to_physical(2048), -0.30F, 1e-3F);

    auto prof_sec = CalibrationProfile::make_nominal(5, VoltageRange::Range_2V5, ProbeType::SecondaryIgnition_HT25);
    EXPECT_NEAR(prof_sec.raw_to_physical(2048 + 1200), 15000.0F, 1e-1F);
}

TEST(ProbeAndCalibrationProfilesTest, InverseTransformAndTriggerMapping) {
    constexpr float TRIGGER_LEVEL_1X_V = 5.0F;
    constexpr float TRIGGER_LEVEL_20X_V = 60.0F;
    constexpr float CLAMP_TRIGGER_LEVEL_A = 12.0F;
    constexpr float ABOVE_ADC_RANGE_TRIGGER_V = 35.0F;
    constexpr float BELOW_ADC_RANGE_TRIGGER_V = -50.0F;
    auto prof_1x = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    auto trig_res1 = prof_1x.transform_trigger(TRIGGER_LEVEL_1X_V, TriggerSlope::Rising);
    EXPECT_EQ(trig_res1.adc_code, 2548);
    EXPECT_EQ(trig_res1.effective_slope, TriggerSlope::Rising);
    EXPECT_FALSE(trig_res1.clamped);
    EXPECT_NEAR(trig_res1.effective_physical_level, 5.0F, 0.01F);

    auto prof_inv = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X, true);
    auto trig_res2 = prof_inv.transform_trigger(TRIGGER_LEVEL_1X_V, TriggerSlope::Rising);
    EXPECT_EQ(trig_res2.adc_code, 1548);
    EXPECT_EQ(trig_res2.effective_slope, TriggerSlope::Falling);
    EXPECT_FALSE(trig_res2.clamped);
    EXPECT_NEAR(trig_res2.effective_physical_level, 5.0F, 0.01F);

    auto prof_20x = CalibrationProfile::make_nominal(1, VoltageRange::Range_20V, ProbeType::Voltage20X);
    auto trig_res3 = prof_20x.transform_trigger(TRIGGER_LEVEL_20X_V, TriggerSlope::Rising);
    EXPECT_EQ(trig_res3.adc_code, 2348);
    EXPECT_EQ(trig_res3.effective_slope, TriggerSlope::Rising);
    EXPECT_FALSE(trig_res3.clamped);
    EXPECT_NEAR(trig_res3.effective_physical_level, 60.0F, 0.1F);

    auto prof_clamp = CalibrationProfile::make_nominal(2, VoltageRange::Range_400mV, ProbeType::CurrentClamp_CC65_100mA);
    auto trig_res4 = prof_clamp.transform_trigger(CLAMP_TRIGGER_LEVEL_A, TriggerSlope::Rising);
    EXPECT_EQ(trig_res4.adc_code, 2648);
    EXPECT_FALSE(trig_res4.clamped);
    EXPECT_NEAR(trig_res4.effective_physical_level, 12.0F, 0.05F);

    auto trig_clamp_hi = prof_1x.transform_trigger(ABOVE_ADC_RANGE_TRIGGER_V, TriggerSlope::Rising);
    EXPECT_TRUE(trig_clamp_hi.clamped);
    EXPECT_EQ(trig_clamp_hi.adc_code, 4095);
    EXPECT_NEAR(trig_clamp_hi.effective_physical_level, 20.47F, 0.02F);

    auto trig_clamp_lo =
        prof_1x.transform_trigger(BELOW_ADC_RANGE_TRIGGER_V, TriggerSlope::Falling);
    EXPECT_TRUE(trig_clamp_lo.clamped);
    EXPECT_EQ(trig_clamp_lo.adc_code, 0);
    EXPECT_NEAR(trig_clamp_lo.effective_physical_level, -20.48F, 0.02F);

    auto tf = prof_1x.to_transform();
    auto code_opt = hantek::protocol::trigger_level_code(tf, TRIGGER_LEVEL_1X_V);
    ASSERT_TRUE(code_opt.has_value());
    EXPECT_EQ(*code_opt, 2548);
    EXPECT_EQ(hantek::protocol::effective_trigger_slope(tf, TriggerSlope::Rising), TriggerSlope::Rising);

    auto tf_inv = prof_inv.to_transform();
    EXPECT_EQ(hantek::protocol::effective_trigger_slope(tf_inv, TriggerSlope::Rising), TriggerSlope::Falling);
}

TEST(ProbeAndCalibrationProfilesTest, FactoryEepromVsNominalProfiles) {
    constexpr int CH1_20V_ZERO_WORD_INDEX = 24;
    constexpr int CH1_20V_SCALE_DIVISOR_WORD_INDEX = 56;
    hantek::protocol::ParsedCalibration cal{};
    cal.zero_table.words[CH1_20V_ZERO_WORD_INDEX] = 1980;
    cal.zero_table.words[CH1_20V_SCALE_DIVISOR_WORD_INDEX] = 505;

    auto fact_prof = CalibrationProfile::make_factory(cal, 0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    EXPECT_EQ(fact_prof.source, CalibrationSource::FactoryEeprom);
    EXPECT_EQ(fact_prof.zero_offset_adc, 1980.0F);
    EXPECT_NEAR(fact_prof.gain_correction, 513.0F / 505.0F, 1e-4F);
    EXPECT_NEAR(fact_prof.raw_to_physical(1980), 0.0F, 1e-5F);
    EXPECT_GT(fact_prof.raw_to_physical(2048), 0.0F);

    auto nom_prof = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    EXPECT_EQ(nom_prof.source, CalibrationSource::Nominal);
    EXPECT_EQ(nom_prof.zero_offset_adc, 2048.0F);
    EXPECT_EQ(nom_prof.gain_correction, 1.0F);
}

TEST(ProbeAndCalibrationProfilesTest, ProfileSerializationAndSessionReproduction) {
    constexpr float ADC_ZERO_COUNTS = 2012.0F;
    constexpr float USER_GAIN_CORRECTION = 1.025F;
    constexpr float USER_ZERO_OFFSET_A = -0.45F;
    auto original_prof = CalibrationProfile::make_user_custom(
        "automotive_starter_current_v2", 1, VoltageRange::Range_400mV,
        get_standard_probe(ProbeType::CurrentClamp_CC650_100mA), ADC_ZERO_COUNTS,
        USER_GAIN_CORRECTION, USER_ZERO_OFFSET_A, false);

    auto json_val = original_prof.to_json();
    std::string json_dump = json_val.dump();
    EXPECT_FALSE(json_dump.empty());

    std::string err;
    auto parsed_json = json11::Json::parse(json_dump, err);
    ASSERT_TRUE(err.empty());
    auto restored_prof_res = CalibrationProfile::from_json(parsed_json);
    ASSERT_TRUE(restored_prof_res.has_value());
    const auto& restored = *restored_prof_res;

    EXPECT_EQ(restored.profile_id, "automotive_starter_current_v2");
    EXPECT_EQ(restored.source, CalibrationSource::UserCustom);
    EXPECT_EQ(restored.channel, 1);
    EXPECT_EQ(restored.range, VoltageRange::Range_400mV);
    EXPECT_EQ(restored.probe.type, ProbeType::CurrentClamp_CC650_100mA);
    EXPECT_EQ(restored.probe.unit, PhysicalUnit::Amperes);
    EXPECT_EQ(restored.zero_offset_adc, 2012.0F);
    EXPECT_EQ(std::bit_cast<uint32_t>(restored.gain_correction),
              std::bit_cast<uint32_t>(original_prof.gain_correction));
    EXPECT_EQ(std::bit_cast<uint32_t>(restored.user_zero_offset),
              std::bit_cast<uint32_t>(original_prof.user_zero_offset));

    RawSample sample = 2300;
    EXPECT_NEAR(original_prof.raw_to_physical(sample),
                restored.raw_to_physical(sample), 1e-6F);
}

TEST(ProbeAndCalibrationProfilesTest, NonDestructiveReprocessing) {
    constexpr double SAMPLE_RATE_HZ = 200000.0;
    SampleBatch original_batch{};
    original_batch.sequence_id = 42;
    original_batch.sample_rate_hz = SAMPLE_RATE_HZ;
    original_batch.raw_channels[0] = {2048, 2248, 2548, 3048, 1548};
    auto prof_1x = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    original_batch.transforms[0] = prof_1x.to_transform();
    original_batch.channels[0].resize(original_batch.raw_channels[0].size());
    for (size_t i = 0; i < original_batch.raw_channels[0].size(); ++i) {
        original_batch.channels[0][i] = prof_1x.raw_to_physical(original_batch.raw_channels[0][i]);
    }

    auto prof_20x_inv = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage20X, true);
    auto reprocessed = reprocess_batch_with_profile(original_batch, 0, prof_20x_inv);

    EXPECT_EQ(original_batch.raw_channels[0], reprocessed.raw_channels[0]);
    EXPECT_EQ(original_batch.raw_channels[0].size(), 5U);
    EXPECT_NEAR(original_batch.channels[0][2], 5.0F, 1e-4F);
    EXPECT_NEAR(reprocessed.channels[0][2], -100.0F, 1e-3F);
    EXPECT_EQ(reprocessed.transforms[0].probe_attenuation, 20.0F);
    EXPECT_TRUE(reprocessed.transforms[0].inverted);
}

TEST(ProbeAndCalibrationProfilesTest, MultipointTriggerUsesEdgeAndMeasuredCoverage) {
    ChannelTransform transform;
    transform.voltage_curve.size = 3;
    transform.voltage_curve.points[0] = {-400.0F, -0.3F};
    transform.voltage_curve.points[2] = {200.0F, 0.5F};
    ASSERT_TRUE(transform.voltage_curve.valid());
    using hantek::protocol::trigger_level_code;
    EXPECT_EQ(trigger_level_code(transform, 0.001F, TriggerSlope::Rising), 2049);
    EXPECT_EQ(trigger_level_code(transform, 0.001F, TriggerSlope::Falling), 2048);
    EXPECT_FALSE(trigger_level_code(transform, 0.6F));
    transform.inverted = true;
    EXPECT_EQ(trigger_level_code(transform, -0.001F, TriggerSlope::Rising), 2048);
    transform.voltage_curve.points[2].volts = -0.5F;
    EXPECT_FALSE(transform.voltage_curve.valid());
}

#include <gtest/gtest.h>
#include <limits>

#include "hantek/core/samples.hpp"
#include "hantek/core/types.hpp"

using namespace hantek::core;

TEST(SampleContractTest, SignalSourceContract) {
    SampleBatch batch{};
    EXPECT_EQ(batch.source, SignalSource::UsbHardware);
    EXPECT_EQ(to_string(SignalSource::UsbHardware), "UsbHardware");
    EXPECT_EQ(to_string(SignalSource::Simulated), "Simulated");
    EXPECT_EQ(to_string(SignalSource::RecordingReplay), "RecordingReplay");
    EXPECT_EQ(to_string(SignalSource::ReferenceTrace), "ReferenceTrace");
    EXPECT_EQ(to_string(SignalSource::MathChannel), "MathChannel");

    batch.source = SignalSource::Simulated;
    EXPECT_EQ(batch.source, SignalSource::Simulated);
    batch.source = SignalSource::RecordingReplay;
    EXPECT_EQ(batch.source, SignalSource::RecordingReplay);
}

TEST(SampleContractTest, TimeQualityAndUnknownRate) {
    constexpr double SAMPLE_RATE_HZ = 100'000.0;
    constexpr int WINDOW_SAMPLES = 300;
    constexpr int PERIOD_SAMPLES = 100;
    constexpr int HIGH_PHASE_SAMPLES = 50;
    constexpr float PULSE_PEAK_V = 2.0F;
    constexpr double INVALID_NEGATIVE_RATE_HZ = -1000.0;
    SampleBatch batch{};
    batch.sample_rate_hz = SAMPLE_RATE_HZ;
    batch.time_quality = TimeQuality::HardwareClock;
    EXPECT_TRUE(batch.is_sample_rate_valid());

    for (size_t i = 0; i < WINDOW_SAMPLES; ++i) {
        batch.channels[0].push_back((i % PERIOD_SAMPLES < HIGH_PHASE_SAMPLES) ? PULSE_PEAK_V : -PULSE_PEAK_V);
    }

    auto stats = batch.calculate_statistics(0);
    EXPECT_TRUE(stats.valid);
    EXPECT_TRUE(stats.freq_valid);
    EXPECT_NEAR(stats.estimated_freq_hz, 1000.0F, 0.1F);

    batch.time_quality = TimeQuality::Unknown;
    EXPECT_FALSE(batch.is_sample_rate_valid());
    auto stats_unknown = batch.calculate_statistics(0);
    EXPECT_TRUE(stats_unknown.valid);
    EXPECT_FALSE(stats_unknown.freq_valid);
    EXPECT_EQ(stats_unknown.estimated_freq_hz, 0.0F);

    batch.time_quality = TimeQuality::HardwareClock;
    batch.sample_rate_hz = 0.0;
    EXPECT_FALSE(batch.is_sample_rate_valid());
    EXPECT_FALSE(batch.calculate_statistics(0).freq_valid);

    batch.sample_rate_hz = INVALID_NEGATIVE_RATE_HZ;
    EXPECT_FALSE(batch.is_sample_rate_valid());
    EXPECT_FALSE(batch.calculate_statistics(0).freq_valid);

    batch.sample_rate_hz = std::numeric_limits<double>::quiet_NaN();
    EXPECT_FALSE(batch.is_sample_rate_valid());
    EXPECT_FALSE(batch.calculate_statistics(0).freq_valid);

    for (const double rate : {1e-100, 1e100}) {
        batch.sample_rate_hz = rate;
        const auto extreme = batch.calculate_statistics(0);
        EXPECT_TRUE(extreme.valid);
        EXPECT_EQ(extreme.vpp_volts, 4.0);
        EXPECT_FALSE(extreme.freq_valid);
        EXPECT_FALSE(extreme.pulse_valid);
        EXPECT_FALSE(extreme.transitions_valid);
        EXPECT_EQ(extreme.estimated_freq_hz, 0.0F);
        EXPECT_EQ(extreme.period_sec, 0.0F);
    }
}

TEST(SampleContractTest, InvarianceUnderVisualTransformChanges) {
    constexpr float ADC_VOLTS_PER_COUNT = 0.010F;
    constexpr float ADC_ZERO_COUNTS = 2048.0F;
    constexpr float PROBE_ATTENUATION = 10.0F;
    constexpr double SAMPLE_RATE_HZ = 50'000.0;
    constexpr int WINDOW_SAMPLES = 200;
    constexpr float DISPLAY_OFFSET_DIV = 3.5F;
    constexpr float DISPLAY_VOLTS_PER_DIV = 2.0F;
    constexpr float DISPLAY_TIME_OFFSET_S = 0.005F;
    ChannelTransform transform{};
    transform.unit = PhysicalUnit::Volts;
    transform.v_per_lsb = ADC_VOLTS_PER_COUNT;
    transform.cal_zero = ADC_ZERO_COUNTS;
    transform.cal_gain = 1.0F;
    transform.probe_attenuation = PROBE_ATTENUATION;

    SampleBatch batch{};
    batch.sample_rate_hz = SAMPLE_RATE_HZ;
    batch.transforms[0] = transform;

    for (size_t i = 0; i < WINDOW_SAMPLES; ++i) {
        const RawSample count = (i % 40 < 20) ? 3048 : 2048;
        batch.raw_channels[0].push_back(count);
    }

    batch.apply_physical_conversion(0);
    const auto stats_before = batch.calculate_statistics(0);
    const auto values_before = batch.channels[0];

    batch.transforms[0].display_offset_div = DISPLAY_OFFSET_DIV;
    batch.transforms[0].display_v_per_div = DISPLAY_VOLTS_PER_DIV;
    batch.transforms[0].display_time_offset_s = DISPLAY_TIME_OFFSET_S;

    for (size_t i = 0; i < batch.raw_channels[0].size(); ++i) {
        const float phys = batch.transforms[0].raw_to_physical(batch.raw_channels[0][i]);
        EXPECT_NEAR(phys, values_before[i], 1e-6F);
    }

    const auto stats_after = batch.calculate_statistics(0);
    EXPECT_NEAR(stats_before.min_volts, stats_after.min_volts, 1e-6F);
    EXPECT_NEAR(stats_before.max_volts, stats_after.max_volts, 1e-6F);
    EXPECT_NEAR(stats_before.vpp_volts, stats_after.vpp_volts, 1e-6F);
    EXPECT_NEAR(stats_before.mean_volts, stats_after.mean_volts, 1e-6F);
    EXPECT_NEAR(stats_before.rms_volts, stats_after.rms_volts, 1e-6F);
    EXPECT_NEAR(stats_before.estimated_freq_hz, stats_after.estimated_freq_hz,
                1e-6F);
}

TEST(SampleContractTest, DiscontinuityAndGapsNotInvented) {
    constexpr int GAP_DURATION_NS = 250'000'000;
    SampleBatch batch{};
    batch.sequence_id = 42;
    batch.has_discontinuity = true;
    batch.gap_duration_ns = GAP_DURATION_NS;
    batch.channels[0] = {1.0F, 2.0F, 3.0F};
    EXPECT_TRUE(batch.has_discontinuity);
    EXPECT_EQ(batch.gap_duration_ns, 250'000'000U);
    EXPECT_EQ(batch.sample_count(0), 3U);
}

TEST(SampleContractTest, TransducerCurrentClampPhysicalUnit) {
    constexpr float ADC_VOLTS_PER_COUNT = 0.0002F;
    constexpr float ADC_ZERO_COUNTS = 2048.0F;
    constexpr float TRANSDUCER_GAIN_A_PER_V = 100.0F;
    ChannelTransform clamp_tf{};
    clamp_tf.unit = PhysicalUnit::Amperes;
    clamp_tf.v_per_lsb = ADC_VOLTS_PER_COUNT;
    clamp_tf.cal_zero = ADC_ZERO_COUNTS;
    clamp_tf.cal_gain = 1.0F;
    clamp_tf.probe_attenuation = TRANSDUCER_GAIN_A_PER_V;

    const float current_a = clamp_tf.raw_to_physical(2548);
    EXPECT_NEAR(current_a, 10.0F, 1e-4F);

    const RawSample raw = clamp_tf.physical_to_raw(current_a);
    EXPECT_EQ(raw, 2548);
    EXPECT_EQ(to_string(clamp_tf.unit), "A");
}

TEST(SampleContractTest, TriggerPositionAndInterchannelSkew) {
    constexpr int TRIGGER_SAMPLE_INDEX = 1024;
    constexpr double INTERCHANNEL_SKEW_STEP_NS = 416.666667;
    SampleBatch batch{};
    batch.trigger_sample_index = TRIGGER_SAMPLE_INDEX;
    ASSERT_TRUE(batch.trigger_sample_index.has_value());
    EXPECT_EQ(*batch.trigger_sample_index, 1024U);

    for (size_t ch = 0; ch < 8; ++ch) {
        batch.channel_skew_ns[ch] = static_cast<double>(ch) * INTERCHANNEL_SKEW_STEP_NS;
    }
    EXPECT_NEAR(batch.channel_skew_ns[0], 0.0, 1e-4);
    EXPECT_NEAR(batch.channel_skew_ns[1], 416.6667, 1e-3);
    EXPECT_NEAR(batch.channel_skew_ns[7], 2916.6667, 1e-3);
}

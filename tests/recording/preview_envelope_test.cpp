#include <gtest/gtest.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

#include "hantek/dsp/decimation.hpp"
#include "hantek/service/acquisition.hpp"

TEST(PreviewEnvelopeTest, ImpulsePreservationAcrossAllPositions) {
    constexpr size_t buffer_size = 4000;
    constexpr size_t target_display_points = 512;
    constexpr float POSITIVE_IMPULSE_V = 8.5F;
    constexpr float NEGATIVE_IMPULSE_V = -4.2F;
    constexpr float NEGATIVE_IMPULSE_BASELINE_V = 2.0F;
    const std::vector<size_t> test_indices = {
        0, 1, 15, 255, 511, 512, 1000, 1999, 2000, 2999, 3000, 3984, 3998, 3999
    };

    for (size_t idx : test_indices) {
        std::vector<float> buffer(buffer_size, 0.0F);
        buffer[idx] = POSITIVE_IMPULSE_V;

        std::vector<float> output;
        hantek::dsp::decimate_min_max_envelope(buffer, target_display_points, output);

        ASSERT_EQ(output.size(), target_display_points);
        const float max_val = *std::ranges::max_element(output);
        EXPECT_NEAR(max_val, 8.5F, 1e-5F);

        std::ranges::fill(buffer, NEGATIVE_IMPULSE_BASELINE_V);
        buffer[idx] = NEGATIVE_IMPULSE_V;

        hantek::dsp::decimate_min_max_envelope(buffer, target_display_points, output);
        ASSERT_EQ(output.size(), target_display_points);
        const float min_val = *std::ranges::min_element(output);
        EXPECT_NEAR(min_val, -4.2F, 1e-5F);
    }
}

TEST(PreviewEnvelopeTest, WholeWindowTimeSpanPreservation) {
    constexpr size_t n_orig = 4000;
    constexpr double rate_orig = 100000.0;
    const double span_orig = static_cast<double>(n_orig - 1) / rate_orig;

    constexpr size_t n_dec = 512;
    const double rate_dec = hantek::dsp::decimated_sample_rate(n_orig, rate_orig, n_dec);
    const double span_dec = static_cast<double>(n_dec - 1) / rate_dec;

    EXPECT_NEAR(span_orig, span_dec, 1e-12);

    const std::vector<std::pair<size_t, double>> configs = {
        {1000, 1000.0},
        {4000, 2400000.0},
        {10000, 50000.0},
        {32000, 100000.0}
    };

    for (const auto& [n, rate] : configs) {
        const double original_span = static_cast<double>(n - 1) / rate;
        const double dec_rate = hantek::dsp::decimated_sample_rate(n, rate, n_dec);
        const double dec_span = static_cast<double>(n_dec - 1) / dec_rate;
        EXPECT_NEAR(original_span, dec_span, 1e-12);
    }
}

TEST(PreviewEnvelopeTest, ChronologicalOrderingNoPhaseJumps) {
    constexpr size_t n = 100;
    constexpr size_t target = 10;

    std::vector<float> ramp_up(n);
    for (size_t i = 0; i < n; ++i) {
        ramp_up[i] = static_cast<float>(i);
    }

    std::vector<float> out_up;
    hantek::dsp::decimate_min_max_envelope(ramp_up, target, out_up);
    ASSERT_EQ(out_up.size(), target);
    for (size_t b = 0; b < target / 2; ++b) {
        EXPECT_LT(out_up[2 * b], out_up[2 * b + 1]);
    }

    std::vector<float> ramp_down(n);
    for (size_t i = 0; i < n; ++i) {
        ramp_down[i] = static_cast<float>(n - 1 - i);
    }

    std::vector<float> out_down;
    hantek::dsp::decimate_min_max_envelope(ramp_down, target, out_down);
    ASSERT_EQ(out_down.size(), target);
    for (size_t b = 0; b < target / 2; ++b) {
        EXPECT_GT(out_down[2 * b], out_down[2 * b + 1]);
    }
}

TEST(PreviewEnvelopeTest, OneToOneSmoothTransition) {
    constexpr int DISPLAY_POINT_BUDGET = 512;
    constexpr float EXACT_WINDOW_LEVEL_V = 1.23F;
    std::vector<float> small_buffer = {1.0F, 2.5F, -1.2F, 3.4F, 0.0F};
    std::vector<float> output;
    hantek::dsp::decimate_min_max_envelope(small_buffer, DISPLAY_POINT_BUDGET, output);

    ASSERT_EQ(output.size(), small_buffer.size());
    for (size_t i = 0; i < small_buffer.size(); ++i) {
        EXPECT_NEAR(output[i], small_buffer[i], 1e-6F);
    }

    std::vector<float> exact_buffer(DISPLAY_POINT_BUDGET, EXACT_WINDOW_LEVEL_V);
    hantek::dsp::decimate_min_max_envelope(exact_buffer, DISPLAY_POINT_BUDGET, output);
    ASSERT_EQ(output.size(), 512U);
    EXPECT_NEAR(output[0], 1.23F, 1e-6F);
}

TEST(PreviewEnvelopeTest, DecimateSampleBatch) {
    constexpr int INPUT_WINDOW_SAMPLES = 4000;
    constexpr int TRIGGER_SAMPLE = 2000;
    constexpr int DISPLAY_POINT_BUDGET = 512;
    constexpr double FIXTURE_SAMPLE_RATE_HZ = 100'000.0;
    constexpr float LAST_SAMPLE_V = 12.0F;
    hantek::core::SampleBatch batch{};
    batch.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
    batch.trigger_sample_index = TRIGGER_SAMPLE;
    batch.channels[0].assign(INPUT_WINDOW_SAMPLES, 0.0F);
    batch.channels[0].back() = LAST_SAMPLE_V;
    batch.channels[1].assign(INPUT_WINDOW_SAMPLES, 1.0F);

    auto decimated = hantek::dsp::decimate_sample_batch(batch, DISPLAY_POINT_BUDGET);

    ASSERT_EQ(decimated.channels[0].size(), 512U);
    ASSERT_EQ(decimated.channels[1].size(), 512U);
    EXPECT_NEAR(*std::max_element(decimated.channels[0].begin(),
                                  decimated.channels[0].end()),
                12.0F, 1e-5F);

    const double orig_span = 3999.0 / batch.sample_rate_hz;
    const double dec_rate = hantek::dsp::decimated_sample_rate(4000, batch.sample_rate_hz, decimated.channels[0].size());
    const double dec_span = static_cast<double>(decimated.channels[0].size() - 1) / dec_rate;
    EXPECT_NEAR(orig_span, dec_span, 1e-12);

    ASSERT_TRUE(decimated.trigger_sample_index.has_value());
    EXPECT_NEAR(static_cast<double>(*decimated.trigger_sample_index), 256.0, 1.0);
}

TEST(PreviewEnvelopeTest, PreviewClassWholeWindow) {
    constexpr int INITIAL_SEQUENCE = 42;
    constexpr int NEXT_SEQUENCE = 43;
    constexpr int USB_RECOVERY_SEQUENCE = 44;
    constexpr int INPUT_WINDOW_SAMPLES = 4000;
    constexpr int DISPLAY_POINT_BUDGET = 512;
    constexpr auto PREVIEW_RETRY_INTERVAL = std::chrono::milliseconds(10);
    constexpr double CAPTURE_TIMESTAMP_S = 10.5;
    constexpr double SAMPLE_RATE_HZ = 50000.0;
    constexpr float LAST_SAMPLE_V = 7.7F;
    hantek::service::Preview preview;
    hantek::core::SampleBatch batch{};
    batch.sequence_id = INITIAL_SEQUENCE;
    batch.timestamp_seconds = CAPTURE_TIMESTAMP_S;
    batch.sample_rate_hz = SAMPLE_RATE_HZ;
    batch.channels[0].assign(INPUT_WINDOW_SAMPLES, 0.0F);
    batch.channels[0].back() = LAST_SAMPLE_V;

    preview.publish(batch);

    auto [rev1, snap_display] = preview.read(DISPLAY_POINT_BUDGET, "");
    ASSERT_TRUE(snap_display.has_value());
    ASSERT_EQ(snap_display->channels[0].size(), 512U);
    EXPECT_NEAR(*std::max_element(snap_display->channels[0].begin(),
                                  snap_display->channels[0].end()),
                7.7F, 1e-5F);

    const double expected_span = 3999.0 / 50000.0;
    const double dec_rate = hantek::dsp::decimated_sample_rate(4000, 50000.0, snap_display->channels[0].size());
    const double actual_span = static_cast<double>(snap_display->channels[0].size() - 1) / dec_rate;
    EXPECT_NEAR(expected_span, actual_span, 1e-12);

    auto [rev2, snap_full] = preview.read(0, "");
    ASSERT_TRUE(snap_full.has_value());
    ASSERT_EQ(snap_full->channels[0].size(), 4000U);
    EXPECT_NEAR(snap_full->channels[0][3999], 7.7F, 1e-5F);
    EXPECT_NEAR(snap_full->sample_rate_hz, 50000.0, 1e-9);

    hantek::service::Preview::GapStatus retained_gaps;
    const auto [shared_rev, retained] = preview.share("", &retained_gaps);
    ASSERT_TRUE(retained != nullptr);
    EXPECT_EQ(shared_rev, rev2);
    EXPECT_EQ(preview.share("").second, retained);
    EXPECT_EQ(preview.share(shared_rev).second, nullptr);

    batch.sequence_id = NEXT_SEQUENCE;
    batch.channels[0].assign(2, -1.0F);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    auto next = preview.share(shared_rev).second;
    while (!next && std::chrono::steady_clock::now() < deadline) {
        preview.publish(batch);
        next = preview.share(shared_rev).second;
        if (!next) {
            std::this_thread::sleep_for(PREVIEW_RETRY_INTERVAL);
        }
    }
    ASSERT_TRUE(next != nullptr);
    EXPECT_EQ(next->sequence_id, 43U);
    EXPECT_EQ(next->channels[0], batch.channels[0]);
    EXPECT_EQ(retained->sequence_id, 42U);
    EXPECT_EQ(retained->channels[0].size(), 4000U);
    EXPECT_NEAR(retained->channels[0].back(), 7.7F, 1e-5F);

    preview.begin_usb_recovery(USB_RECOVERY_SEQUENCE);
    hantek::service::Preview::GapStatus pending_gaps;
    const auto [pending_rev, emptied] = preview.share("", &pending_gaps);
    ASSERT_TRUE(emptied != nullptr);
    EXPECT_EQ(emptied->max_voltage_sample_count(), 0U);
    EXPECT_FALSE(retained_gaps.pending.has_value());
    EXPECT_EQ(pending_gaps.pending, 44U);
    EXPECT_EQ(preview.share(pending_rev, &pending_gaps).second, nullptr);
    EXPECT_EQ(pending_gaps.pending, 44U);
    EXPECT_EQ(next->sequence_id, 43U);
    EXPECT_EQ(next->channels[0], batch.channels[0]);
}

TEST(PreviewEnvelopeTest, MissingSamplesBreakReducedTrace) {
    constexpr int INPUT_WINDOW_SAMPLES = 24;
    constexpr int DISPLAY_POINT_BUDGET = 8;
    std::vector<float> input(INPUT_WINDOW_SAMPLES, 1.0F);
    input[10] = std::numeric_limits<float>::quiet_NaN();
    input[17] = std::numeric_limits<float>::infinity();
    input[22] = 5.0F;
    std::vector<float> output;
    std::vector<size_t> positions;
    hantek::dsp::decimate_min_max_envelope(input, DISPLAY_POINT_BUDGET, output, &positions);

    ASSERT_EQ(output.size(), 8U);
    ASSERT_EQ(positions.size(), output.size());
    EXPECT_EQ(output[0], 1.0F);
    EXPECT_EQ(output[1], 1.0F);
    for (size_t i = 2; i < 6; ++i) {
        EXPECT_TRUE(std::isnan(output[i]));
    }
    EXPECT_EQ(positions[2], 6U);
    EXPECT_EQ(positions[5], 17U);
    EXPECT_EQ(output[7], 5.0F);
    EXPECT_EQ(positions[7], 22U);
}

TEST(PreviewEnvelopeTest, RawPreviewAppliesInversionAfterConversion) {
    constexpr float ADC_VOLTS_PER_COUNT = 0.00125F;
    constexpr float CALIBRATION_GAIN = 2.0F;
    constexpr float CALIBRATION_ZERO_COUNTS = 2040.0F;
    constexpr float CALIBRATION_OFFSET_A = 0.5F;
    constexpr float PROBE_ATTENUATION = 10.0F;
    hantek::service::Preview preview;
    hantek::core::SampleBatch batch;
    batch.raw_channels[2] = {2048, 2548};
    batch.transforms[2].inverted = true;
    batch.transforms[2].unit = hantek::core::PhysicalUnit::Amperes;
    batch.transforms[2].v_per_lsb = ADC_VOLTS_PER_COUNT;
    batch.transforms[2].cal_gain = CALIBRATION_GAIN;
    batch.transforms[2].cal_zero = CALIBRATION_ZERO_COUNTS;
    batch.transforms[2].cal_offset = CALIBRATION_OFFSET_A;
    batch.transforms[2].probe_attenuation = PROBE_ATTENUATION;
    preview.publish(batch);
    auto [revision, result] = preview.read(0, "");
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->channels[2].size(), 2U);
    EXPECT_EQ(result->transforms[2].unit, hantek::core::PhysicalUnit::Amperes);
    EXPECT_NEAR(result->channels[2][0], -0.7F, 1e-6F);
    EXPECT_NEAR(result->channels[2][1], -13.2F, 1e-6F);
    EXPECT_EQ(batch.raw_channels[2][1], 2548U);
}

#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <future>
#include <thread>
#include <vector>

#include "hantek/backends/simulated_device.hpp"
#include "hantek/core/amr_parser.hpp"
#include "hantek/dsp/fft_processor.hpp"
#include "support/test_paths.hpp"

using namespace hantek;

namespace {

void verify_amr_replay_streaming(const std::filesystem::path& path) {
    constexpr int REPLAY_BATCHES_TO_CHECK = 2;
    constexpr int ROLL_BATCH_SAMPLES = 1000;
    constexpr auto REPLAY_WAIT_TIMEOUT = std::chrono::seconds{2};
    backends::SimulatedDevice dev;
    ASSERT_TRUE(dev.open().has_value());

    ASSERT_TRUE(dev.load_amr_file(path.string()).has_value());
    const auto source = core::AmrParser::parse_file(path.string());
    ASSERT_TRUE(source.has_value());
    ASSERT_GT(source->points_per_channel, 0U);
    std::vector<core::SampleBatch> frames;
    std::promise<void> received;
    auto ready = received.get_future();

    dev.set_data_callback([&](const core::SampleBatch &batch) {
        if (frames.size() >= REPLAY_BATCHES_TO_CHECK) {
            return;
        }
        frames.push_back(batch);
        if (frames.size() == REPLAY_BATCHES_TO_CHECK) {
            received.set_value();
        }
    });

    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Roll).has_value());
    const auto completed = ready.wait_for(REPLAY_WAIT_TIMEOUT);
    ASSERT_TRUE(dev.stop_acquisition().has_value());
    dev.close();

    ASSERT_EQ(completed, std::future_status::ready);
    size_t offset = 0;
    for (size_t frame = 0; frame < frames.size(); ++frame) {
        const auto& batch = frames[frame];
        const auto count = std::min<size_t>(ROLL_BATCH_SAMPLES, source->points_per_channel - offset);
        EXPECT_EQ(batch.source, core::SignalSource::RecordingReplay);
        EXPECT_EQ(batch.time_quality, core::TimeQuality::InterpolatedOrInferred);
        EXPECT_EQ(batch.has_discontinuity, (frame != 0 && offset == 0));
        const auto first = source->channels[0].samples.begin() + offset;
        EXPECT_EQ(batch.channels[0], std::vector<float>(first, first + count));
        offset = (offset + count) % source->points_per_channel;
    }
    const double expected_timestamp = frames[0].sample_count(0) / frames[0].sample_rate_hz;
    EXPECT_LT(std::abs(frames[1].timestamp_seconds - expected_timestamp), 1e-12);
}

} // namespace

TEST(SimulatedDeviceTest, LifecycleAndInfo) {
    backends::SimulatedDevice dev;
    EXPECT_FALSE(dev.is_connected());

    ASSERT_TRUE(dev.open().has_value());
    EXPECT_TRUE(dev.is_connected());

    auto info_res = dev.get_device_info();
    ASSERT_TRUE(info_res.has_value());
    EXPECT_EQ(info_res->vid, 0x0783);
    EXPECT_EQ(info_res->pid, 0x5725);
    EXPECT_EQ(info_res->product, "1008C Virtual DSO");

    dev.close();
    EXPECT_FALSE(dev.is_connected());
}

TEST(SimulatedDeviceTest, SyntheticStreaming) {
    constexpr auto STREAM_OBSERVATION_TIME = std::chrono::milliseconds{120};
    backends::SimulatedDevice dev;
    ASSERT_TRUE(dev.open().has_value());

    std::atomic<int> batch_count{0};
    std::atomic<bool> stats_valid{false};

    dev.set_data_callback([&](const core::SampleBatch& batch) {
        ++batch_count;
        if (batch.is_channel_active(0)) {
            auto stats = batch.calculate_statistics(0);
            if (stats.vpp_volts > 4.0F && stats.vpp_volts < 6.0F) {
                stats_valid = true;
            }
        }
    });

    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
    EXPECT_TRUE(dev.is_acquiring());

    std::this_thread::sleep_for(STREAM_OBSERVATION_TIME);

    ASSERT_TRUE(dev.stop_acquisition().has_value());
    EXPECT_FALSE(dev.is_acquiring());

    EXPECT_GT(batch_count.load(), 0);
    EXPECT_TRUE(stats_valid.load());

    dev.close();
}

TEST(SimulatedDeviceTest, DirectReferenceToneFft) {
    constexpr int INPUT_TONE_HZ = 1000;
    constexpr int FFT_POINTS = 4096;
    constexpr auto FIRST_BATCH_TIMEOUT = std::chrono::seconds{2};
    std::promise<core::SampleBatch> published;
    auto batch = published.get_future();
    backends::SimulatedDevice dev;
    ASSERT_TRUE(dev.open().has_value());
    backends::SyntheticChannelParams tone;
    tone.frequency_hz = INPUT_TONE_HZ;
    dev.set_synthetic_channel(0, tone);
    dev.set_single_shot(true);
    dev.set_data_callback([&](const core::SampleBatch& samples) { published.set_value(samples); });
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
    ASSERT_EQ(batch.wait_for(FIRST_BATCH_TIMEOUT), std::future_status::ready);
    const auto samples = batch.get();
    dev.close();
    const auto result = dsp::FftProcessor::compute(samples.channels[0], samples.sample_rate_hz,
        dsp::FftWindowType::Hanning, dsp::FftScaleType::Linear, FFT_POINTS);
    EXPECT_EQ(samples.source, core::SignalSource::Simulated);
    EXPECT_EQ(samples.channels[0].size(), 4000U);
    ASSERT_FALSE(result.magnitudes.empty());
    EXPECT_LE(std::abs(result.peak_frequency - 1000.0), result.frequency_step);
}

TEST(SimulatedDeviceTest, AmrReplayStreamingSynthetic) {
    const auto path = test::replay_test_dir() / "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr";
    ASSERT_TRUE(std::filesystem::exists(path)) << "Missing synthetic replay fixture: " << path;
    verify_amr_replay_streaming(path);
}

TEST(SimulatedDeviceTest, AmrReplayStreamingVendor) {
    const auto path = test::source_dir() / "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr";
    if (!std::filesystem::exists(path)) {
        GTEST_SKIP() << "Proprietary Hantek AMR file not present on this system";
    }
    verify_amr_replay_streaming(path);
}

TEST(SimulatedDeviceTest, AmrReplayWithoutLoop) {
    constexpr auto REPLAY_END_TIMEOUT = std::chrono::seconds{2};
    constexpr auto REPLAY_END_POLL_INTERVAL = std::chrono::milliseconds{2};
    constexpr int TRIANGLE_AMR_SAMPLES_PER_CHANNEL = 16;
    std::atomic<size_t> points{0};
    backends::SimulatedDevice dev;
    ASSERT_TRUE(dev.open().has_value());
    const auto fixture = test::source_dir() / "tests/fixtures/triangle.amr";
    ASSERT_TRUE(dev.load_amr_file(fixture).has_value());
    dev.set_loop_playback(false);
    dev.set_data_callback([&](const core::SampleBatch& batch) { points += batch.sample_count(0); });
    for (size_t run = 1; run <= 2; ++run) {
        ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Roll).has_value());
        const auto deadline = std::chrono::steady_clock::now() + REPLAY_END_TIMEOUT;
        while (dev.is_acquiring() &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(REPLAY_END_POLL_INTERVAL);
        }
        EXPECT_FALSE(dev.is_acquiring());
        EXPECT_EQ(points.load(), run * TRIANGLE_AMR_SAMPLES_PER_CHANNEL);
    }
}

TEST(SimulatedDeviceTest, SlowRollRateAndStop) {
    using Clock = std::chrono::steady_clock;
    constexpr auto SECOND_BATCH_TIMEOUT = std::chrono::seconds{4};
    constexpr auto STOP_LATENCY_LIMIT = std::chrono::milliseconds{750};
    constexpr auto MIN_SLOW_ROLL_BATCH_INTERVAL = std::chrono::milliseconds{900};
    std::promise<Clock::duration> interval;
    auto measured = interval.get_future();
    Clock::time_point first;
    backends::SimulatedDevice dev;
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll).has_value());
    dev.set_data_callback([&](const core::SampleBatch& batch) {
        const auto now = Clock::now();
        if (batch.sequence_id == 0) {
            first = now;
        }
        if (batch.sequence_id == 1) {
            interval.set_value(now - first);
        }
    });
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Roll).has_value());
    const auto ready = measured.wait_for(SECOND_BATCH_TIMEOUT);
    const auto before_stop = Clock::now();
    EXPECT_TRUE(dev.stop_acquisition().has_value());
    EXPECT_LT(Clock::now() - before_stop, STOP_LATENCY_LIMIT);
    ASSERT_EQ(ready, std::future_status::ready);
    EXPECT_GE(measured.get(), MIN_SLOW_ROLL_BATCH_INTERVAL);
}

TEST(SimulatedDeviceTest, ConcurrencyRapidRestart) {
    constexpr int RESTART_COUNT = 5;
    constexpr auto RUN_TIME_BEFORE_STOP = std::chrono::milliseconds{20};
    backends::SimulatedDevice dev;
    ASSERT_TRUE(dev.open().has_value());

    for (int i = 0; i < RESTART_COUNT; ++i) {
        ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
        std::this_thread::sleep_for(RUN_TIME_BEFORE_STOP);
        ASSERT_TRUE(dev.stop_acquisition().has_value());
    }

    dev.close();
    EXPECT_FALSE(dev.is_connected());
}

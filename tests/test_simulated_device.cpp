#include <iostream>
#include <chrono>
#include <thread>
#include <atomic>
#include <cassert>
#include <future>
#include "hantek/backends/simulated_device.hpp"
#include "hantek/dsp/fft_processor.hpp"

using namespace hantek;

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

void test_lifecycle_and_info() {
    backends::SimulatedDevice dev;
    TEST_ASSERT(!dev.is_connected());

    auto open_res = dev.open();
    TEST_ASSERT(open_res.has_value());
    TEST_ASSERT(dev.is_connected());

    auto info_res = dev.get_device_info();
    TEST_ASSERT(info_res.has_value());
    TEST_ASSERT(info_res->vid == 0x0783);
    TEST_ASSERT(info_res->pid == 0x5725);
    TEST_ASSERT(info_res->product == "1008C Virtual DSO");

    dev.close();
    TEST_ASSERT(!dev.is_connected());
}

void test_synthetic_streaming() {
    backends::SimulatedDevice dev;
    auto open_res = dev.open();
    TEST_ASSERT(open_res.has_value());

    std::atomic<int> batch_count{0};
    std::atomic<bool> stats_valid{false};

    dev.set_data_callback([&](const core::SampleBatch& batch) {
        ++batch_count;
        if (batch.is_channel_active(0)) {
            auto stats = batch.calculate_statistics(0);
            // Sine amplitude 2.5V, so Vpp should be around 5.0V (+/- 0.5V)
            if (stats.vpp_volts > 4.0f && stats.vpp_volts < 6.0f) {
                stats_valid = true;
            }
        }
    });

    auto start_res = dev.start_acquisition(core::AcquisitionMode::Triggered);
    TEST_ASSERT(start_res.has_value());
    TEST_ASSERT(dev.is_acquiring());

    // Espera receber alguns lotes
    std::this_thread::sleep_for(std::chrono::milliseconds(120));

    auto stop_res = dev.stop_acquisition();
    TEST_ASSERT(stop_res.has_value());
    TEST_ASSERT(!dev.is_acquiring());

    TEST_ASSERT(batch_count.load() > 0);
    TEST_ASSERT(stats_valid.load());

    dev.close();
}

void test_direct_reference_tone_fft() {
    std::promise<core::SampleBatch> published;
    auto batch = published.get_future();
    backends::SimulatedDevice dev;
    TEST_ASSERT(dev.open());
    backends::SyntheticChannelParams tone;
    tone.frequency_hz = 1000;
    dev.set_synthetic_channel(0, tone);
    dev.set_single_shot(true);
    dev.set_data_callback([&](const core::SampleBatch& samples) { published.set_value(samples); });
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Triggered));
    TEST_ASSERT(batch.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    const auto samples = batch.get();
    dev.close();
    const auto result = dsp::FftProcessor::compute(samples.channels[0], samples.sample_rate_hz,
        dsp::FftWindowType::Hanning, dsp::FftScaleType::Linear, 4096);
    TEST_ASSERT(samples.source == core::SignalSource::Simulated && samples.channels[0].size() == 4000);
    TEST_ASSERT(!result.magnitudes.empty() && std::abs(result.peak_frequency - 1000.0) <= result.frequency_step);
}

void test_amr_replay_streaming() {
    backends::SimulatedDevice dev;
    auto open_res = dev.open();
    TEST_ASSERT(open_res.has_value());

    const auto path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr";
    auto load_res = dev.load_amr_file(path);
    TEST_ASSERT(load_res.has_value());
    const auto source = core::AmrParser::parse_file(path);
    TEST_ASSERT(source && source->points_per_channel > 0);
    std::vector<core::SampleBatch> frames;
    std::promise<void> received;
    auto ready = received.get_future();

    dev.set_data_callback([&](const core::SampleBatch& batch) {
        if (frames.size() >= 2) return;
        frames.push_back(batch);
        if (frames.size() == 2) received.set_value();
    });

    auto start_res = dev.start_acquisition(core::AcquisitionMode::Roll);
    TEST_ASSERT(start_res.has_value());

    const auto completed = ready.wait_for(std::chrono::seconds(2));

    auto stop_res = dev.stop_acquisition();
    TEST_ASSERT(stop_res.has_value());
    dev.close();

    TEST_ASSERT(completed == std::future_status::ready);
    size_t offset = 0;
    for (size_t frame = 0; frame < frames.size(); ++frame) {
        const auto& batch = frames[frame];
        const auto count = std::min<size_t>(1000, source->points_per_channel - offset);
        TEST_ASSERT(batch.source == core::SignalSource::RecordingReplay);
        TEST_ASSERT(batch.time_quality == core::TimeQuality::InterpolatedOrInferred);
        TEST_ASSERT(batch.has_discontinuity == (frame != 0 && offset == 0));
        const auto first = source->channels[0].samples.begin() + offset;
        TEST_ASSERT(batch.channels[0] == std::vector<float>(first, first + count));
        offset = (offset + count) % source->points_per_channel;
    }
    const double expected_timestamp = frames[0].sample_count(0) / frames[0].sample_rate_hz;
    TEST_ASSERT(std::abs(frames[1].timestamp_seconds - expected_timestamp) < 1e-12);
}

void test_amr_replay_without_loop() {
    std::atomic<size_t> points{0};
    backends::SimulatedDevice dev;
    TEST_ASSERT(dev.open());
    const auto fixture = std::filesystem::path(__FILE__).parent_path() / "fixtures" / "triangle.amr";
    TEST_ASSERT(dev.load_amr_file(fixture));
    dev.set_loop_playback(false);
    dev.set_data_callback([&](const core::SampleBatch& batch) { points += batch.sample_count(0); });
    for (size_t run = 1; run <= 2; ++run) {
        TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Roll));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (dev.is_acquiring() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        TEST_ASSERT(!dev.is_acquiring() && points == run * 16);
    }
}

void test_slow_roll_rate_and_stop() {
    using Clock = std::chrono::steady_clock;
    std::promise<Clock::duration> interval;
    auto measured = interval.get_future();
    Clock::time_point first;
    backends::SimulatedDevice dev;
    TEST_ASSERT(dev.open());
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll));
    dev.set_data_callback([&](const core::SampleBatch& batch) {
        const auto now = Clock::now();
        if (batch.sequence_id == 0) first = now;
        if (batch.sequence_id == 1) interval.set_value(now - first);
    });
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Roll));
    const auto ready = measured.wait_for(std::chrono::seconds(4));
    const auto before_stop = Clock::now();
    TEST_ASSERT(dev.stop_acquisition());
    TEST_ASSERT(Clock::now() - before_stop < std::chrono::milliseconds(750));
    TEST_ASSERT(ready == std::future_status::ready);
    TEST_ASSERT(measured.get() >= std::chrono::milliseconds(900));
}

void test_concurrency_rapid_restart() {
    backends::SimulatedDevice dev;
    auto open_res = dev.open();
    TEST_ASSERT(open_res.has_value());

    for (int i = 0; i < 5; ++i) {
        auto start_res = dev.start_acquisition(core::AcquisitionMode::Triggered);
        TEST_ASSERT(start_res.has_value());
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        auto stop_res = dev.stop_acquisition();
        TEST_ASSERT(stop_res.has_value());
    }

    dev.close();
    TEST_ASSERT(!dev.is_connected());
}

int main() {
    std::cout << "=== Hantek 1008C - Simulated Device Unit Tests ===\n";

    run_test("Device Lifecycle and Info", test_lifecycle_and_info);
    run_test("Synthetic Signal Streaming and Statistics", test_synthetic_streaming);
    run_test("Direct reference tone FFT", test_direct_reference_tone_fft);
    run_test("AMR File Replay Streaming", test_amr_replay_streaming);
    run_test("AMR File Replay Without Loop", test_amr_replay_without_loop);
    run_test("Slow Roll Rate and Interruptible Stop", test_slow_roll_rate_and_stop);
    run_test("Rapid Start/Stop Concurrency", test_concurrency_rapid_restart);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All Simulated Device tests passed successfully!\n";
    return 0;
}

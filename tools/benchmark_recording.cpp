#include "hantek/backends/simulated_device.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/recording_queue.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <iostream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace {
using Clock = std::chrono::steady_clock;
using Seconds = std::chrono::duration<double>;

void print_resources() {
#ifdef _WIN32
    FILETIME created{}, exited{}, kernel{}, user{};
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        auto ticks = [](FILETIME value) {
            return (uint64_t{value.dwHighDateTime} << 32) | value.dwLowDateTime;
        };
        std::cout << "cpu_seconds=" << (ticks(kernel) + ticks(user)) / 1e7 << '\n';
    }
    PROCESS_MEMORY_COUNTERS memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) {
        std::cout << "peak_rss_bytes=" << memory.PeakWorkingSetSize << '\n';
    }
#else
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        std::cout << "cpu_seconds=" << usage.ru_utime.tv_sec + usage.ru_stime.tv_sec +
            (usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e6 << '\n';
#ifdef __APPLE__
        std::cout << "peak_rss_bytes=" << usage.ru_maxrss << '\n';
#else
        std::cout << "peak_rss_bytes=" << uint64_t(usage.ru_maxrss) * 1024 << '\n';
#endif
    }
#endif
}
}

int main(int argc, char** argv) {
    using namespace hantek;
    if (argc != 3) {
        std::cerr << "Usage: benchmark_recording duration_seconds new_file.lsrec\n";
        return 2;
    }
    const std::string_view duration_arg(argv[1]);
    unsigned duration{};
    const auto [end, ec] = std::from_chars(duration_arg.data(), duration_arg.data() + duration_arg.size(), duration);
    if (ec != std::errc{} || end != duration_arg.data() + duration_arg.size() || duration < 1 || duration > 3600 ||
        std::filesystem::exists(argv[2])) {
        std::cerr << "Expected 1..3600 seconds and a new output path\n";
        return 2;
    }
    constexpr double hz = 200000;
    backends::SimulatedDevice sim;
    if (!sim.open() || !sim.configure_sample_rate(core::SampleRateCode::Rate_200kSa)) return 1;
    for (uint8_t ch = 0; ch < 8; ++ch) {
        core::ChannelConfig cfg{};
        cfg.enabled = ch < 4;
        cfg.range = core::VoltageRange::Range_20V;
        if (!sim.configure_channel(ch, cfg)) return 1;
    }
    recording::CaptureWriter writer;
    if (!writer.open(argv[2], hz, 0x0f, recording::SampleStorageFormat::Float32_Volts, hz)) return 1;
    // At most capacity batches can be resident. A failed submit stops the
    // producer before an arrival timestamp for a live slot can be reused.
    std::array<Clock::time_point, recording::RecordingQueue::capacity + 1> arrivals{};
    std::vector<double> latency_ms;
    latency_ms.reserve(duration * 60);
    recording::RecordingQueue queue([&](const core::SampleBatch& b) {
        const auto arrival = arrivals[b.sequence_id % arrivals.size()];
        auto result = writer.write_batch(b);
        if (result) latency_ms.push_back(1000 * Seconds(Clock::now() - arrival).count());
        return result;
    });
    std::atomic<bool> failed{};
    sim.set_data_callback([&](const core::SampleBatch& b) {
        if (failed.load()) return;
        arrivals[b.sequence_id % arrivals.size()] = Clock::now();
        if (!queue.submit(b)) failed = true;
    });

    const auto start = Clock::now();
    if (!sim.start_acquisition(core::AcquisitionMode::Triggered)) return 1;
    while (!failed.load() && Clock::now() - start < std::chrono::seconds(duration)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const auto stopped = sim.stop_acquisition();
    queue.finish();
    const auto closed = writer.close();
    const double elapsed = Seconds(Clock::now() - start).count();
    const auto& stats = writer.telemetry();
    std::cout << "elapsed_seconds=" << elapsed << "\nblocks=" << stats.total_blocks()
              << "\nsamples=" << stats.total_samples() << "\nbytes=" << std::filesystem::file_size(argv[2])
              << "\nMiB_per_second=" << stats.total_bytes() / (1048576.0 * elapsed)
              << "\ngaps=" << stats.gap_count() << "\noverruns=" << stats.overrun_count()
              << "\ndropped_blocks=" << queue.dropped() << '\n';
    print_resources();
    if (!stopped || !closed || failed || queue.error() != core::DeviceError::None ||
        stats.gap_count() || latency_ms.empty()) return 1;
    std::sort(latency_ms.begin(), latency_ms.end());
    auto percentile = [&](double fraction) {
        return latency_ms[static_cast<size_t>(std::ceil(fraction * latency_ms.size())) - 1];
    };
    std::cout << "callback_to_write_p95_ms=" << percentile(.95)
              << "\ncallback_to_write_p99_ms=" << percentile(.99) << '\n';
    recording::CaptureReader reader;
    if (!reader.open(argv[2]) || !reader.verify_remaining() || reader.valid_blocks_read() != stats.total_blocks()) return 1;
    std::cout << "verified_blocks=" << reader.valid_blocks_read() << '\n';
}

#include "benchmark_units.hpp"

#include "hantek/backends/simulated_device.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/recording_queue.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <iostream>
#include <optional>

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
constexpr int MILLISECONDS_PER_SECOND = 1000;
constexpr double MICROSECONDS_PER_SECOND = 1e6;

std::optional<double> process_cpu_seconds() {
#ifdef _WIN32
    FILETIME created{}, exited{}, kernel{}, user{};
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        auto ticks = [](FILETIME value) {
            return (uint64_t{value.dwHighDateTime} << bench::FILETIME_HIGH_WORD_BITS) | value.dwLowDateTime;
        };
        return (ticks(kernel) + ticks(user)) / bench::FILETIME_TICKS_PER_SECOND;
    }
#else
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0)
        return usage.ru_utime.tv_sec + usage.ru_stime.tv_sec +
               (usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / MICROSECONDS_PER_SECOND;
#endif
    return std::nullopt;
}

void print_peak_memory() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) {
        std::cout << "peak_rss_bytes=" << memory.PeakWorkingSetSize << '\n';
    }
#else
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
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
    constexpr int MIN_ARGUMENT_COUNT = 3;
    constexpr int SYNC_OPTION_ARGUMENT_INDEX = 5;
    constexpr int MAX_ARGUMENT_COUNT = SYNC_OPTION_ARGUMENT_INDEX + 1;
    if (argc < MIN_ARGUMENT_COUNT || argc > MAX_ARGUMENT_COUNT) {
        std::cerr << "Usage: benchmark_recording duration_seconds new_file.lsrec [channels] [triggered|roll|scan] [--sync-on-close]\n";
        return 2;
    }
    const std::string_view duration_arg(argv[1]);
    unsigned duration{};
    constexpr int MAX_BENCHMARK_DURATION_SECONDS = 3600;
    const auto [end, ec] = std::from_chars(duration_arg.data(), duration_arg.data() + duration_arg.size(), duration);
    if (ec != std::errc{} || end != duration_arg.data() + duration_arg.size() ||
        duration < 1 || duration > MAX_BENCHMARK_DURATION_SECONDS ||
        std::filesystem::exists(argv[2])) {
        std::cerr << "Expected 1..3600 seconds and a new output path\n";
        return 2;
    }
    unsigned channels = 4;
    if (argc >= 4) {
        const std::string_view value(argv[3]);
        const auto [parsed, error] = std::from_chars(value.data(), value.data() + value.size(), channels);
        if (error != std::errc{} || parsed != value.data() + value.size() ||
            channels < 1 || channels > recording::CAPTURE_CHANNEL_SLOTS) {
            std::cerr << "Expected 1..8 channels\n";
            return 2;
        }
    }
    const std::string_view mode_name = argc >= 5 ? argv[4] : "triggered";
    auto mode = core::AcquisitionMode::Triggered;
    if (mode_name == "roll") {
        mode = core::AcquisitionMode::Roll;
    } else if (mode_name == "scan") {
        mode = core::AcquisitionMode::Scan;
    } else if (mode_name != "triggered") {
        std::cerr << "Expected triggered, roll, or scan mode\n";
        return 2;
    }
    const bool sync_on_close = argc == MAX_ARGUMENT_COUNT;
    if (sync_on_close && std::string_view(argv[SYNC_OPTION_ARGUMENT_INDEX]) != "--sync-on-close") {
        std::cerr << "Expected --sync-on-close\n";
        return 2;
    }
    const auto channel_mask = static_cast<uint8_t>((1U << channels) - 1U);
    constexpr auto SAMPLE_RATE_CODE = core::SampleRateCode::Rate_200kSa;
    constexpr double hz = core::aggregate_sample_rate_hz(SAMPLE_RATE_CODE);
    backends::SimulatedDevice sim;
    if (!sim.open() ||
        !sim.configure_sample_rate(SAMPLE_RATE_CODE)) {
        return 1;
    }
    for (uint8_t ch = 0; ch < recording::CAPTURE_CHANNEL_SLOTS; ++ch) {
        core::ChannelConfig cfg{};
        cfg.enabled = ch < channels;
        cfg.range = core::VoltageRange::Range_20V;
        if (!sim.configure_channel(ch, cfg)) {
            return 1;
        }
    }
#ifdef _WIN32
    IO_COUNTERS io_before{};
    const bool have_io_before = GetProcessIoCounters(GetCurrentProcess(), &io_before);
#endif
    recording::CaptureWriter writer;
    if (!writer.open(argv[2], hz, channel_mask,
                     recording::SampleStorageFormat::Float32_Volts, hz,
                     std::nullopt, recording::CaptureCreation::Exclusive)) {
        return 1;
    }
    // At most capacity batches can be resident. A failed submit stops the
    // producer before an arrival timestamp for a live slot can be reused.
    std::vector<Clock::time_point> arrivals(recording::RecordingQueue::default_capacity + 1);
    constexpr int RESERVED_TIMING_ENTRIES_PER_SECOND = 60;
    std::vector<double> latency_ms;
    latency_ms.reserve(duration * RESERVED_TIMING_ENTRIES_PER_SECOND);
    recording::RecordingQueue queue([&](const core::SampleBatch& b) {
        const auto arrival = arrivals[b.sequence_id % arrivals.size()];
        auto result = writer.write_batch(b);
        if (result) {
            latency_ms.push_back(MILLISECONDS_PER_SECOND *
                                 Seconds(Clock::now() - arrival).count());
        }
        return result;
    }, [&writer] { return writer.flush(); });
    std::vector<double> submit_us;
    submit_us.reserve(duration * RESERVED_TIMING_ENTRIES_PER_SECOND);
    std::atomic<bool> failed{};
    sim.set_data_callback([&](const core::SampleBatch &b) {
        if (failed.load()) {
            return;
        }
        const auto begin = Clock::now();
        arrivals[b.sequence_id % arrivals.size()] = begin;
        if (!queue.submit(b)) {
            failed = true;
        }
        submit_us.push_back(MICROSECONDS_PER_SECOND * Seconds(Clock::now() - begin).count());
    });

    const auto cpu_before = process_cpu_seconds();
    const auto start = Clock::now();
    if (!sim.start_acquisition(mode)) {
        return 1;
    }
    while (!failed.load() && Clock::now() - start < std::chrono::seconds(duration)) {
        constexpr auto STOP_CHECK_INTERVAL = std::chrono::milliseconds(20);
        std::this_thread::sleep_for(STOP_CHECK_INTERVAL);
    }
    const auto stopped = sim.stop_acquisition();
    const auto drain_start = Clock::now();
    queue.finish();
    const auto close_start = Clock::now();
    const auto closed = writer.close(false, recording::ClosureReason::Normal, true, sync_on_close);
    const auto closed_at = Clock::now();
    const double elapsed = Seconds(closed_at - start).count();
    const auto cpu_after = process_cpu_seconds();
#ifdef _WIN32
    IO_COUNTERS io_after{};
    if (have_io_before && GetProcessIoCounters(GetCurrentProcess(), &io_after)) {
        std::cout << "process_write_operations=" << io_after.WriteOperationCount - io_before.WriteOperationCount
                  << "\nprocess_write_bytes=" << io_after.WriteTransferCount - io_before.WriteTransferCount << '\n';
    }
#endif
    const auto& stats = writer.telemetry();
    std::cout << "mode=" << mode_name << "\nchannels=" << channels
              << "\nconfigured_samples_per_channel_per_second=" << hz
              << "\nsync_on_close=" << int(sync_on_close)
              << "\nqueue_drain_ms=" << MILLISECONDS_PER_SECOND * Seconds(close_start - drain_start).count()
              << "\nclose_ms=" << MILLISECONDS_PER_SECOND * Seconds(closed_at - close_start).count()
              << "\nelapsed_seconds=" << elapsed << "\nblocks=" << stats.total_blocks()
              << "\nsamples=" << stats.total_samples() << "\nbytes=" << std::filesystem::file_size(argv[2])
              << "\ndelivered_samples_per_channel_per_second=" << stats.total_samples() / (channels * elapsed)
              << "\nMiB_per_second=" << stats.total_bytes() / (bench::BYTES_PER_MIB * elapsed)
              << "\ngaps=" << stats.gap_count() << "\noverruns=" << stats.overrun_count()
              << "\ndropped_blocks=" << queue.dropped() << '\n';
    if (cpu_after) {
        std::cout << "cpu_seconds=" << *cpu_after << '\n';
    }
    print_peak_memory();
    if (!stopped || !closed || failed ||
        queue.error() != core::DeviceError::None || stats.gap_count() ||
        latency_ms.empty()) {
        return 1;
    }
    std::ranges::sort(latency_ms);
    std::ranges::sort(submit_us);
    auto percentile = [](const auto& values, double fraction) {
        return values[static_cast<size_t>(std::ceil(fraction * values.size())) - 1];
    };
    const auto queue_stats = queue.statistics();
    constexpr double P50_FRACTION = 0.50;
    constexpr double P95_FRACTION = 0.95;
    constexpr double P99_FRACTION = 0.99;
    std::cout << "callback_to_write_p50_ms=" << percentile(latency_ms, P50_FRACTION)
              << "\ncallback_to_write_p95_ms=" << percentile(latency_ms, P95_FRACTION)
              << "\ncallback_to_write_p99_ms=" << percentile(latency_ms, P99_FRACTION)
              << "\nsubmit_p50_us=" << percentile(submit_us, P50_FRACTION)
              << "\nsubmit_p95_us=" << percentile(submit_us, P95_FRACTION)
              << "\nsubmit_p99_us=" << percentile(submit_us, P99_FRACTION)
              << "\nqueue_wait_max_ns=" << queue_stats.max_queue_wait_ns
              << "\nsink_write_max_ns=" << queue_stats.max_write_ns
              << "\nflush_max_ns=" << queue_stats.max_flush_ns
              << "\nqueue_peak_blocks=" << queue.peak_size() << '\n';
    recording::CaptureReader reader;
    if (!reader.open(argv[2])) {
        return 1;
    }
    const auto audit = reader.audit_integrity();
    if (audit.status != recording::CaptureIntegrityStatus::Complete ||
        !audit.has_completion_trailer ||
        audit.total_blocks_found != stats.total_blocks()) {
        return 1;
    }
    std::cout << "verified_blocks=" << reader.valid_blocks_read() << '\n';
    if (cpu_before && cpu_after) {
        const double recording_cpu = *cpu_after - *cpu_before;
        std::cout << "recording_cpu_seconds=" << recording_cpu
                  << "\nrecording_cpu_us_per_block=" << MICROSECONDS_PER_SECOND * recording_cpu / reader.valid_blocks_read() << '\n';
    }
}

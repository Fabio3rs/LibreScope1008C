#include "benchmarks/compression/bench_suites_rt.hpp"

#include "benchmarks/compression/arch_e_v2.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/recording_queue.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace hantek::experimental {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

double thread_cpu_seconds() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1e9;
}

std::chrono::milliseconds to_ms(double seconds) {
    return std::chrono::milliseconds(static_cast<int64_t>(std::llround(seconds * 1000.0)));
}

std::string fmt_seconds(double s) {
    if (s <= 0.0) return "off";
    char buf[32];
    std::snprintf(buf, sizeof(buf), s < 1.0 ? "%.2fs" : "%.0fs", s);
    return buf;
}

bool files_identical(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code ec;
    if (std::filesystem::file_size(a, ec) != std::filesystem::file_size(b, ec) || ec) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    return std::equal(std::istreambuf_iterator<char>(fa), {}, std::istreambuf_iterator<char>(fb));
}

// A real capture loaded in memory and replayed at its own block cadence.
struct ReplaySource {
    std::string name;
    std::vector<core::SampleBatch> batches;
    recording::SampleStorageFormat format{recording::SampleStorageFormat::RawAdc12_Int16};
    uint8_t mask{0};
    double aggregate_rate_hz{0.0};
    double channel_rate_hz{0.0};
    double block_period_s{0.0};
    double payload_bytes_per_s{0.0};
};

std::optional<ReplaySource> load_replay_source(const std::filesystem::path& path) {
    recording::CaptureReader reader;
    if (!reader.open(path)) return std::nullopt;
    auto all = reader.read_all_batches();
    if (!all || all->size() < 2) return std::nullopt;
    ReplaySource src;
    src.name = path.filename().string();
    src.batches = std::move(*all);
    const auto& h = reader.header();
    src.format = static_cast<recording::SampleStorageFormat>(h.sample_format);
    src.mask = h.active_channels_mask;
    src.aggregate_rate_hz = h.sample_rate_hz;
    src.channel_rate_hz = src.batches.front().sample_rate_hz;
    const auto first = src.batches.front().host_timestamp_ns.value_or(0);
    const auto last = src.batches.back().host_timestamp_ns.value_or(0);
    const double span_s = last > first ? static_cast<double>(last - first) / 1e9 : 0.0;
    src.block_period_s = span_s > 0 ? span_s / static_cast<double>(src.batches.size() - 1) : 0.02;
    const bool raw = src.format == recording::SampleStorageFormat::RawAdc12_Int16;
    double bytes = 0;
    for (const auto& b : src.batches) {
        for (size_t ch = 0; ch < 8; ++ch) {
            bytes += raw ? b.raw_channels[ch].size() * 2.0 : b.channels[ch].size() * 4.0;
        }
    }
    src.payload_bytes_per_s = span_s > 0 ? bytes / span_s : 0.0;
    return src;
}

ArchEV2Options e4_options() {
    ArchEV2Options o;
    o.codec = CodecId::Zstd;
    o.level = 1;
    o.raw_filter = RawFilter::Delta1ByteShuffle;
    o.float_filter = FloatFilter::XorByteShuffle;
    o.dir_layout = DirLayout::SoAConstHoisted;
    o.channel_grouping = ChannelGrouping::PerChannel;
    o.target_chunk_bytes = 64 * 1024;
    return o;
}

struct RtResult {
    uint64_t blocks_submitted{0};
    uint64_t drops{0};
    size_t peak_q{0};
    uint64_t max_write_ns{0};
    uint64_t max_wait_ns{0};
    uint64_t max_flush_ns{0};
    size_t peak_in_flight_bytes{0};
    double writer_cpu_s{0.0};
    double wall_s{0.0};
    double close_ms{0.0};
    uint64_t write_bytes{0};
    uint64_t file_bytes{0};
    uint64_t fsync_count{0};
    uint64_t fsync_max_ns{0};
    uint64_t fsync_total_ns{0};
};

// The writer side of one live run. Every callback runs on the queue's writer thread.
struct RtWriter {
    recording::RecordingQueue::Sink sink;
    recording::RecordingQueue::Flush flush;
    recording::RecordingQueue::PendingProbe pending;
    std::function<bool()> close;                       // Called after the queue drained
    std::function<void(RtResult&)> collect;            // Writer-specific counters
};

// Replays src at its native cadence for duration_s through a RecordingQueue.
// stall_s > 0 blocks the writer thread once, stall_at_s into the run.
RtResult run_live(const ReplaySource& src, RtWriter& w, double duration_s,
                  recording::QueueOverflowPolicy policy = recording::QueueOverflowPolicy::StopOnOverflow,
                  double stall_at_s = 0.0, double stall_s = 0.0) {
    RtResult res;
    double writer_cpu = 0.0;
    bool stalled = false;
    const auto start = Clock::now();
    auto sink = [&](const core::SampleBatch& b) -> std::expected<void, core::DeviceError> {
        if (stall_s > 0 && !stalled && Clock::now() - start >= to_ms(stall_at_s)) {
            stalled = true;
            std::this_thread::sleep_for(to_ms(stall_s));
        }
        auto r = w.sink(b);
        writer_cpu = thread_cpu_seconds();
        return r;
    };
    auto flush = [&]() -> std::expected<void, core::DeviceError> {
        auto r = w.flush();
        writer_cpu = thread_cpu_seconds();
        return r;
    };
    const auto io0 = read_proc_io();
    {
        recording::RecordingQueue q(sink, flush, policy, recording::RecordingQueue::default_capacity,
                                    recording::RecordingQueue::default_flush_interval, w.pending);
        const auto period = std::chrono::duration<double>(src.block_period_s);
        for (uint64_t i = 0; Clock::now() - start < std::chrono::duration<double>(duration_s); ++i) {
            core::SampleBatch b = src.batches[i % src.batches.size()];
            b.sequence_id = i;
            b.host_timestamp_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
            (void)q.submit(b);
            ++res.blocks_submitted;
            std::this_thread::sleep_until(start + std::chrono::duration_cast<Clock::duration>(period * (i + 1)));
        }
        q.finish();
        const auto qs = q.statistics();
        res.drops = qs.rejected + qs.abandoned;
        res.peak_q = qs.peak_size;
        res.max_write_ns = qs.max_write_ns;
        res.max_wait_ns = qs.max_queue_wait_ns;
        res.max_flush_ns = qs.max_flush_ns;
        res.peak_in_flight_bytes = qs.peak_in_flight_bytes;
    }
    res.wall_s = std::chrono::duration<double>(Clock::now() - start).count();
    res.writer_cpu_s = writer_cpu;
    const auto c0 = Clock::now();
    (void)w.close();
    res.close_ms = std::chrono::duration<double, std::milli>(Clock::now() - c0).count();
    const auto io1 = read_proc_io();
    res.write_bytes = io1.write_bytes - io0.write_bytes;
    w.collect(res);
    return res;
}

// Arch E (.lsrecx v2) live writer.
struct LiveE {
    ExperimentalChunkWriter ew;
    std::filesystem::path path;
    bool ok{false};

    LiveE(const ReplaySource& src, std::filesystem::path p, ArchEV2Options o) : path(std::move(p)) {
        ok = ew.open(path, src.aggregate_rate_hz, src.mask, src.format, src.channel_rate_hz, 0,
                     recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, o)
                 .has_value();
    }
    RtWriter writer(bool use_probe) {
        RtWriter w;
        w.sink = [this](const core::SampleBatch& b) { return ew.append_batch(b); };
        w.flush = [this]() -> std::expected<void, core::DeviceError> {
            if (auto d = ew.poll_deadline(); !d) return std::unexpected(d.error());
            return ew.flush(false);
        };
        if (use_probe) w.pending = [this] { return ew.pending_blocks() > 0; };
        w.close = [this] { return ew.finalize(recording::ClosureReason::Normal, true, false).has_value(); };
        w.collect = [this](RtResult& r) {
            const auto& st = ew.stats();
            r.fsync_count = st.fsync_count;
            r.fsync_max_ns = st.max_fsync_ns;
            r.fsync_total_ns = st.fsync_ns;
            std::error_code ec;
            r.file_bytes = std::filesystem::file_size(path, ec);
        };
        return w;
    }
};

// Arch A (production CaptureWriter). fsync goes through a second descriptor:
// fsync acts on the inode, so it flushes what the writer's FILE* handed to the kernel.
struct LiveA {
    recording::CaptureWriter cw;
    std::filesystem::path path;
    int sync_fd{-1};
    std::chrono::milliseconds interval{0};
    Clock::time_point last_sync{};
    uint64_t fsync_count{0}, fsync_max_ns{0}, fsync_total_ns{0};
    bool ok{false};

    LiveA(const ReplaySource& src, std::filesystem::path p, std::chrono::milliseconds iv)
        : path(std::move(p)), interval(iv) {
        ok = cw.open(path, src.aggregate_rate_hz, src.mask, src.format, src.channel_rate_hz).has_value();
        if (ok) sync_fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        ok = ok && sync_fd >= 0;
        last_sync = Clock::now();
    }
    ~LiveA() {
        if (sync_fd >= 0) ::close(sync_fd);
    }
    void timed_fsync() {
        const auto t0 = Clock::now();
        (void)::fdatasync(sync_fd);
        const auto ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
        ++fsync_count;
        fsync_total_ns += ns;
        fsync_max_ns = std::max(fsync_max_ns, ns);
        last_sync = Clock::now();
    }
    RtWriter writer() {
        RtWriter w;
        w.sink = [this](const core::SampleBatch& b) { return cw.write_batch(b); };
        w.flush = [this]() -> std::expected<void, core::DeviceError> {
            if (auto r = cw.flush(); !r) return r;
            if (interval.count() > 0 && Clock::now() - last_sync >= interval) timed_fsync();
            return {};
        };
        w.close = [this] {
            const bool closed = cw.close(false, recording::ClosureReason::Normal).has_value();
            timed_fsync(); // Same final durability as Arch E's sync_on_close.
            return closed;
        };
        w.collect = [this](RtResult& r) {
            r.fsync_count = fsync_count;
            r.fsync_max_ns = fsync_max_ns;
            r.fsync_total_ns = fsync_total_ns;
            std::error_code ec;
            r.file_bytes = std::filesystem::file_size(path, ec);
        };
        return w;
    }
};

void print_source(const ReplaySource& s) {
    std::printf("Input: %s (%zu blocks, %.1f blk/s, %.1f KB/s payload, 64 KiB fill time %.1f s)\n",
                s.name.c_str(), s.batches.size(), 1.0 / s.block_period_s, s.payload_bytes_per_s / 1000.0,
                s.payload_bytes_per_s > 0 ? 65536.0 / s.payload_bytes_per_s : 0.0);
}

} // namespace

// ============================================================================
// R3.1 Offline deadline x chunk target x CRC matrix with byte-exact verification
// ============================================================================
int run_deadline_policy_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    const std::vector<double> deadlines = cfg.chunk_deadlines_s.empty()
        ? std::vector<double>{0.5, 1, 5, 30, 60, 120, 0}
        : cfg.chunk_deadlines_s;
    std::cout << "=== R3.1 Chunk deadline policy (block-timestamp clock, E4: SoAConstHoisted + PerChannel, zstd 1) ===\n";
    int rc = 0;
    for (const auto& input : cfg.inputs) {
        const auto src = load_replay_source(input);
        if (!src) {
            std::cerr << "  cannot read " << input << "\n";
            rc = 1;
            continue;
        }
        print_source(*src);
        const auto orig = std::filesystem::file_size(input);
        std::printf("  | deadline | target | crc  | out_B | ratio | chunks | by_deadline | max_window_s | peak_pending_KiB | exact |\n");
        for (const size_t target_kib : {size_t{64}, size_t{256}}) {
            for (const double dl : deadlines) {
                for (const auto crc : {CrcStrategy::KeepInline, CrcStrategy::OmitVerifiedReconstruct}) {
                    auto o = e4_options();
                    o.target_chunk_bytes = target_kib * 1024;
                    o.crc_strategy = crc;
                    o.deadline_clock = DeadlineClock::BlockTimestamp;
                    o.max_chunk_duration = to_ms(dl);
                    o.sync_on_close = false;
                    const auto out = cfg.work_dir / "r3_policy.lsrecx";
                    const auto rec = cfg.work_dir / "r3_policy_rec.lsrec";
                    WriterTimingBreakdown st{};
                    if (!compress_file_arch_e_v2(input, out, o, st)) {
                        std::printf("  | %s | %zu KiB | FAIL compress |\n", fmt_seconds(dl).c_str(), target_kib);
                        rc = 1;
                        continue;
                    }
                    ArchEV2Reader rd;
                    RecoveryReport rep{};
                    const bool exact = rd.open(out) && rd.reconstruct_lsrec(rec, rep) && files_identical(input, rec);
                    if (!exact) rc = 1;
                    const auto sz = std::filesystem::file_size(out);
                    std::printf("  | %s | %zu KiB | %s | %llu | %.2fx | %llu | %llu | %.1f | %.1f | %s |\n",
                                fmt_seconds(dl).c_str(), target_kib,
                                crc == CrcStrategy::KeepInline ? "keep" : "omit",
                                static_cast<unsigned long long>(sz), static_cast<double>(orig) / static_cast<double>(sz),
                                static_cast<unsigned long long>(st.chunks_written),
                                static_cast<unsigned long long>(st.deadline_flushes),
                                static_cast<double>(st.max_chunk_span_ns) / 1e9,
                                static_cast<double>(st.peak_pending_bytes) / 1024.0, exact ? "PASS" : "FAIL");
                }
            }
        }
    }
    return rc;
}

// ============================================================================
// R3.2 Live idle deadline: how long the open chunk stays only in RAM
// ============================================================================
int run_idle_deadline_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== R3.2 Live chunk deadline with idle input (RecordingQueue flush interval 250 ms) ===\n";
    constexpr double kBlockHz = 32.0;
    core::SampleBatch proto;
    proto.sample_rate_hz = 89.11;
    for (int ch = 0; ch < 8; ++ch) proto.raw_channels[ch].resize(3);

    auto make_batch = [&](uint64_t seq) {
        core::SampleBatch b = proto;
        b.sequence_id = seq;
        for (int ch = 0; ch < 8; ++ch)
            for (size_t i = 0; i < 3; ++i)
                b.raw_channels[ch][i] = static_cast<uint16_t>(2048 + 900 * std::sin(0.07 * (seq * 3 + i) + ch));
        return b;
    };

    int rc = 0;
    // A. Stream for 3 s, then nothing for (deadline + 4 s).
    for (const double deadline_s : {2.0, 5.0}) {
        for (const bool probe : {false, true}) {
            const auto path = cfg.work_dir / "r3_idle.lsrecx";
            auto o = e4_options();
            o.max_chunk_duration = to_ms(deadline_s);
            o.sync_on_close = false;
            ExperimentalChunkWriter ew;
            if (!ew.open(path, 89.11 * 8, 0xFF, recording::SampleStorageFormat::RawAdc12_Int16, 89.11, 0,
                         recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, o)) {
                return 1;
            }
            recording::RecordingQueue q(
                [&](const core::SampleBatch& b) { return ew.append_batch(b); },
                [&]() -> std::expected<void, core::DeviceError> {
                    if (auto d = ew.poll_deadline(); !d) return std::unexpected(d.error());
                    return ew.flush(false);
                },
                recording::QueueOverflowPolicy::StopOnOverflow, recording::RecordingQueue::default_capacity,
                recording::RecordingQueue::default_flush_interval,
                probe ? recording::RecordingQueue::PendingProbe([&] { return ew.pending_blocks() > 0; })
                      : recording::RecordingQueue::PendingProbe{});
            const auto start = Clock::now();
            uint64_t seq = 0;
            while (Clock::now() - start < 3s) {
                (void)q.submit(make_batch(seq++));
                std::this_thread::sleep_until(start + std::chrono::duration_cast<Clock::duration>(
                    std::chrono::duration<double>(seq / kBlockHz)));
            }
            const auto idle_from = Clock::now();
            const auto size_at_idle = std::filesystem::file_size(path);
            uintmax_t last_size = size_at_idle;
            double last_growth_s = -1.0;
            while (Clock::now() - idle_from < to_ms(deadline_s + 4.0)) {
                std::this_thread::sleep_for(20ms);
                const auto sz = std::filesystem::file_size(path);
                if (sz != last_size) {
                    last_size = sz;
                    last_growth_s = std::chrono::duration<double>(Clock::now() - idle_from).count();
                }
            }
            q.finish();
            (void)ew.finalize();
            const auto& st = ew.stats();
            const bool persisted = last_growth_s >= 0.0;
            std::printf("  deadline=%.0fs probe=%-3s: blocks=%llu, idle bytes reaching disk=%llu, persisted after %s "
                        "(bound deadline+0.25s=%.2fs), deadline_flushes=%llu, max_lag=%.0f ms\n",
                        deadline_s, probe ? "on" : "off", static_cast<unsigned long long>(seq),
                        static_cast<unsigned long long>(last_size - size_at_idle),
                        persisted ? (std::to_string(last_growth_s).substr(0, 5) + " s").c_str() : "NEVER (until finalize)",
                        deadline_s + 0.25, static_cast<unsigned long long>(st.deadline_flushes),
                        static_cast<double>(st.max_deadline_lag_ns) / 1e6);
            if (probe && (!persisted || last_growth_s > deadline_s + 0.5)) rc = 1;
        }
    }

    // B. Sparse input: one block every 3 s against a 1 s deadline.
    {
        const auto path = cfg.work_dir / "r3_sparse.lsrecx";
        auto o = e4_options();
        o.max_chunk_duration = 1000ms;
        o.sync_on_close = false;
        ExperimentalChunkWriter ew;
        if (!ew.open(path, 89.11 * 8, 0xFF, recording::SampleStorageFormat::RawAdc12_Int16, 89.11, 0,
                     recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, o)) {
            return 1;
        }
        {
            recording::RecordingQueue q(
                [&](const core::SampleBatch& b) { return ew.append_batch(b); },
                [&]() -> std::expected<void, core::DeviceError> {
                    if (auto d = ew.poll_deadline(); !d) return std::unexpected(d.error());
                    return ew.flush(false);
                },
                recording::QueueOverflowPolicy::StopOnOverflow, recording::RecordingQueue::default_capacity,
                recording::RecordingQueue::default_flush_interval, [&] { return ew.pending_blocks() > 0; });
            for (uint64_t s = 0; s < 5; ++s) {
                (void)q.submit(make_batch(s));
                std::this_thread::sleep_for(3s);
            }
            q.finish();
        }
        (void)ew.finalize();
        const auto& st = ew.stats();
        std::printf("  sparse 1 blk/3 s, deadline=1s: chunks=%llu, deadline_flushes=%llu, max_lag=%.0f ms\n",
                    static_cast<unsigned long long>(st.chunks_written),
                    static_cast<unsigned long long>(st.deadline_flushes),
                    static_cast<double>(st.max_deadline_lag_ns) / 1e6);
    }
    return rc;
}

// ============================================================================
// R3.3 fsync cadence on the real storage, Arch A vs Arch E, native block rate
// ============================================================================
int run_fsync_cadence_suite(const BenchConfig& cfg, int duration_sec) {
    std::filesystem::create_directories(cfg.work_dir);
    const std::vector<double> intervals = cfg.fsync_intervals_s.empty()
        ? std::vector<double>{0, 1, 5, 30, 60}
        : cfg.fsync_intervals_s;
    const double chunk_deadline = cfg.chunk_deadlines_s.empty() ? 30.0 : cfg.chunk_deadlines_s.front();
    std::cout << "=== R3.3 fsync cadence (live replay " << duration_sec << " s per run, work_dir="
              << cfg.work_dir << ", E chunk deadline=" << fmt_seconds(chunk_deadline) << ") ===\n";
    int rc = 0;
    for (const auto& input : cfg.inputs) {
        const auto src = load_replay_source(input);
        if (!src) {
            rc = 1;
            continue;
        }
        print_source(*src);
        std::printf("  | arch | fsync | blocks | drops | peak_q | file_B | write_bytes | fsyncs | fsync_max_ms | fsync_total_ms | "
                    "max_wr_ms | max_wait_ms | writer_cpu_%% | close_ms |\n");
        for (const double iv : intervals) {
            for (const char arch : {'A', 'E'}) {
                const auto path = cfg.work_dir / (arch == 'A' ? "r3_fsync.lsrec" : "r3_fsync.lsrecx");
                RtResult r;
                if (arch == 'A') {
                    LiveA a(*src, path, to_ms(iv));
                    if (!a.ok) {
                        rc = 1;
                        continue;
                    }
                    auto w = a.writer();
                    r = run_live(*src, w, duration_sec);
                } else {
                    auto o = e4_options();
                    o.max_chunk_duration = to_ms(chunk_deadline);
                    o.fsync_interval = to_ms(iv);
                    o.sync_on_close = true;
                    LiveE e(*src, path, o);
                    if (!e.ok) {
                        rc = 1;
                        continue;
                    }
                    auto w = e.writer(true);
                    r = run_live(*src, w, duration_sec);
                }
                std::printf("  | %c | %s | %llu | %llu | %zu | %llu | %llu | %llu | %.1f | %.1f | %.2f | %.2f | %.2f | %.1f |\n",
                            arch, fmt_seconds(iv).c_str(), static_cast<unsigned long long>(r.blocks_submitted),
                            static_cast<unsigned long long>(r.drops), r.peak_q,
                            static_cast<unsigned long long>(r.file_bytes), static_cast<unsigned long long>(r.write_bytes),
                            static_cast<unsigned long long>(r.fsync_count), r.fsync_max_ns / 1e6, r.fsync_total_ns / 1e6,
                            r.max_write_ns / 1e6, r.max_wait_ns / 1e6, 100.0 * r.writer_cpu_s / r.wall_s, r.close_ms);
                if (r.drops) rc = 1;
                std::error_code ec;
                std::filesystem::remove(path, ec);
            }
        }
    }
    return rc;
}

// ============================================================================
// R3.4 Writer stall tolerance (DropAndRecordGap, default capacity)
// ============================================================================
int run_stall_tolerance_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    const std::vector<double> stalls = cfg.stall_seconds.empty() ? std::vector<double>{2, 5, 10, 30} : cfg.stall_seconds;
    std::cout << "=== R3.4 Writer stall tolerance (capacity " << recording::RecordingQueue::default_capacity
              << " slots, one stall starting 2 s into the run, Arch E, no periodic fsync) ===\n";
    for (const auto& input : cfg.inputs) {
        const auto src = load_replay_source(input);
        if (!src) continue;
        print_source(*src);
        const double headroom_s = recording::RecordingQueue::default_capacity * src->block_period_s;
        std::printf("  predicted headroom = capacity x block period = %.1f s\n", headroom_s);
        std::printf("  | stall_s | blocks | drops | peak_q | peak_backlog_MiB | max_wait_s |\n");
        for (const double s : stalls) {
            const auto path = cfg.work_dir / "r3_stall.lsrecx";
            auto o = e4_options();
            o.max_chunk_duration = 30s;
            o.sync_on_close = false;
            LiveE e(*src, path, o);
            if (!e.ok) return 1;
            auto w = e.writer(true);
            const auto r = run_live(*src, w, s + 6.0, recording::QueueOverflowPolicy::DropAndRecordGap, 2.0, s);
            std::printf("  | %.0f | %llu | %llu | %zu | %.1f | %.2f |\n", s,
                        static_cast<unsigned long long>(r.blocks_submitted), static_cast<unsigned long long>(r.drops),
                        r.peak_q, r.peak_in_flight_bytes / 1048576.0, r.max_wait_ns / 1e9);
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    }
    return 0;
}

} // namespace hantek::experimental

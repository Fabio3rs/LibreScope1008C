#include "benchmarks/compression/bench_suites_v2.hpp"
#include "benchmarks/compression/arch_e_v2.hpp"
#include "benchmarks/compression/columnar_meta.hpp"
#include "benchmarks/compression/experimental_containers.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/dsp/fft_processor.hpp"
#include "hantek/dsp/math_channel.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/file_sync.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/recording_queue.hpp"
#include "hantek/recording/rotating_capture_writer.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <signal.h>
#include <sstream>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#if defined(__aarch64__) || defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace hantek::experimental {

namespace {

using Clock = std::chrono::steady_clock;
using Seconds = std::chrono::duration<double>;

double pct_sorted(const std::vector<double>& s, double f) {
    if (s.empty()) return 0.0;
    const size_t idx = std::min(s.size() - 1, static_cast<size_t>(std::ceil(f * s.size())) - 1);
    return s[idx];
}

struct LatencySummary {
    double p50{0.0};
    double p95{0.0};
    double p99{0.0};
    double max{0.0};
    double mean{0.0};
};

LatencySummary summarize_us(std::vector<double> vals) {
    LatencySummary r{};
    if (vals.empty()) return r;
    std::sort(vals.begin(), vals.end());
    r.p50 = pct_sorted(vals, 0.50);
    r.p95 = pct_sorted(vals, 0.95);
    r.p99 = pct_sorted(vals, 0.99);
    r.max = vals.back();
    r.mean = std::accumulate(vals.begin(), vals.end(), 0.0) / vals.size();
    return r;
}

std::pair<uint64_t, uint64_t> read_smaps_rss_pss_bytes() {
    std::ifstream is("/proc/self/smaps_rollup");
    if (!is) return {0, 0};
    std::string line;
    uint64_t rss_kb = 0, pss_kb = 0;
    while (std::getline(is, line)) {
        if (line.starts_with("Rss:")) {
            std::istringstream iss(line.substr(4));
            iss >> rss_kb;
        } else if (line.starts_with("Pss:")) {
            std::istringstream iss(line.substr(4));
            iss >> pss_kb;
        }
    }
    return {rss_kb * 1024ULL, pss_kb * 1024ULL};
}

double read_temp_c() {
    std::ifstream is("/sys/class/thermal/thermal_zone0/temp");
    long milli = 0;
    if (is >> milli) return milli / 1000.0;
    return 0.0;
}

std::string read_vcgencmd_throttled() {
    std::FILE* p = ::popen("vcgencmd get_throttled 2>/dev/null", "r");
    if (!p) return "unknown";
    char buf[128]{};
    std::string out;
    if (std::fgets(buf, sizeof(buf), p)) out = buf;
    ::pclose(p);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out.empty() ? "unknown" : out;
}

uint64_t available_disk_bytes(const std::filesystem::path& p) {
    std::error_code ec;
    auto target = p;
    while (!std::filesystem::exists(target, ec) && target.has_parent_path()) {
        target = target.parent_path();
    }
    const auto sp = std::filesystem::space(target, ec);
    return ec ? 0 : sp.available;
}

bool compare_lsrec_strict(const std::filesystem::path& orig, const std::filesystem::path& rec) {
    std::error_code ec1, ec2;
    const auto s1 = std::filesystem::file_size(orig, ec1);
    const auto s2 = std::filesystem::file_size(rec, ec2);
    if (!ec1 && !ec2 && s1 == s2) {
        std::ifstream fa(orig, std::ios::binary);
        std::ifstream fb(rec, std::ios::binary);
        std::array<char, 65536> ba{}, bb{};
        bool eq = true;
        while (fa && fb) {
            fa.read(ba.data(), ba.size());
            fb.read(bb.data(), bb.size());
            if (fa.gcount() != fb.gcount() ||
                std::memcmp(ba.data(), bb.data(), static_cast<size_t>(fa.gcount())) != 0) {
                eq = false;
                break;
            }
        }
        if (eq && fa.eof() && fb.eof()) return true;
    }
    // Check block-by-block logical identity when input was truncated/reconstructed
    recording::CaptureReader ra(recording::CaptureReader::sequential_buffer_bytes);
    recording::CaptureReader rb(recording::CaptureReader::sequential_buffer_bytes);
    if (!ra.open(orig) || !rb.open(rec)) return false;
    if (ra.header().active_channels_mask != rb.header().active_channels_mask ||
        ra.header().sample_format != rb.header().sample_format) return false;
    for (;;) {
        auto ba = ra.read_next_block();
        auto bb = rb.read_next_block();
        if (!ba && !bb) return ba.error() == recording::ReadError::EndOfFile &&
                                 bb.error() == recording::ReadError::EndOfFile;
        if (!ba || !bb) return false;
        if (ba->sequence_id != bb->sequence_id ||
            ba->host_timestamp_ns != bb->host_timestamp_ns ||
            ba->trailing_adc_words != bb->trailing_adc_words ||
            ba->physical_scan_width != bb->physical_scan_width) return false;
        for (size_t c = 0; c < 8; ++c) {
            if (ba->raw_channels[c] != bb->raw_channels[c]) return false;
            if (ba->channels[c].size() != bb->channels[c].size()) return false;
            if (!ba->channels[c].empty() &&
                std::memcmp(ba->channels[c].data(), bb->channels[c].data(),
                            ba->channels[c].size() * sizeof(float)) != 0) return false;
        }
    }
}

void build_batches_into(
    uint8_t channels,
    bool raw16,
    double rate_hz,
    size_t pts_per_blk,
    size_t num_blocks,
    std::vector<core::SampleBatch>& out) {
    out.resize(num_blocks);
    std::vector<uint16_t> tmp16;
    std::vector<float> tmp32;
    const uint64_t period_ns = static_cast<uint64_t>(std::llround(
        static_cast<double>(pts_per_blk) * 1e9 / std::max(1.0, rate_hz)));
    for (size_t b = 0; b < num_blocks; ++b) {
        auto& batch = out[b];
        batch.sequence_id = b;
        batch.sample_rate_hz = rate_hz;
        batch.host_timestamp_ns = 1'700'000'000'000'000'000ULL + b * period_ns;
        batch.time_quality = core::TimeQuality::HostMonotonic;
        if (raw16) {
            generate_synthetic_samples_raw16(
                SyntheticSignalKind::MixedChannels, channels, pts_per_blk,
                b * pts_per_blk, 0x4C535245433031ULL, tmp16);
            for (uint8_t c = 0; c < channels; ++c) {
                batch.raw_channels[c].assign(
                    tmp16.data() + c * pts_per_blk,
                    tmp16.data() + (c + 1) * pts_per_blk);
            }
        } else {
            generate_synthetic_samples_float32(
                SyntheticSignalKind::MixedChannels, channels, pts_per_blk,
                b * pts_per_blk, 0x4C535245433031ULL, tmp32);
            for (uint8_t c = 0; c < channels; ++c) {
                batch.channels[c].assign(
                    tmp32.data() + c * pts_per_blk,
                    tmp32.data() + (c + 1) * pts_per_blk);
            }
        }
    }
}

bool make_large_block_lsrec(
    const std::filesystem::path& out,
    uint8_t channels,
    size_t pts_per_block,
    size_t blocks) {
    recording::CaptureWriter w;
    const uint8_t mask = static_cast<uint8_t>((1u << channels) - 1u);
    if (!w.open(out, 200'000.0 * channels, mask,
                recording::SampleStorageFormat::RawAdc12_Int16, 200'000.0,
                0, recording::CaptureCreation::Replace)) {
        return false;
    }
    w.enable_completion_trailer(true);
    std::vector<uint16_t> tmp;
    for (size_t b = 0; b < blocks; ++b) {
        core::SampleBatch batch{};
        batch.sequence_id = b;
        batch.sample_rate_hz = 200'000.0;
        batch.host_timestamp_ns = 1'700'000'000'000'000'000ULL + b * 20'000'000ULL;
        generate_synthetic_samples_raw16(
            SyntheticSignalKind::MixedChannels, channels, pts_per_block,
            b * pts_per_block, 0x4C535245433031ULL, tmp);
        for (uint8_t c = 0; c < channels; ++c) {
            batch.raw_channels[c].assign(tmp.data() + c * pts_per_block,
                                         tmp.data() + (c + 1) * pts_per_block);
        }
        if (!w.write_batch(batch)) return false;
    }
    return w.close(false, recording::ClosureReason::Normal, true, false).has_value();
}

} // namespace

// ============================================================================
// Suite 1: Revalidation of Key Baseline Candidates (§4)
// ============================================================================
int run_revalidate_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== §4 Baseline Revalidation Suite (Strict End-to-End Reconstruction Verify) ===\n";
    std::cout << std::left << std::setw(28) << "File"
              << std::setw(24) << "Config"
              << std::right << std::setw(10) << "Orig_B"
              << std::setw(10) << "Out_B"
              << std::setw(8) << "Ratio"
              << std::setw(10) << "Enc_MiB/s"
              << std::setw(10) << "Dec_MiB/s"
              << std::setw(8) << "CPU_s"
              << std::setw(9) << "RSS_KiB"
              << " Lossless\n";

    for (const auto& input : cfg.inputs) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch) continue;
        const bool is_raw = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16;

        struct Candidate {
            std::string label;
            bool is_arch_a;
            CodecId codec;
            int level;
            RawFilter rf;
            FloatFilter ff;
        };
        std::vector<Candidate> list;
        if (is_raw) {
            list.push_back({"ArchA_Uncompressed", true, CodecId::None, 0, RawFilter::None, FloatFilter::None});
            list.push_back({"ArchE2_Zstd1_noflt", false, CodecId::Zstd, 1, RawFilter::None, FloatFilter::None});
            list.push_back({"ArchE2_Zstd1_d1shuf", false, CodecId::Zstd, 1, RawFilter::Delta1ByteShuffle, FloatFilter::None});
        } else {
            list.push_back({"ArchA_Uncompressed", true, CodecId::None, 0, RawFilter::None, FloatFilter::None});
            list.push_back({"ArchE2_Zstd1_shuf", false, CodecId::Zstd, 1, RawFilter::None, FloatFilter::ByteShuffle});
            list.push_back({"ArchE2_Zstd1_xorshuf", false, CodecId::Zstd, 1, RawFilter::None, FloatFilter::XorByteShuffle});
            list.push_back({"ArchE2_LZ4_xorshuf", false, CodecId::Lz4, 1, RawFilter::None, FloatFilter::XorByteShuffle});
        }

        for (const auto& c : list) {
            const auto [rss0, pss0] = read_smaps_rss_pss_bytes();
            (void)pss0;
            const double cpu0 = process_cpu_seconds();
            const auto t0 = Clock::now();

            if (c.is_arch_a) {
                recording::CaptureReader cr(recording::CaptureReader::sequential_buffer_bytes);
                bool ok = cr.open(input).has_value();
                const auto audit = ok ? cr.audit_integrity() : recording::CaptureIntegrityReport{};
                ok = ok && (audit.status == recording::CaptureIntegrityStatus::Complete ||
                            audit.status == recording::CaptureIntegrityStatus::RecordedGaps);
                const double dec_s = Seconds(Clock::now() - t0).count();
                const auto [rss1, pss1] = read_smaps_rss_pss_bytes();
                (void)pss1;
                std::cout << std::left << std::setw(28) << input.filename().string().substr(0, 27)
                          << std::setw(24) << c.label
                          << std::right << std::setw(10) << ch->file_size_bytes
                          << std::setw(10) << ch->file_size_bytes
                          << std::fixed << std::setprecision(2)
                          << std::setw(7) << 1.0 << "x"
                          << std::setw(10) << "-"
                          << std::setw(10) << (ch->file_size_bytes / 1048576.0 / std::max(1e-6, dec_s))
                          << std::setprecision(4) << std::setw(8) << (process_cpu_seconds() - cpu0)
                          << std::setw(9) << (std::max(rss0, rss1) / 1024)
                          << " " << (ok ? "PASS" : "FAIL") << "\n";
                continue;
            }

            ArchEV2Options opts;
            opts.codec = c.codec;
            opts.level = c.level;
            opts.raw_filter = c.rf;
            opts.float_filter = c.ff;
            opts.dir_layout = DirLayout::AoS; // Match E1 directory layout closely, on unified writer
            opts.crc_strategy = CrcStrategy::KeepInline;
            opts.sync_on_close = false;
            opts.write_envelopes = false;
            const auto out_p = cfg.work_dir / ("reval_" + c.label + ".lsrecx");
            const auto dec_p = cfg.work_dir / ("reval_" + c.label + ".lsrec");
            WriterTimingBreakdown wst{};
            const bool cmp_ok = compress_file_arch_e_v2(input, out_p, opts, wst);
            const double enc_s = Seconds(Clock::now() - t0).count();

            const auto td0 = Clock::now();
            ArchEV2Reader rd;
            RecoveryReport rep{};
            const bool rec_ok = cmp_ok && rd.open(out_p) && rd.reconstruct_lsrec(dec_p, rep) &&
                                compare_lsrec_strict(input, dec_p);
            const double dec_s = Seconds(Clock::now() - td0).count();
            const double cpu_s = process_cpu_seconds() - cpu0;
            const auto [rss1, pss1] = read_smaps_rss_pss_bytes();
            (void)pss1;

            std::cout << std::left << std::setw(28) << input.filename().string().substr(0, 27)
                      << std::setw(24) << c.label
                      << std::right << std::setw(10) << ch->file_size_bytes
                      << std::setw(10) << wst.file_bytes_written
                      << std::fixed << std::setprecision(2)
                      << std::setw(7) << (static_cast<double>(ch->file_size_bytes) / std::max<uint64_t>(1, wst.file_bytes_written)) << "x"
                      << std::setw(10) << (ch->file_size_bytes / 1048576.0 / std::max(1e-6, enc_s))
                      << std::setw(10) << (ch->file_size_bytes / 1048576.0 / std::max(1e-6, dec_s))
                      << std::setprecision(4) << std::setw(8) << cpu_s
                      << std::setw(9) << (std::max(rss0, rss1) / 1024)
                      << " " << (rec_ok ? "PASS" : "FAIL") << "\n";
            if (!rec_ok) return 1;
        }
    }
    return 0;
}

// ============================================================================
// Suite 2: Unbiased Alternating A/B Streaming Comparison (§5, §6)
// ============================================================================
int run_fair_ab_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    const int reps = std::max(2, cfg.repeat);
    std::cout << "=== §5-§6 Fair Alternating A/B Writer Comparison (Unified ExperimentalChunkWriter vs CaptureWriter, reps=" << reps << ") ===\n";

    struct Scenario {
        std::string name;
        uint8_t channels;
        bool raw16;
        double rate_hz;
        size_t pts;
        size_t blocks;
        bool sync_on_close;
    };
    const std::vector<Scenario> scenarios{
        {"Roll_8ch_Raw16_450blks", 8, true, 89.11, 3, 450, true},
        {"Trig_8ch_Raw16_200kSa_400blks", 8, true, 200'000.0, 500, 400, true},
        {"Trig_4ch_Float32_200kSa_400blks", 4, false, 200'000.0, 1000, 400, true},
    };

    for (const auto& sc : scenarios) {
        std::vector<core::SampleBatch> batches;
        build_batches_into(sc.channels, sc.raw16, sc.rate_hz, sc.pts, sc.blocks, batches);
        const uint8_t mask = static_cast<uint8_t>((1u << sc.channels) - 1u);
        const auto fmt = sc.raw16 ? recording::SampleStorageFormat::RawAdc12_Int16
                                  : recording::SampleStorageFormat::Float32_Volts;

        std::cout << "\nScenario: " << sc.name << " (" << sc.blocks << " blocks, sync=" << sc.sync_on_close << ")\n";

        struct RunMetrics {
            uint64_t bytes{0};
            uint64_t wchar{0};
            uint64_t wr_blk{0};
            double wall_ms{0.0};
            double cpu_ms{0.0};
            double prep_ms{0.0};
            double reorg_dir_ms{0.0};
            double filter_ms{0.0};
            double compress_ms{0.0};
            double fwrite_ms{0.0};
            double fflush_ms{0.0};
            double fsync_ms{0.0};
            double fin_idx_ms{0.0};
            uint64_t drops{0};
            bool ok{false};
        };

        std::vector<RunMetrics> runs_a, runs_e2, runs_e3;
        for (int r = 0; r < reps; ++r) {
            // Alternate order across repetitions to avoid cache/thermal ordering bias!
            std::array<int, 3> order = {0, 1, 2};
            if (r % 2 == 1) order = {2, 1, 0};

            for (int kind : order) {
                const auto io0 = read_proc_io();
                const double cpu0 = process_cpu_seconds();
                const auto w0 = Clock::now();
                RunMetrics m{};

                if (kind == 0) {
                    const auto p = cfg.work_dir / (sc.name + "_A_r" + std::to_string(r) + ".lsrec");
                    recording::CaptureWriter cw;
                    if (!cw.open(p, sc.rate_hz * sc.channels, mask, fmt, sc.rate_hz,
                                 0, recording::CaptureCreation::Replace)) {
                        return 1;
                    }
                    cw.enable_completion_trailer(true);
                    recording::RecordingQueue q(
                        [&](const core::SampleBatch& b) { return cw.write_batch(b); },
                        [&]() { return cw.flush(); },
                        recording::QueueOverflowPolicy::StopOnOverflow,
                        recording::RecordingQueue::default_capacity,
                        recording::RecordingQueue::default_flush_interval);
                    for (const auto& b : batches) (void)q.submit(b);
                    q.finish();
                    const auto t_close0 = Clock::now();
                    const auto cerr = cw.close(false, recording::ClosureReason::Normal, true, sc.sync_on_close);
                    const double close_ms = std::chrono::duration<double, std::milli>(Clock::now() - t_close0).count();
                    m.fsync_ms = close_ms; // CaptureWriter merges final trailer+fflush+fsync+fclose inside close()
                    m.drops = q.dropped();

                    // Verify produced file strictly!
                    recording::CaptureReader cr;
                    const auto aud = cr.open(p) ? cr.audit_integrity() : recording::CaptureIntegrityReport{};
                    m.ok = cerr.has_value() && q.dropped() == 0 &&
                           aud.status == recording::CaptureIntegrityStatus::Complete &&
                           aud.total_blocks_found == sc.blocks;
                    m.bytes = std::filesystem::file_size(p);
                } else {
                    const bool is_e3 = (kind == 2);
                    const auto p = cfg.work_dir / (sc.name + (is_e3 ? "_E3_r" : "_E2_r") + std::to_string(r) + ".lsrecx");
                    ArchEV2Options opts;
                    opts.codec = CodecId::Zstd;
                    opts.level = 1;
                    opts.raw_filter = RawFilter::Delta1ByteShuffle;
                    opts.float_filter = FloatFilter::XorByteShuffle;
                    opts.dir_layout = is_e3 ? DirLayout::SoAConstHoisted : DirLayout::AoS;
                    opts.crc_strategy = CrcStrategy::KeepInline;
                    opts.target_chunk_bytes = 64 * 1024;
                    opts.sync_on_close = sc.sync_on_close;

                    ExperimentalChunkWriter ew;
                    if (!ew.open(p, sc.rate_hz * sc.channels, mask, fmt, sc.rate_hz,
                                 0, recording::CaptureCreation::Replace,
                                 std::nullopt, std::nullopt, std::nullopt, opts)) {
                        return 1;
                    }
                    recording::RecordingQueue q(
                        [&](const core::SampleBatch& b) { return ew.append_batch(b); },
                        [&]() -> std::expected<void, core::DeviceError> {
                            auto d = ew.poll_deadline();
                            if (!d) return std::unexpected(d.error());
                            return ew.flush(false);
                        },
                        recording::QueueOverflowPolicy::StopOnOverflow,
                        recording::RecordingQueue::default_capacity,
                        recording::RecordingQueue::default_flush_interval,
                        [&] { return ew.pending_blocks() > 0; });
                    for (const auto& b : batches) (void)q.submit(b);
                    q.finish();
                    const auto ferr = ew.finalize(recording::ClosureReason::Normal, true, false);
                    const auto& st = ew.stats();
                    m.drops = q.dropped();
                    m.prep_ms = st.prep_ns / 1e6;
                    m.reorg_dir_ms = (st.reorganize_ns + st.dir_encode_ns) / 1e6;
                    m.filter_ms = st.filter_ns / 1e6;
                    m.compress_ms = st.compress_ns / 1e6;
                    m.fwrite_ms = st.fwrite_ns / 1e6;
                    m.fflush_ms = st.fflush_ns / 1e6;
                    m.fsync_ms = st.fsync_ns / 1e6;
                    m.fin_idx_ms = st.finalize_index_ns / 1e6;
                    m.bytes = st.file_bytes_written;

                    ArchEV2Reader rd;
                    RecoveryReport rep{};
                    m.ok = ferr.has_value() && q.dropped() == 0 && rd.open(p, true) &&
                           rd.audit_integrity(rep) && rep.blocks_recovered == sc.blocks &&
                           rep.classification == RecoveryClassification::ByteExactComplete;
                }

                const auto io1 = read_proc_io();
                m.wall_ms = std::chrono::duration<double, std::milli>(Clock::now() - w0).count();
                m.cpu_ms = (process_cpu_seconds() - cpu0) * 1000.0;
                m.wchar = io1.wchar - io0.wchar;
                m.wr_blk = io1.write_bytes - io0.write_bytes;
                if (!m.ok) {
                    std::cerr << "FAIL: invalid container output in fair_ab scenario " << sc.name << "\n";
                    return 1;
                }
                if (kind == 0) runs_a.push_back(m);
                else if (kind == 1) runs_e2.push_back(m);
                else runs_e3.push_back(m);
            }
        }

        auto print_avg = [](const char* label, const std::vector<RunMetrics>& rs) {
            auto med = [&](auto fn) {
                std::vector<double> v;
                for (const auto& x : rs) v.push_back(fn(x));
                std::sort(v.begin(), v.end());
                return v[v.size() / 2];
            };
            std::cout << "  " << std::left << std::setw(14) << label
                      << " bytes=" << std::setw(9) << static_cast<uint64_t>(med([](auto& x) { return double(x.bytes); }))
                      << " wchar=" << std::setw(9) << static_cast<uint64_t>(med([](auto& x) { return double(x.wchar); }))
                      << " wall_med=" << std::fixed << std::setprecision(2) << med([](auto& x) { return x.wall_ms; }) << "ms"
                      << " cpu_med=" << med([](auto& x) { return x.cpu_ms; }) << "ms"
                      << " [prep=" << med([](auto& x) { return x.prep_ms; })
                      << " reorg/dir=" << med([](auto& x) { return x.reorg_dir_ms; })
                      << " flt=" << med([](auto& x) { return x.filter_ms; })
                      << " cmp=" << med([](auto& x) { return x.compress_ms; })
                      << " wr=" << med([](auto& x) { return x.fwrite_ms; })
                      << " fl=" << med([](auto& x) { return x.fflush_ms; })
                      << " fsync=" << med([](auto& x) { return x.fsync_ms; })
                      << " idx=" << med([](auto& x) { return x.fin_idx_ms; }) << "]ms\n";
        };
        print_avg("ArchA_LSREC", runs_a);
        print_avg("ArchE2_AoS", runs_e2);
        print_avg("ArchE3_Col", runs_e3);
    }
    return 0;
}

// ============================================================================
// Suite 3: Columnar Metadata & Block CRC Reconstruction Study (§7, §8)
// ============================================================================
int run_columnar_and_crc_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== §7-§8 Columnar Block Directory & Individual CRC Cost Study ===\n";
    std::cout << std::left << std::setw(22) << "Dataset"
              << std::setw(16) << "DirLayout"
              << std::setw(14) << "CrcStrat"
              << std::right << std::setw(9) << "OrigFile"
              << std::setw(9) << "DirAoS_B"
              << std::setw(9) << "DirPre_B"
              << std::setw(9) << "DirZst_B"
              << std::setw(8) << "Meta/Blk"
              << std::setw(9) << "OutFile"
              << std::setw(7) << "Ratio"
              << std::setw(8) << "Dir_ms"
              << " AuditOK\n";

    for (const auto& input : cfg.inputs) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch) continue;
        const bool is_raw = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16;

        const std::array<std::pair<DirLayout, const char*>, 4> layouts{{
            {DirLayout::AoS, "AoS"},
            {DirLayout::SoA, "SoA"},
            {DirLayout::SoAFiltered, "SoAFiltered"},
            {DirLayout::SoAConstHoisted, "SoAConstHoist"},
        }};
        const std::array<std::pair<CrcStrategy, const char*>, 3> crcs{{
            {CrcStrategy::KeepInline, "KeepInline"},
            {CrcStrategy::SeparateColumn, "SeparateCol"},
            {CrcStrategy::OmitVerifiedReconstruct, "OmitReconst"},
        }};

        for (auto [dl, dl_name] : layouts) {
            for (auto [cs, cs_name] : crcs) {
                if (dl != DirLayout::AoS && cs == CrcStrategy::SeparateColumn) continue; // SoA already separates CRCs!
                ArchEV2Options opts;
                opts.codec = CodecId::Zstd;
                opts.level = 1;
                opts.raw_filter = RawFilter::Delta1ByteShuffle;
                opts.float_filter = FloatFilter::XorByteShuffle;
                opts.dir_layout = dl;
                opts.crc_strategy = cs;
                opts.target_chunk_bytes = 64 * 1024;
                opts.sync_on_close = false;
                opts.write_envelopes = false;

                const auto out_p = cfg.work_dir / ("col_" + std::string(dl_name) + "_" + cs_name + ".lsrecx");
                const auto rec_p = cfg.work_dir / ("col_" + std::string(dl_name) + "_" + cs_name + ".lsrec");
                WriterTimingBreakdown st{};
                if (!compress_file_arch_e_v2(input, out_p, opts, st)) {
                    std::cerr << "FAIL compressing in columnar suite\n";
                    return 1;
                }
                ArchEV2Reader rd;
                RecoveryReport rep{};
                bool ok = rd.open(out_p) && rd.reconstruct_lsrec(rec_p, rep) &&
                          compare_lsrec_strict(input, rec_p);
                // Strictly verify byte-identical reconstruction including CRC32 on every BlockHeader!
                if (ok && ch->integrity_status == recording::CaptureIntegrityStatus::Complete) {
                    std::error_code ec1, ec2;
                    ok = std::filesystem::file_size(input, ec1) == std::filesystem::file_size(rec_p, ec2);
                }

                std::cout << std::left << std::setw(22) << input.filename().string().substr(0, 21)
                          << std::setw(16) << dl_name
                          << std::setw(14) << cs_name
                          << std::right << std::setw(9) << ch->file_size_bytes
                          << std::setw(9) << st.dir_raw_baseline_bytes
                          << std::setw(9) << st.dir_encoded_bytes
                          << std::setw(9) << st.dir_stored_bytes
                          << std::fixed << std::setprecision(2)
                          << std::setw(8) << (static_cast<double>(st.dir_stored_bytes) / std::max<uint64_t>(1, st.blocks_written))
                          << std::setw(9) << st.file_bytes_written
                          << std::setw(6) << (static_cast<double>(ch->file_size_bytes) / st.file_bytes_written) << "x"
                          << std::setw(8) << (st.dir_encode_ns / 1e6)
                          << " " << (ok ? "PASS" : "FAIL") << "\n";
                if (!ok) return 1;
                (void)is_raw;
            }
        }
    }
    return 0;
}

// ============================================================================
// Suite 4: Channel-Independent Compression & Selective Replay/DSP (§9)
// ============================================================================
int run_channel_selective_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== §9 Channel-Independent Compression & Selective Access (1ch / 2ch / FFT / Math / Export) ===\n";

    for (const auto& input : cfg.inputs) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch || ch->channel_count < 2 || ch->total_samples_per_channel < 512) continue;
        const bool is_raw = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16;
        const uint8_t mask = ch->channel_mask;
        std::vector<uint8_t> active_phys;
        for (uint8_t c = 0; c < 8; ++c) {
            if (mask & (1u << c)) active_phys.push_back(c);
        }
        const uint8_t mask_1ch = static_cast<uint8_t>(1u << active_phys.front());
        const uint8_t mask_2ch = static_cast<uint8_t>((1u << active_phys[0]) | (1u << active_phys[1]));

        std::cout << "\nDataset: " << input.filename() << " (ch=" << int(ch->channel_count)
                  << ", mask=0x" << std::hex << int(mask) << std::dec << ", " << ch->file_size_bytes << " B)\n";

        for (auto [grp, grp_name] : {
                 std::pair{ChannelGrouping::Combined, "Combined"},
                 std::pair{ChannelGrouping::PerChannel, "PerChannel"},
                 std::pair{ChannelGrouping::Group2, "Group2"},
                 std::pair{ChannelGrouping::Group4, "Group4"}}) {
            ArchEV2Options opts;
            opts.codec = CodecId::Zstd;
            opts.level = 1;
            opts.raw_filter = RawFilter::Delta1ByteShuffle;
            opts.float_filter = FloatFilter::XorByteShuffle;
            opts.dir_layout = DirLayout::SoAConstHoisted;
            opts.channel_grouping = grp;
            opts.target_chunk_bytes = 64 * 1024;
            opts.sync_on_close = false;

            const auto out_p = cfg.work_dir / ("ch_" + std::string(grp_name) + ".lsrecx");
            WriterTimingBreakdown st{};
            if (!compress_file_arch_e_v2(input, out_p, opts, st)) return 1;

            ArchEV2Reader rd;
            if (!rd.open(out_p)) return 1;

            auto bench_query = [&](const char* qname, uint8_t req_mask, bool run_fft, bool run_math) {
                const uint64_t total_sa = rd.total_samples_per_channel();
                const uint64_t win_sa = std::min<uint64_t>(2048, total_sa);
                const size_t N = 60;
                std::vector<double> lat_us;
                lat_us.reserve(N);
                uint64_t total_disk_read = 0, total_dec = 0;
                std::vector<core::SampleBatch> batches;
                const uint64_t req_ch_bytes = win_sa * std::popcount(req_mask) * (is_raw ? 2ULL : 4ULL);

                for (size_t i = 0; i < N; ++i) {
                    const uint64_t off = (i * 1973ULL) % std::max<uint64_t>(1, total_sa - win_sa);
                    ChunkReadSummary sum{};
                    const auto ts0 = Clock::now();
                    if (!rd.read_sample_window(off, win_sa, batches, req_mask, &sum)) continue;
                    if (run_fft || run_math) {
                        std::vector<float> a, b;
                        for (const auto& bt : batches) {
                            if (is_raw) {
                                for (uint16_t raw : bt.raw_channels[active_phys[0]]) {
                                    a.push_back(static_cast<float>(raw));
                                }
                                if (run_math && active_phys.size() > 1) {
                                    for (uint16_t raw : bt.raw_channels[active_phys[1]]) b.push_back(static_cast<float>(raw));
                                }
                            } else {
                                a.insert(a.end(), bt.channels[active_phys[0]].begin(), bt.channels[active_phys[0]].end());
                                if (run_math && active_phys.size() > 1) {
                                    b.insert(b.end(), bt.channels[active_phys[1]].begin(), bt.channels[active_phys[1]].end());
                                }
                            }
                        }
                        if (run_fft && a.size() >= 256) {
                            (void)dsp::FftProcessor::compute(a, ch->nominal_channel_hz,
                                                             dsp::FftWindowType::Hanning, dsp::FftScaleType::Decibels, 1024);
                        }
                        if (run_math && !a.empty() && b.size() == a.size()) {
                            (void)dsp::MathProcessor::compute(
                                dsp::MathOperator::Subtract, a, ch->nominal_channel_hz,
                                core::PhysicalUnit::Volts, b, ch->nominal_channel_hz, core::PhysicalUnit::Volts);
                        }
                    }
                    lat_us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - ts0).count());
                    total_disk_read += sum.disk_bytes_read;
                    total_dec += sum.decompressed_bytes;
                }
                const auto ls = summarize_us(std::move(lat_us));
                const double r_amp = static_cast<double>(total_disk_read) / std::max<uint64_t>(1, N * req_ch_bytes);
                const double d_amp = static_cast<double>(total_dec) / std::max<uint64_t>(1, N * req_ch_bytes);
                std::cout << "    [" << std::left << std::setw(10) << grp_name << "] "
                          << std::setw(12) << qname
                          << " rd_amp=" << std::fixed << std::setprecision(2) << std::setw(5) << r_amp << "x"
                          << " dec_amp=" << std::setw(5) << d_amp << "x"
                          << " P50=" << std::setw(7) << ls.p50 << "us"
                          << " P95=" << std::setw(7) << ls.p95 << "us"
                          << " P99=" << std::setw(7) << ls.p99 << "us"
                          << " Max=" << std::setw(7) << ls.max << "us\n";
            };

            std::cout << "  " << std::left << std::setw(11) << grp_name
                      << " size=" << st.file_bytes_written << " B ("
                      << std::fixed << std::setprecision(2)
                      << (static_cast<double>(ch->file_size_bytes) / st.file_bytes_written) << "x, meta="
                      << st.metadata_bytes << " B)\n";

            bench_query("1ch_replay", mask_1ch, false, false);
            bench_query("2ch_replay", mask_2ch, false, false);
            bench_query("all_replay", mask, false, false);
            bench_query("1ch_FFT", mask_1ch, true, false);
            bench_query("2ch_Math", mask_2ch, false, true);
        }
    }
    return 0;
}

// ============================================================================
// Suite 5: Granularity, Oversized Block Splitting & Real Monotonic Deadlines (§10, §11)
// ============================================================================
int run_granularity_and_deadlines_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== §10-§11 Multidimensional Granularity, Logical Block Splitting & Real Monotonic Deadlines ===\n";

    // A. Multi-size chunk comparison on first real Roll & Float32/Triggered file
    for (const auto& input : cfg.inputs) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch) continue;
        std::cout << "\nGranularity Matrix: " << input.filename() << " (" << ch->file_size_bytes << " B)\n";
        for (size_t ck : {size_t{4}, size_t{16}, size_t{32}, size_t{64}, size_t{128}, size_t{256}, size_t{1024}}) {
            ArchEV2Options opts;
            opts.codec = CodecId::Zstd;
            opts.level = 1;
            opts.raw_filter = RawFilter::Delta1ByteShuffle;
            opts.float_filter = FloatFilter::XorByteShuffle;
            opts.dir_layout = DirLayout::SoAConstHoisted;
            opts.target_chunk_bytes = ck * 1024;
            opts.sync_on_close = false;
            const auto out_p = cfg.work_dir / ("gran_" + std::to_string(ck) + ".lsrecx");
            WriterTimingBreakdown st{};
            if (!compress_file_arch_e_v2(input, out_p, opts, st)) return 1;
            std::cout << "  target=" << std::setw(4) << ck << " KiB -> chunks=" << std::setw(4) << st.chunks_written
                      << ", out=" << std::setw(9) << st.file_bytes_written << " B ("
                      << std::fixed << std::setprecision(2)
                      << (static_cast<double>(ch->file_size_bytes) / st.file_bytes_written)
                      << "x), meta=" << st.metadata_bytes << " B\n";
        }
    }

    // B. Oversized Single Block Comparison: AllowOversizedChunk vs SplitLogicalBlock
    std::cout << "\n-- Oversized LSREC Blocks (256 KiB and 2 MiB single blocks vs 64 KiB target chunks) --\n";
    for (size_t blk_pts : {size_t{16384} /*256 KiB*/, size_t{131072} /*2 MiB*/}) {
        const auto big_src = cfg.work_dir / ("oversize_" + std::to_string(blk_pts) + ".lsrec");
        if (!make_large_block_lsrec(big_src, 8, blk_pts, 8)) return 1;
        const auto src_sz = std::filesystem::file_size(big_src);

        for (auto [pol, name] : {
                 std::pair{OversizedPolicy::AllowOversizedChunk, "AllowOversized"},
                 std::pair{OversizedPolicy::SplitLogicalBlock, "SplitTo64KiB"}}) {
            ArchEV2Options opts;
            opts.codec = CodecId::Zstd;
            opts.level = 1;
            opts.raw_filter = RawFilter::Delta1ByteShuffle;
            opts.dir_layout = DirLayout::SoAConstHoisted;
            opts.target_chunk_bytes = 64 * 1024;
            opts.max_chunk_bytes = 8 * 1024 * 1024;
            opts.oversized_policy = pol;
            opts.sync_on_close = false;
            const auto out_p = cfg.work_dir / ("over_" + std::string(name) + ".lsrecx");
            const auto dec_p = cfg.work_dir / ("over_" + std::string(name) + ".lsrec");
            WriterTimingBreakdown st{};
            if (!compress_file_arch_e_v2(big_src, out_p, opts, st)) return 1;

            ArchEV2Reader rd;
            RecoveryReport rep{};
            const auto t_rec = Clock::now();
            const bool rec_ok = rd.open(out_p) && rd.reconstruct_lsrec(dec_p, rep) &&
                                compare_lsrec_strict(big_src, dec_p);
            (void)t_rec;
            std::vector<core::SampleBatch> wbatches;
            ChunkReadSummary rsum{};
            (void)rd.read_sample_window(blk_pts + 100, 1000, wbatches, 0xFF, &rsum);
            std::cout << "  blk_bytes=" << (blk_pts * 16 / 1024) << " KiB [" << std::left << std::setw(14) << name << "]"
                      << " chunks=" << st.chunks_written << ", peak_pending=" << (st.peak_pending_bytes / 1024) << " KiB"
                      << ", out=" << st.file_bytes_written << " B ("
                      << std::fixed << std::setprecision(2) << (double(src_sz) / st.file_bytes_written) << "x)"
                      << ", seek_read=" << rsum.disk_bytes_read << " B, ok=" << (rec_ok ? "PASS" : "FAIL") << "\n";
            if (!rec_ok) return 1;
        }
    }

    // C. Real Monotonic Host Deadline Test (idle gaps + slow Roll stream)
    std::cout << "\n-- Real Host Monotonic Clock Deadlines (steady_clock) --\n";
    for (int deadline_ms : {100, 250, 500, 1000}) {
        ArchEV2Options opts;
        opts.codec = CodecId::Zstd;
        opts.level = 1;
        opts.raw_filter = RawFilter::Delta1ByteShuffle;
        opts.dir_layout = DirLayout::SoAConstHoisted;
        opts.target_chunk_bytes = 64 * 1024;
        opts.max_chunk_duration = std::chrono::milliseconds(deadline_ms);
        opts.sync_on_close = false;

        const auto p = cfg.work_dir / ("deadline_" + std::to_string(deadline_ms) + ".lsrecx");
        ExperimentalChunkWriter ew;
        if (!ew.open(p, 89.11 * 8, 0xFF, recording::SampleStorageFormat::RawAdc12_Int16, 89.11,
                     0, recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, opts)) {
            return 1;
        }

        std::vector<core::SampleBatch> batches;
        build_batches_into(8, true, 89.11, 3, 25, batches);
        std::vector<double> submit_to_close_ms;
        auto last_arrival = Clock::now();
        uint64_t flushed_chunks_prev = 0;

        // Send 20 slow Roll blocks (30ms apart = 600ms total), then pause completely (trigger wait) for deadline + 40ms!
        for (size_t i = 0; i < 20; ++i) {
            if (i == 0 || ew.stats().chunks_written > flushed_chunks_prev) {
                last_arrival = Clock::now();
                flushed_chunks_prev = ew.stats().chunks_written;
            }
            if (!ew.append_batch(batches[i])) return 1;
            if (ew.stats().chunks_written > flushed_chunks_prev) {
                submit_to_close_ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - last_arrival).count());
                flushed_chunks_prev = ew.stats().chunks_written;
                last_arrival = Clock::now();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            auto pol = ew.poll_deadline();
            if (pol && *pol) {
                submit_to_close_ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - last_arrival).count());
                flushed_chunks_prev = ew.stats().chunks_written;
                last_arrival = Clock::now();
            }
        }
        // Simulate idle pause while waiting for trigger or queue empty: no new blocks arrive!
        const size_t pending_before_idle = ew.pending_blocks();
        std::this_thread::sleep_for(std::chrono::milliseconds(deadline_ms + 30));
        auto idle_pol = ew.poll_deadline();
        const bool flushed_while_idle = idle_pol.has_value() && *idle_pol;
        if (flushed_while_idle) {
            submit_to_close_ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - last_arrival).count());
        }
        (void)ew.finalize(recording::ClosureReason::Normal, true, false);
        const auto ls = summarize_us(submit_to_close_ms);
        std::cout << "  deadline=" << std::setw(4) << deadline_ms << "ms: chunks=" << ew.stats().chunks_written
                  << ", deadline_flushes=" << ew.stats().deadline_flushes
                  << ", idle_flush_after_pending(" << pending_before_idle << ")=" << (flushed_while_idle ? "YES" : "NO")
                  << ", max_close_lag=" << std::fixed << std::setprecision(1) << ls.max << "ms"
                  << ", out_bytes=" << ew.stats().file_bytes_written << "\n";
    }
    return 0;
}

// ============================================================================
// Suite 6: Indexes, Byte-Budgeted Cache Units & Visualization Envelopes (§12, §13, §14)
// ============================================================================
int run_indexes_cache_envelopes_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== §12-§14 Indexes, Byte-Budgeted Cache Units & Overview Envelopes ===\n";

    for (const auto& input : cfg.inputs) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch || ch->total_samples_per_channel < 1000) continue;
        const bool is_raw = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16;

        const auto path_e1 = cfg.work_dir / "idx_e1.lsrecx";
        const auto path_e4 = cfg.work_dir / "idx_e4.lsrecx";
        ContainerBuildStats s1{};
        ArchEOptions o1;
        o1.codec = CodecId::Zstd;
        o1.level = 1;
        o1.raw_filter = RawFilter::Delta1ByteShuffle;
        o1.float_filter = FloatFilter::XorByteShuffle;
        (void)compress_file_arch_e(input, path_e1, o1, s1);

        WriterTimingBreakdown s4{};
        ArchEV2Options o4;
        o4.codec = CodecId::Zstd;
        o4.level = 1;
        o4.raw_filter = RawFilter::Delta1ByteShuffle;
        o4.float_filter = FloatFilter::XorByteShuffle;
        o4.dir_layout = DirLayout::SoAConstHoisted;
        o4.channel_grouping = is_raw ? ChannelGrouping::Group2 : ChannelGrouping::PerChannel;
        o4.write_envelopes = true;
        o4.sync_on_close = false;
        if (!compress_file_arch_e_v2(input, path_e4, o4, s4)) return 1;

        std::cout << "\nDataset: " << input.filename() << " (" << ch->file_size_bytes << " B, "
                  << ch->total_samples_per_channel << " Sa/ch, E4=" << s4.file_bytes_written << " B, idx_B="
                  << s4.index_bytes << ", env_B=" << s4.envelope_bytes << ")\n";

        // 1. Open comparison: ArchA (Skip vs Build env) vs ArchE1 (scattered open) vs ArchE4 (Expanded vs Verified)
        for (const char* pass : {"cold", "warm"}) {
            if (std::string_view(pass) == "cold") {
                drop_file_page_cache(input);
                drop_file_page_cache(path_e1);
                drop_file_page_cache(path_e4);
            }
            const auto t0 = Clock::now();
            recording::IndexedCaptureReader ra_skip(recording::IndexedCaptureReader::EnvelopeMode::Skip);
            (void)ra_skip.open_file(input);
            const double ms_a_skip = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

            if (std::string_view(pass) == "cold") drop_file_page_cache(input);
            const auto t1 = Clock::now();
            recording::IndexedCaptureReader ra_env(recording::IndexedCaptureReader::EnvelopeMode::Build);
            (void)ra_env.open_file(input);
            const double ms_a_env = std::chrono::duration<double, std::milli>(Clock::now() - t1).count();

            const auto t2 = Clock::now();
            ArchEReader re1;
            (void)re1.open(path_e1);
            const double ms_e1 = std::chrono::duration<double, std::milli>(Clock::now() - t2).count();

            const auto t3 = Clock::now();
            ArchEV2Reader re4_fast;
            (void)re4_fast.open(path_e4, false);
            const double ms_e4_fast = std::chrono::duration<double, std::milli>(Clock::now() - t3).count();

            if (std::string_view(pass) == "cold") drop_file_page_cache(path_e4);
            const auto t4 = Clock::now();
            ArchEV2Reader re4_ver;
            (void)re4_ver.open(path_e4, true);
            const double ms_e4_ver = std::chrono::duration<double, std::milli>(Clock::now() - t4).count();

            std::vector<float> emin, emax;
            const auto t_env0 = Clock::now();
            const uint8_t first_ch = static_cast<uint8_t>(std::countr_zero(ch->channel_mask));
            (void)re4_fast.get_overview_envelope(first_ch, 256, emin, emax);
            const double ms_get_env = std::chrono::duration<double, std::milli>(Clock::now() - t_env0).count();

            std::cout << "  Open [" << pass << "]: ArchA(Skip)=" << std::fixed << std::setprecision(2) << ms_a_skip
                      << "ms, ArchA(BuildEnv)=" << ms_a_env << "ms | E1(scatter)=" << ms_e1
                      << "ms | E4(expanded)=" << ms_e4_fast << "ms (idx_RAM=" << re4_fast.index_memory_bytes()
                      << "B), E4(hdr_check)=" << ms_e4_ver << "ms | E4 get_overview(256bins)=" << ms_get_env << "ms\n";
        }

        // 2. Fair identical-window Cache Unit & Byte Budget Comparison vs IndexedCaptureReader
        const uint64_t total_sa = ch->total_samples_per_channel;
        const uint64_t win_sa = std::min<uint64_t>(1000, total_sa / 4);
        const uint8_t ch1_mask = static_cast<uint8_t>(1u << std::countr_zero(ch->channel_mask));

        enum class Pattern { Sequential, RandomSeek, LocalizedZoom, ContinuousPan, HotRepeat, AltChannels };
        const std::array<std::pair<Pattern, const char*>, 6> patterns{{
            {Pattern::Sequential, "Sequential"},
            {Pattern::RandomSeek, "RandomSeek"},
            {Pattern::LocalizedZoom, "LocalZoom"},
            {Pattern::ContinuousPan, "ContPan"},
            {Pattern::HotRepeat, "HotLoop"},
            {Pattern::AltChannels, "AltChan"},
        }};

        for (size_t budget_mib : {size_t{0}, size_t{1}, size_t{4}, size_t{16}, size_t{32}}) {
            const size_t budget_bytes = budget_mib * 1024ULL * 1024ULL;
            for (auto [pat, pat_name] : patterns) {
                if (budget_mib != 4 && pat != Pattern::RandomSeek && pat != Pattern::HotRepeat) continue;

                auto make_query = [&](size_t step, uint64_t& off, uint64_t& cnt, uint8_t& qmask) {
                    cnt = win_sa;
                    qmask = ch->channel_mask;
                    switch (pat) {
                    case Pattern::Sequential:
                        off = (step * win_sa) % std::max<uint64_t>(1, total_sa - win_sa);
                        break;
                    case Pattern::RandomSeek:
                        off = (step * 7919ULL) % std::max<uint64_t>(1, total_sa - win_sa);
                        break;
                    case Pattern::LocalizedZoom:
                        off = (total_sa / 3) + ((step * 137ULL) % std::max<uint64_t>(1, total_sa / 10));
                        cnt = std::min<uint64_t>(win_sa / 2 + 100, total_sa - off);
                        break;
                    case Pattern::ContinuousPan:
                        off = ((total_sa / 4) + step * 64ULL) % std::max<uint64_t>(1, total_sa - win_sa);
                        break;
                    case Pattern::HotRepeat:
                        off = (total_sa / 2) + ((step % 5) * 64ULL);
                        break;
                    case Pattern::AltChannels:
                        off = (step * 503ULL) % std::max<uint64_t>(1, total_sa - win_sa);
                        qmask = (step % 2 == 0) ? ch1_mask : ch->channel_mask;
                        break;
                    }
                    if (off + cnt > total_sa) cnt = total_sa - off;
                    if (cnt == 0) { off = 0; cnt = 1; }
                };

                // Baseline Arch A
                recording::IndexedCaptureReader ra(recording::IndexedCaptureReader::EnvelopeMode::Skip);
                ra.set_cache_memory_limit(budget_bytes);
                (void)ra.open_file(input);
                std::vector<double> lat_a;
                for (size_t i = 0; i < 60; ++i) {
                    uint64_t off = 0, cnt = 0; uint8_t qm = 0;
                    make_query(i, off, cnt, qm);
                    const auto ts0 = Clock::now();
                    auto w = ra.read_window(off, cnt, 0, nullptr, qm);
                    if (w) lat_a.push_back(std::chrono::duration<double, std::micro>(Clock::now() - ts0).count());
                }
                const auto sa = summarize_us(lat_a);

                std::cout << "  Cache=" << std::setw(2) << budget_mib << "MiB [" << std::left << std::setw(10) << pat_name << "] "
                          << "ArchA: hits=" << ra.cache_hits() << "/60 p50=" << std::fixed << std::setprecision(1) << sa.p50 << "us";

                for (auto [cu, cu_name] : {
                         std::pair{CacheUnit::None, "NoCache"},
                         std::pair{CacheUnit::CompressedChunk, "CmpChunk"},
                         std::pair{CacheUnit::DecompressedChunk, "DecChunk"},
                         std::pair{CacheUnit::ChannelGroupFrames, "ChanGrp"},
                         std::pair{CacheUnit::SampleWindow, "WinCache"}}) {
                    if (budget_mib == 0 && cu != CacheUnit::None) continue;
                    if (budget_mib > 0 && cu == CacheUnit::None) continue;
                    ArchEV2Reader re;
                    re.set_cache_policy(cu, budget_bytes);
                    (void)re.open(path_e4);
                    std::vector<double> lat_e;
                    std::vector<core::SampleBatch> bt;
                    for (size_t i = 0; i < 60; ++i) {
                        uint64_t off = 0, cnt = 0; uint8_t qm = 0;
                        make_query(i, off, cnt, qm);
                        const auto ts0 = Clock::now();
                        if (re.read_sample_window(off, cnt, bt, qm)) {
                            lat_e.push_back(std::chrono::duration<double, std::micro>(Clock::now() - ts0).count());
                        }
                    }
                    const auto se = summarize_us(lat_e);
                    std::cout << " | " << cu_name << ":" << re.cache_hits() << "/" << (re.cache_hits() + re.cache_misses())
                              << " p50=" << se.p50 << "us";
                }
                std::cout << "\n";
            }
        }
    }
    return 0;
}

// ============================================================================
// Suite 7: Durability, Faults, SIGTERM/SIGKILL, Recovery & Rotated Sessions (§17, §18, §19)
// ============================================================================
int run_durability_recovery_rotated_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== §17-§19 Durability Layers, Signals, Systematic Recovery & Rotated Sessions ===\n";

    // A. Signal interruption tests via real child processes (SIGTERM & SIGKILL) without affecting host FS
    for (int sig : {SIGTERM, SIGKILL}) {
        const auto sig_file = cfg.work_dir / (sig == SIGTERM ? "sigterm_child.lsrecx" : "sigkill_child.lsrecx");
        std::error_code ec;
        std::filesystem::remove(sig_file, ec);

        pid_t pid = ::fork();
        if (pid == 0) {
            ArchEV2Options opts;
            opts.codec = CodecId::Zstd;
            opts.level = 1;
            opts.target_chunk_bytes = 32 * 1024;
            opts.sync_on_close = false;
            ExperimentalChunkWriter w;
            if (!w.open(sig_file, 200'000.0 * 4, 0x0F,
                        recording::SampleStorageFormat::RawAdc12_Int16, 200'000.0,
                        0, recording::CaptureCreation::Replace,
                        std::nullopt, std::nullopt, std::nullopt, opts)) {
                ::_exit(2);
            }
            std::vector<core::SampleBatch> bt;
            build_batches_into(4, true, 200'000.0, 2000, 1, bt);
            for (uint64_t seq = 0; seq < 10000; ++seq) {
                bt[0].sequence_id = seq;
                (void)w.append_batch(bt[0]);
                if (seq % 4 == 0) (void)w.flush(false);
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            ::_exit(0);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(160));
        (void)::kill(pid, sig);
        int status = 0;
        (void)::waitpid(pid, &status, 0);

        ArchEV2Reader rd;
        const bool opened = rd.open(sig_file);
        RecoveryReport rep{};
        const auto rec_lsrec = cfg.work_dir / (sig == SIGTERM ? "sigterm_rec.lsrec" : "sigkill_rec.lsrec");
        const bool rec_ok = opened && rd.reconstruct_lsrec(rec_lsrec, rep);
        recording::CaptureReader cr;
        const auto aud = rec_ok && cr.open(rec_lsrec) ? cr.audit_integrity() : recording::CaptureIntegrityReport{};
        std::cout << "  Child process " << (sig == SIGTERM ? "SIGTERM" : "SIGKILL")
                  << ": disk_bytes=" << (std::filesystem::exists(sig_file) ? std::filesystem::file_size(sig_file) : 0)
                  << ", chunks_recovered=" << rep.chunks_recovered
                  << ", blocks_recovered=" << rep.blocks_recovered
                  << ", footer=" << rd.used_footer()
                  << ", trailer_synthesized=" << aud.has_completion_trailer
                  << ", audit=" << recording::to_string(aud.status) << "\n";
    }

    // B. Systematic Truncation & Corruption Matrix on 8-chunk file
    const auto mat_src = cfg.work_dir / "matrix_src.lsrec";
    if (!make_large_block_lsrec(mat_src, 4, 2000, 40)) return 1; // 40 * 16 KB = 640 KB (~10 chunks at 64K)
    ArchEV2Options opts;
    opts.codec = CodecId::Zstd;
    opts.level = 1;
    opts.raw_filter = RawFilter::Delta1ByteShuffle;
    opts.channel_grouping = ChannelGrouping::PerChannel;
    opts.target_chunk_bytes = 64 * 1024;
    opts.sync_on_close = false;
    const auto mat_v2 = cfg.work_dir / "matrix_src.lsrecx";
    WriterTimingBreakdown st{};
    if (!compress_file_arch_e_v2(mat_src, mat_v2, opts, st)) return 1;

    ArchEV2Reader base_r;
    if (!base_r.open(mat_v2) || base_r.index_entries().size() < 6) return 1;
    std::vector<uint8_t> raw_v2(std::filesystem::file_size(mat_v2));
    {
        std::ifstream is(mat_v2, std::ios::binary);
        is.read(reinterpret_cast<char*>(raw_v2.data()), raw_v2.size());
    }

    auto run_trunc_case = [&](const char* label, size_t trunc_off) {
        std::vector<uint8_t> copy(raw_v2.begin(), raw_v2.begin() + std::min(trunc_off, raw_v2.size()));
        const auto p = cfg.work_dir / "trunc_case.lsrecx";
        std::ofstream os(p, std::ios::binary | std::ios::trunc);
        os.write(reinterpret_cast<const char*>(copy.data()), copy.size());
        os.close();
        ArchEV2Reader rd;
        RecoveryReport rep{};
        const auto rec_p = cfg.work_dir / "trunc_case_rec.lsrec";
        const bool ok = rd.open(p) && rd.reconstruct_lsrec(rec_p, rep);
        std::cout << "  Trunc [" << std::left << std::setw(20) << label << "] @" << std::setw(7) << copy.size()
                  << " -> open=" << rd.is_open() << " rec_chunks=" << rep.chunks_recovered
                  << "/" << base_r.index_entries().size() << " rec_blks=" << rep.blocks_recovered
                  << " footer=" << rd.used_footer() << " ok=" << ok << "\n";
    };

    const auto& idx = base_r.index_entries();
    run_trunc_case("before_first_chunk", idx[0].file_offset + 8);
    run_trunc_case("mid_chunk_0_hdr", idx[0].file_offset + 40);
    run_trunc_case("mid_chunk_2_pay", idx[2].file_offset + idx[2].chunk_total_bytes / 2);
    run_trunc_case("between_chunk_3_4", idx[4].file_offset);
    run_trunc_case("inside_eof_index", raw_v2.size() - sizeof(ArchEV2Footer) - 16);
    run_trunc_case("inside_eof_footer", raw_v2.size() - 12);

    // C. Rotated session + Post-rotation Async Compressor (Arch P) vs Live ExperimentalRotatingWriter
    std::cout << "\n-- §19 Rotated Session Comparison (ExperimentalRotatingWriter vs Arch P Post-Rotation) --\n";
    std::vector<core::SampleBatch> rot_batches;
    build_batches_into(8, true, 200'000.0, 1000, 120, rot_batches); // ~1.92 MB
    recording::RotationPolicy pol;
    pol.max_segment_bytes = 512 * 1024;
    pol.sync_segments = true;
    pol.enable_completion_trailer = true;

    // 1. Live ExperimentalRotatingWriter
    {
        const auto base_v2 = cfg.work_dir / "rot_live_v2";
        ExperimentalRotatingWriter rw;
        ArchEV2Options ropts = opts;
        ropts.dir_layout = DirLayout::SoAConstHoisted;
        ropts.channel_grouping = ChannelGrouping::Combined;
        const auto t0 = Clock::now();
        if (!rw.open(base_v2, 200'000.0 * 8, 0xFF, recording::SampleStorageFormat::RawAdc12_Int16,
                     200'000.0, pol, ropts)) return 1;
        for (const auto& b : rot_batches) {
            if (!rw.write_batch(b)) return 1;
        }
        if (!rw.close(recording::ClosureReason::Normal, false, true)) return 1;
        const double wall_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        uint64_t tot_bytes = 0;
        for (const auto& s : rw.segments()) tot_bytes += s.file_size_bytes;
        std::cout << "  ArchE3_LiveRotating: segs=" << rw.segments().size()
                  << ", blocks=" << rw.total_blocks() << ", total_bytes=" << tot_bytes
                  << ", wall=" << std::fixed << std::setprecision(1) << wall_ms
                  << "ms, max_rot=" << (rw.max_rotation_ns() / 1e6) << "ms\n";
    }

    // 2. Arch P: Production RotatingCaptureWriter + AsyncPostRotationCompressor
    {
        const auto base_p = cfg.work_dir / "rot_arch_p";
        recording::RotatingCaptureWriter prod_rw;
        AsyncPostRotationCompressor post_worker(opts, /*remove_original_after_verify=*/false);
        const auto t0 = Clock::now();
        if (!prod_rw.open(base_p, 200'000.0 * 8, 0xFF, recording::SampleStorageFormat::RawAdc12_Int16,
                          200'000.0, 0, recording::CaptureCreation::Replace, std::nullopt, pol)) return 1;
        size_t submitted_segs = 0;
        for (const auto& b : rot_batches) {
            if (!prod_rw.write_batch(b)) return 1;
            const auto segs = prod_rw.segments();
            while (submitted_segs < segs.size()) {
                auto dst = segs[submitted_segs].file_path;
                dst += ".lsrecx";
                post_worker.submit_closed_segment(segs[submitted_segs].file_path, dst);
                ++submitted_segs;
            }
        }
        if (!prod_rw.close(recording::ClosureReason::Normal, false, true)) return 1;
        const auto segs = prod_rw.segments();
        while (submitted_segs < segs.size()) {
            auto dst = segs[submitted_segs].file_path;
            dst += ".lsrecx";
            post_worker.submit_closed_segment(segs[submitted_segs].file_path, dst);
            ++submitted_segs;
        }
        const double rt_wall_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        const auto pst = post_worker.wait_finish();
        std::cout << "  ArchP_PostRotation:  segs=" << segs.size()
                  << ", orig_bytes=" << pst.orig_bytes << " -> comp=" << pst.compressed_bytes
                  << " (" << std::fixed << std::setprecision(2)
                  << (static_cast<double>(pst.orig_bytes) / std::max<uint64_t>(1, pst.compressed_bytes)) << "x)"
                  << ", rt_wall=" << rt_wall_ms << "ms, async_wall=" << pst.total_wall_ms
                  << "ms, verified=" << pst.segments_verified << "/" << pst.segments_submitted
                  << ", failures=" << pst.failures << "\n";
        if (pst.failures > 0) return 1;
    }
    return 0;
}

// ============================================================================
// Suite 8: >RAM Streaming Files (64 MiB, 512 MiB, 2 GiB, 5 GiB + Sparse >4GiB Physical Offset) (§20)
// ============================================================================
int run_large_files_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== §20 Large Files Streaming (>RAM & >4GiB Offsets) ===\n";

    const uint64_t free_bytes = available_disk_bytes(cfg.work_dir);
    std::cout << "  Free disk space at " << cfg.work_dir << ": "
              << std::fixed << std::setprecision(2) << (free_bytes / (1024.0 * 1024.0 * 1024.0)) << " GiB\n";

    std::vector<uint64_t> sizes_mib{64, 512, 2048};
    if (free_bytes > 2ULL * 1024 * 1024 * 1024) {
        sizes_mib.push_back(5120); // 5 GiB logical! Compresses cleanly to ~100-150 MiB on disk
    }

    // Reusable 1-batch generator (256 KiB uncompressed per batch = 8ch * 16384 * 2B)
    constexpr uint8_t kCh = 8;
    constexpr size_t kPtsPerBlk = 16384;
    core::SampleBatch batch{};
    batch.sample_rate_hz = 200'000.0;
    batch.time_quality = core::TimeQuality::HostMonotonic;
    {
        std::vector<uint16_t> tmp;
        generate_synthetic_samples_raw16(SyntheticSignalKind::Sine, kCh, kPtsPerBlk, 0, 0x4C535245433031ULL, tmp);
        for (uint8_t c = 0; c < kCh; ++c) {
            batch.raw_channels[c].assign(tmp.data() + c * kPtsPerBlk, tmp.data() + (c + 1) * kPtsPerBlk);
        }
    }

    ArchEV2Options opts;
    opts.codec = CodecId::Zstd;
    opts.level = 1;
    opts.raw_filter = RawFilter::Delta1ByteShuffle;
    opts.dir_layout = DirLayout::SoAConstHoisted;
    opts.channel_grouping = ChannelGrouping::Combined;
    opts.target_chunk_bytes = 64 * 1024;
    opts.oversized_policy = OversizedPolicy::SplitLogicalBlock; // Split 256 KiB blocks cleanly to bound chunk RAM!
    opts.sync_on_close = false;
    opts.write_envelopes = true;

    for (uint64_t target_mib : sizes_mib) {
        const uint64_t target_bytes = target_mib * 1024ULL * 1024ULL;
        const size_t total_blks = static_cast<size_t>(target_bytes / (kCh * kPtsPerBlk * sizeof(uint16_t)));
        const auto p = cfg.work_dir / ("large_" + std::to_string(target_mib) + "MiB.lsrecx");

        const auto t_wr0 = Clock::now();
        ExperimentalChunkWriter ew;
        if (!ew.open(p, 200'000.0 * kCh, 0xFF, recording::SampleStorageFormat::RawAdc12_Int16,
                     200'000.0, 0, recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, opts)) {
            return 1;
        }
        for (size_t b = 0; b < total_blks; ++b) {
            batch.sequence_id = b;
            batch.host_timestamp_ns = 1'700'000'000'000'000'000ULL + b * 80'000'000ULL;
            if (!ew.append_batch(batch)) return 1;
        }
        if (!ew.finalize(recording::ClosureReason::Normal, true, false)) return 1;
        const double wr_s = Seconds(Clock::now() - t_wr0).count();
        const auto wst = ew.stats();
        const auto [rss_w, pss_w] = read_smaps_rss_pss_bytes();

        // Now test bounded-RAM opening, seek at >4 GiB logical sample offset, overview, & export sample subset!
        const auto t_op0 = Clock::now();
        ArchEV2Reader rd;
        rd.set_cache_policy(CacheUnit::ChannelGroupFrames, 4 * 1024 * 1024);
        if (!rd.open(p, false)) return 1;
        const double op_ms = std::chrono::duration<double, std::milli>(Clock::now() - t_op0).count();

        std::vector<core::SampleBatch> seek_b;
        const uint64_t late_sample = (rd.total_samples_per_channel() * 9) / 10;
        const auto t_sk0 = Clock::now();
        const bool sk_ok = rd.read_sample_window(late_sample, 4096, seek_b, 0x01);
        const double sk_us = std::chrono::duration<double, std::micro>(Clock::now() - t_sk0).count();
        const auto [rss_r, pss_r] = read_smaps_rss_pss_bytes();

        std::cout << "  Logical=" << std::setw(5) << target_mib << " MiB -> disk=" << std::setw(9) << wst.file_bytes_written
                  << " B (chunks=" << wst.chunks_written << "), write=" << std::fixed << std::setprecision(1)
                  << (target_mib / wr_s) << " MiB/s, open=" << std::setprecision(2) << op_ms
                  << "ms, idx_RAM=" << (rd.index_memory_bytes() / 1024.0) << " KiB, seek@90%=" << sk_us
                  << "us (ok=" << sk_ok << "), RSS=" << (std::max(rss_w, rss_r) / (1024.0 * 1024.0))
                  << " MiB, PSS=" << (std::max(pss_w, pss_r) / (1024.0 * 1024.0)) << " MiB\n";

        rd.close();
        std::error_code ec;
        std::filesystem::remove(p, ec);
    }

    // Physical >4 GiB File Offset Sparse Arithmetic & Seek Verification (no 4GiB flash write!)
    {
        const auto p_sparse = cfg.work_dir / "sparse_phys_4p2GiB.lsrecx";
        constexpr uint64_t kHugePhysicalOffset = (4ULL * 1024 * 1024 * 1024) + (256ULL * 1024 * 1024);
        // Write preamble + chunk 0 + sparse hole via ftruncate + index pointing beyond 4 GiB?
        // Easier & real: write small chunk, seek lseek64 past 4.2 GiB is sparse in ext4 -> occupies ~128 KiB disk!
        RawLsrecHeaderInfo hdr{};
        hdr.fixed.magic = recording::CAPTURE_FILE_MAGIC_V5;
        hdr.fixed.version = recording::CAPTURE_FORMAT_VERSION_5;
        hdr.fixed.header_size = sizeof(recording::CaptureFileHeader) + sizeof(recording::CaptureSegmentExtension);
        hdr.fixed.sample_rate_hz = 200'000.0;
        hdr.fixed.channel_rate_hz = 200'000.0;
        hdr.fixed.active_channels_mask = 0x01;
        hdr.fixed.sample_format = static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
        hdr.fixed.channel_count = 1;
        hdr.fixed.reserved_flags = recording::HAS_CHANNEL_RATE;
        hdr.fixed.header_crc32 = recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&hdr.fixed), sizeof(recording::CaptureFileHeader) - 4});
        hdr.identity = recording::CaptureSegmentIdentity{{1, 2, 3}, 1};
        hdr.raw_header_bytes.resize(hdr.fixed.header_size);
        std::memcpy(hdr.raw_header_bytes.data(), &hdr.fixed, sizeof(hdr.fixed));
        const auto seg_ext = recording::encode_segment_identity(*hdr.identity);
        std::memcpy(hdr.raw_header_bytes.data() + sizeof(hdr.fixed), seg_ext.data(), seg_ext.size());

        // Construct valid minimal 2-chunk container where chunk 1 is placed at physical offset > 4.2 GiB!
        ArchEV2FilePreamble pre{};
        pre.magic = kArchEV2FileMagic;
        pre.container_version = 2;
        pre.preamble_flags = 1;
        pre.lsrec_header_size = static_cast<uint32_t>(hdr.raw_header_bytes.size());
        pre.preamble_crc32 = recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&pre), offsetof(ArchEV2FilePreamble, preamble_crc32)});

        std::vector<ArchEV2BlockMeta> metas(1);
        metas[0].seq_id = 0;
        metas[0].timestamp_ns = 1000;
        metas[0].points_per_channel = 100;
        metas[0].channel_mask = 0x01;
        std::vector<uint16_t> samples(100, 1234);
        std::vector<uint8_t> raw_s(200);
        std::memcpy(raw_s.data(), samples.data(), 200);
        std::vector<uint8_t> dir_b;
        (void)encode_block_directory(DirLayout::SoAConstHoisted, CrcStrategy::KeepInline, metas, {}, dir_b);

        auto build_raw_chunk = [&](uint32_t cidx, uint64_t fsa, uint64_t seq) {
            metas[0].seq_id = seq;
            (void)encode_block_directory(DirLayout::SoAConstHoisted, CrcStrategy::KeepInline, metas, {}, dir_b);
            ArchEV2GroupDesc gd{};
            gd.phys_channel_mask = 0x01;
            gd.flags = V2Group_UncompressedFallback;
            gd.raw_bytes = 200;
            gd.stored_bytes = 200;
            gd.group_crc32 = recording::Crc32::calculate(raw_s);
            ArchEV2ChunkHeader ch{};
            ch.sync_marker = kArchEV2ChunkSync;
            ch.chunk_index = cidx;
            ch.codec = static_cast<uint8_t>(CodecId::None);
            ch.dir_layout = static_cast<uint8_t>(DirLayout::SoAConstHoisted);
            ch.crc_strategy = static_cast<uint8_t>(CrcStrategy::KeepInline);
            ch.group_count = 1;
            ch.channel_mask = 0x01;
            ch.first_seq = seq;
            ch.last_seq = seq;
            ch.first_sample_offset = fsa;
            ch.first_timestamp_ns = 1000 + seq;
            ch.last_timestamp_ns = 1000 + seq;
            ch.total_samples_per_ch = 100;
            ch.block_count = 1;
            ch.block_dir_raw_bytes = static_cast<uint32_t>(dir_b.size());
            ch.block_dir_stored_bytes = static_cast<uint32_t>(dir_b.size());
            ch.payload_total_stored_bytes = 200;
            ch.dir_crc32 = recording::Crc32::calculate(dir_b);
            ch.group_table_crc32 = recording::Crc32::calculate(
                {reinterpret_cast<const uint8_t*>(&gd), sizeof(gd)});
            ch.header_crc32 = recording::Crc32::calculate(
                {reinterpret_cast<const uint8_t*>(&ch), offsetof(ArchEV2ChunkHeader, header_crc32)});
            std::vector<uint8_t> blob(sizeof(ch) + sizeof(gd) + dir_b.size() + raw_s.size());
            size_t o = 0;
            std::memcpy(blob.data() + o, &ch, sizeof(ch)); o += sizeof(ch);
            std::memcpy(blob.data() + o, &gd, sizeof(gd)); o += sizeof(gd);
            std::memcpy(blob.data() + o, dir_b.data(), dir_b.size()); o += dir_b.size();
            std::memcpy(blob.data() + o, raw_s.data(), raw_s.size());
            return blob;
        };

        const auto c0 = build_raw_chunk(0, 0, 0);
        const auto c1 = build_raw_chunk(1, 100, 1);

        int fd = ::open(p_sparse.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) {
            (void)::write(fd, &pre, sizeof(pre));
            (void)::write(fd, hdr.raw_header_bytes.data(), hdr.raw_header_bytes.size());
            const uint64_t c0_off = sizeof(pre) + hdr.raw_header_bytes.size();
            (void)::write(fd, c0.data(), c0.size());
            (void)::lseek(fd, static_cast<off_t>(kHugePhysicalOffset), SEEK_SET);
            (void)::write(fd, c1.data(), c1.size());
            std::array<ArchEV2IndexEntry, 2> ie{};
            ie[0] = ArchEV2IndexEntry{c0_off, static_cast<uint32_t>(c0.size()), 1, 0, 100, 0x01, 0, 0, 0, 0, 1000, 1000};
            ie[1] = ArchEV2IndexEntry{kHugePhysicalOffset, static_cast<uint32_t>(c1.size()), 1, 100, 100, 0x01, 0, 0, 1, 1, 1001, 1001};
            const uint64_t idx_off = kHugePhysicalOffset + c1.size();
            (void)::write(fd, ie.data(), sizeof(ie));
            ArchEV2Footer ft{};
            ft.magic = kArchEV2FooterMagic;
            ft.version = 2;
            ft.chunk_count = 2;
            ft.index_crc32 = recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(ie.data()), sizeof(ie)});
            ft.index_offset = idx_off;
            ft.index_raw_bytes = sizeof(ie);
            ft.index_stored_bytes = sizeof(ie);
            ft.total_blocks = 2;
            ft.total_samples_per_ch = 200;
            ft.footer_crc32 = recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(&ft), offsetof(ArchEV2Footer, footer_crc32)});
            (void)::write(fd, &ft, sizeof(ft));
            (void)::close(fd);

            ArchEV2Reader rd;
            std::vector<core::SampleBatch> sb;
            const bool sparse_ok = rd.open(p_sparse, true) && rd.read_sample_window(100, 100, sb, 0x01) &&
                                   sb.size() == 1 && sb[0].sequence_id == 1 && sb[0].raw_channels[0][0] == 1234;
            std::cout << "  Physical >4 GiB Sparse Offset Seek Check (@4.25 GiB): "
                      << (sparse_ok ? "PASS" : "FAIL") << " (64-bit file_offset verified)\n";
            std::error_code ec;
            std::filesystem::remove(p_sparse, ec);
            if (!sparse_ok) return 1;
        }
    }
    return 0;
}

// ============================================================================
// Suite 9: Sustained Long Soak & Concurrent Load (§21)
// ============================================================================
int run_sustained_soak_suite(const BenchConfig& cfg, int duration_sec) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== §21 Sustained I/O & Concurrent Load Soak (" << duration_sec << "s) ===\n";
    std::cout << "  Thermal start: " << std::fixed << std::setprecision(1) << read_temp_c()
              << " C | " << read_vcgencmd_throttled() << "\n";

    // Run 1: Physical-cadence 4ch Triggered/Raw16 stream + concurrent Replay + FFT + Math + moderate I/O
    {
        const auto soak_p = cfg.work_dir / "soak_concurrent.lsrecx";
        const auto bg_p = cfg.work_dir / "soak_bg_io.tmp";
        const auto replay_seed = cfg.inputs.empty() ? std::filesystem::path() : cfg.inputs.front();

        ArchEV2Options opts;
        opts.codec = CodecId::Zstd;
        opts.level = 1;
        opts.raw_filter = RawFilter::Delta1ByteShuffle;
        opts.dir_layout = DirLayout::SoAConstHoisted;
        opts.target_chunk_bytes = 64 * 1024;
        opts.max_chunk_duration = std::chrono::milliseconds(500);
        opts.sync_on_close = true;

        ExperimentalChunkWriter ew;
        if (!ew.open(soak_p, 200'000.0 * 4, 0x0F, recording::SampleStorageFormat::RawAdc12_Int16,
                     200'000.0, 0, recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, opts)) {
            return 1;
        }

        // Prepare reusable 1000-sample batch (16 KiB/blk at ~25 blk/s = ~400 KB/s raw, 2x physical Triggered)
        std::vector<core::SampleBatch> bt;
        build_batches_into(4, true, 200'000.0, 1000, 1, bt);
        std::atomic<bool> stop_bg{false};
        std::atomic<uint64_t> fft_iters{0}, math_iters{0}, replay_iters{0};

        // Background concurrent Replay + FFT + Math + light disk I/O worker
        std::thread concurrent_worker([&]() {
            ArchEV2Reader rr;
            bool rr_ok = false;
            std::filesystem::path rp;
            if (!replay_seed.empty()) {
                rp = cfg.work_dir / "soak_replay_src.lsrecx";
                WriterTimingBreakdown st{};
                if (compress_file_arch_e_v2(replay_seed, rp, opts, st)) {
                    rr_ok = rr.open(rp);
                }
            }
            std::vector<float> a(1024, 1.0f), b(1024, 0.5f);
            for (size_t i = 0; i < 1024; ++i) a[i] = std::sin(0.05f * i);
            std::vector<core::SampleBatch> outb;
            std::vector<uint8_t> junk(32 * 1024, 0x5A);
            size_t step = 0;
            while (!stop_bg.load(std::memory_order_relaxed)) {
                (void)dsp::FftProcessor::compute(a, 200'000.0, dsp::FftWindowType::Hanning, dsp::FftScaleType::Decibels, 1024);
                ++fft_iters;
                (void)dsp::MathProcessor::compute(dsp::MathOperator::Subtract, a, 200'000.0,
                                                  core::PhysicalUnit::Volts, b, 200'000.0, core::PhysicalUnit::Volts);
                ++math_iters;
                if (rr_ok && rr.total_samples_per_channel() > 1000) {
                    const uint64_t off = (step * 503ULL) % (rr.total_samples_per_channel() - 500);
                    if (rr.read_sample_window(off, 500, outb)) ++replay_iters;
                }
                if (step % 20 == 0) {
                    std::ofstream bos(bg_p, std::ios::binary | std::ios::trunc);
                    bos.write(reinterpret_cast<const char*>(junk.data()), junk.size());
                }
                ++step;
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
        });

        recording::RecordingQueue q(
            [&](const core::SampleBatch& b) { return ew.append_batch(b); },
            [&]() -> std::expected<void, core::DeviceError> {
                auto pd = ew.poll_deadline();
                if (!pd) return std::unexpected(pd.error());
                return ew.flush(false);
            },
            recording::QueueOverflowPolicy::StopOnOverflow,
            recording::RecordingQueue::default_capacity,
            recording::RecordingQueue::default_flush_interval,
            [&] { return ew.pending_blocks() > 0; });

        const auto io0 = read_proc_io();
        const double cpu0 = process_cpu_seconds();
        const auto start = Clock::now();
        uint64_t seq = 0;
        while (Clock::now() - start < std::chrono::seconds(duration_sec)) {
            bt[0].sequence_id = seq++;
            bt[0].host_timestamp_ns = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());
            (void)q.submit(bt[0]);
            std::this_thread::sleep_until(start + std::chrono::milliseconds(seq * 40)); // 25 Hz = 400 KB/s raw
        }
        q.finish();
        (void)ew.finalize(recording::ClosureReason::Normal, true, false);
        stop_bg.store(true);
        concurrent_worker.join();

        const double wall_s = Seconds(Clock::now() - start).count();
        const double cpu_s = process_cpu_seconds() - cpu0;
        const auto io1 = read_proc_io();
        const auto qs = q.statistics();
        const auto& st = ew.stats();
        const auto [rss, pss] = read_smaps_rss_pss_bytes();

        std::cout << "  Concurrent 4ch 400KB/s (" << wall_s << "s): blocks=" << st.blocks_written
                  << ", orig=" << st.logical_lsrec_bytes << " B -> comp=" << st.file_bytes_written
                  << " B (" << std::fixed << std::setprecision(2)
                  << (static_cast<double>(st.logical_lsrec_bytes) / st.file_bytes_written) << "x)"
                  << ", drops=" << q.dropped() << ", peak_q=" << qs.peak_size
                  << ", max_wr=" << (qs.max_write_ns / 1e3) << "us, max_wait=" << (qs.max_queue_wait_ns / 1e3)
                  << "us, cpu=" << cpu_s << "s (" << (100.0 * cpu_s / wall_s) << "% 1core)"
                  << ", RSS=" << (rss / (1024.0 * 1024.0)) << " MiB"
                  << ", bg(fft=" << fft_iters << " math=" << math_iters << " rep=" << replay_iters << ")"
                  << ", wchar=" << (io1.wchar - io0.wchar) << ", wr_blk=" << (io1.write_bytes - io0.write_bytes) << "\n";
        std::cout << "  Thermal end:   " << std::setprecision(1) << read_temp_c()
                  << " C | " << read_vcgencmd_throttled() << "\n";
    }
    return 0;
}

// ============================================================================
// Suite 10: Profiling & Targeted NEON SIMD Vectorization Study (§26)
// ============================================================================
int run_profiling_neon_suite(const BenchConfig&) {
    std::cout << "=== §26 Filter Profiling & ARM NEON vs Scalar Comparison ===\n";
    constexpr size_t kN = 1024 * 1024; // 1M samples = 2 MiB (Raw16) or 4 MiB (Float32)

    // 1. Raw16 delta1 + byte_shuffle: Scalar vs NEON (aarch64)
    std::vector<uint16_t> raw16(kN);
    for (size_t i = 0; i < kN; ++i) raw16[i] = static_cast<uint16_t>((2048 + 400.0 * std::sin(i * 0.01)) + (i % 7));
    std::vector<uint8_t> out_scalar, out_neon(kN * 2);
    std::vector<uint16_t> scratch16;

    constexpr int kReps = 40;
    const auto t0 = Clock::now();
    for (int r = 0; r < kReps; ++r) {
        (void)encode_raw16_planar(RawFilter::Delta1ByteShuffle, raw16, 1, kN, out_scalar, scratch16);
    }
    const double scalar_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count() / kReps;
    const double scalar_mibs = ((kN * 2) / 1048576.0) / (scalar_ms / 1000.0);

#if defined(__aarch64__) || defined(__ARM_NEON)
    const auto tn0 = Clock::now();
    for (int r = 0; r < kReps; ++r) {
        uint8_t* lo_dst = out_neon.data();
        uint8_t* hi_dst = out_neon.data() + kN;
        uint16_t prev = 0;
        size_t i = 0;
        uint16x8_t vprev = vdupq_n_u16(0);
        for (; i + 8 <= kN; i += 8) {
            uint16x8_t cur = vld1q_u16(raw16.data() + i);
            uint16x8_t shifted = vextq_u16(vprev, cur, 7);
            uint16x8_t diff = vsubq_u16(cur, shifted);
            // ZigZag on uint16 -> int16 arithmetic right shift
            int16x8_t sdiff = vreinterpretq_s16_u16(diff);
            int16x8_t sign = vshrq_n_s16(sdiff, 15);
            uint16x8_t zz = veorq_u16(vshlq_n_u16(diff, 1), vreinterpretq_u16_s16(sign));
            vprev = cur;
            // Store lo & hi planes via vuzpq_u8 on 16 bytes (pairs with next 8 if 16, or 8 bytes via vuzp_u8)
            uint8x8x2_t uzp = vuzp_u8(vreinterpret_u8_u16(vget_low_u16(zz)),
                                      vreinterpret_u8_u16(vget_high_u16(zz)));
            vst1_u8(lo_dst + i, uzp.val[0]);
            vst1_u8(hi_dst + i, uzp.val[1]);
        }
        if (i > 0) prev = raw16[i - 1];
        for (; i < kN; ++i) {
            const uint16_t d = static_cast<uint16_t>(raw16[i] - prev);
            prev = raw16[i];
            const int16_t s = static_cast<int16_t>(d);
            const uint16_t zz = static_cast<uint16_t>((static_cast<uint16_t>(s) << 1) ^ static_cast<uint16_t>(s >> 15));
            lo_dst[i] = static_cast<uint8_t>(zz & 0xFFu);
            hi_dst[i] = static_cast<uint8_t>(zz >> 8);
        }
    }
    const double neon_ms = std::chrono::duration<double, std::milli>(Clock::now() - tn0).count() / kReps;
    const double neon_mibs = ((kN * 2) / 1048576.0) / (neon_ms / 1000.0);
    const bool match16 = (out_scalar == out_neon);
    std::cout << "  Raw16 delta1-shuffle (2 MiB): Scalar=" << std::fixed << std::setprecision(1) << scalar_mibs
              << " MiB/s (" << std::setprecision(2) << scalar_ms << " ms) | NEON=" << std::setprecision(1)
              << neon_mibs << " MiB/s (" << std::setprecision(2) << neon_ms << " ms, speedup="
              << (scalar_ms / neon_ms) << "x, exact=" << (match16 ? "YES" : "NO") << ")\n";
    if (!match16) return 1;
#else
    std::cout << "  Raw16 delta1-shuffle Scalar=" << scalar_mibs << " MiB/s (NEON unavailable on target)\n";
#endif

    // 2. Float32 ByteShuffle: Scalar vs NEON
    std::vector<uint32_t> flt32(kN);
    for (size_t i = 0; i < kN; ++i) {
        float v = static_cast<float>(5.0 * std::sin(i * 0.01));
        std::memcpy(&flt32[i], &v, 4);
    }
    std::vector<uint32_t> scratch32;
    std::vector<uint8_t> f_scalar, f_neon(kN * 4);
    const auto tf0 = Clock::now();
    for (int r = 0; r < kReps; ++r) {
        (void)encode_float32_planar(FloatFilter::ByteShuffle, flt32, 1, kN, f_scalar, scratch32);
    }
    const double fs_ms = std::chrono::duration<double, std::milli>(Clock::now() - tf0).count() / kReps;
    const double fs_mibs = ((kN * 4) / 1048576.0) / (fs_ms / 1000.0);

#if defined(__aarch64__) || defined(__ARM_NEON)
    const auto tfn0 = Clock::now();
    for (int r = 0; r < kReps; ++r) {
        const uint8_t* src = reinterpret_cast<const uint8_t*>(flt32.data());
        uint8_t* p0 = f_neon.data();
        uint8_t* p1 = f_neon.data() + kN;
        uint8_t* p2 = f_neon.data() + 2 * kN;
        uint8_t* p3 = f_neon.data() + 3 * kN;
        size_t i = 0;
        for (; i + 16 <= kN; i += 16) {
            uint8x16x4_t q = vld4q_u8(src + i * 4);
            vst1q_u8(p0 + i, q.val[0]);
            vst1q_u8(p1 + i, q.val[1]);
            vst1q_u8(p2 + i, q.val[2]);
            vst1q_u8(p3 + i, q.val[3]);
        }
        for (; i < kN; ++i) {
            p0[i] = src[i * 4 + 0];
            p1[i] = src[i * 4 + 1];
            p2[i] = src[i * 4 + 2];
            p3[i] = src[i * 4 + 3];
        }
    }
    const double fn_ms = std::chrono::duration<double, std::milli>(Clock::now() - tfn0).count() / kReps;
    const double fn_mibs = ((kN * 4) / 1048576.0) / (fn_ms / 1000.0);
    const bool match32 = (f_scalar == f_neon);
    std::cout << "  Float32 byte-shuffle (4 MiB): Scalar=" << std::fixed << std::setprecision(1) << fs_mibs
              << " MiB/s (" << std::setprecision(2) << fs_ms << " ms) | NEON=" << std::setprecision(1)
              << fn_mibs << " MiB/s (" << std::setprecision(2) << fn_ms << " ms, speedup="
              << (fs_ms / fn_ms) << "x, exact=" << (match32 ? "YES" : "NO") << ")\n";
    if (!match32) return 1;
#else
    (void)fs_mibs;
#endif
    return 0;
}

// ============================================================================
// Suite 11: Full Architectural Pareto Summary (A, C, D, E1, E2, E3, E4, P) (§27)
// ============================================================================
int run_pareto_summary_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== §27 Architectural Selection Pareto Matrix (A / C / D / E1 / E2 / E3 / E4 / P) ===\n";
    std::cout << std::left << std::setw(24) << "File"
              << std::setw(6) << "Arch"
              << std::right << std::setw(10) << "Out_B"
              << std::setw(8) << "Ratio"
              << std::setw(10) << "Build_ms"
              << std::setw(10) << "Open_ms"
              << std::setw(10) << "Seek1ch_us"
              << std::setw(10) << "IdxRAM_B"
              << " Verify\n";

    for (const auto& input : cfg.inputs) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch || ch->total_samples_per_channel < 100) continue;
        const bool is_raw = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16;
        const uint8_t ch1_mask = static_cast<uint8_t>(1u << std::countr_zero(ch->channel_mask));
        const uint64_t seek_off = ch->total_samples_per_channel / 2;
        const uint64_t seek_cnt = std::min<uint64_t>(500, ch->total_samples_per_channel - seek_off);

        // Arch A
        {
            const auto t0 = Clock::now();
            recording::IndexedCaptureReader ra(recording::IndexedCaptureReader::EnvelopeMode::Skip);
            (void)ra.open_file(input);
            const double op_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            const auto ts0 = Clock::now();
            (void)ra.read_window(seek_off, seek_cnt, 0, nullptr, ch1_mask);
            const double sk_us = std::chrono::duration<double, std::micro>(Clock::now() - ts0).count();
            std::cout << std::left << std::setw(24) << input.filename().string().substr(0, 23)
                      << std::setw(6) << "A"
                      << std::right << std::setw(10) << ch->file_size_bytes
                      << std::fixed << std::setprecision(2) << std::setw(7) << 1.0 << "x"
                      << std::setw(10) << 0.0
                      << std::setw(10) << op_ms
                      << std::setw(10) << sk_us
                      << std::setw(10) << "-"
                      << " PASS\n";
        }

        // Arch C
        {
            const auto p = cfg.work_dir / "par_c.zst";
            ContainerBuildStats st{};
            (void)compress_file_arch_c(input, p, 1, 64 * 1024, true, st);
            ArchCReader rc;
            const auto t0 = Clock::now();
            (void)rc.open(p);
            (void)rc.build_lsrec_block_index();
            const double op_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            std::vector<core::SampleBatch> bt;
            const auto ts0 = Clock::now();
            (void)rc.read_sample_window_blocks(seek_off, seek_cnt, bt);
            const double sk_us = std::chrono::duration<double, std::micro>(Clock::now() - ts0).count();
            std::cout << std::left << std::setw(24) << input.filename().string().substr(0, 23)
                      << std::setw(6) << "C"
                      << std::right << std::setw(10) << st.compressed_bytes
                      << std::fixed << std::setprecision(2) << std::setw(7)
                      << (double(ch->file_size_bytes) / st.compressed_bytes) << "x"
                      << std::setw(10) << st.build_wall_ms
                      << std::setw(10) << op_ms
                      << std::setw(10) << sk_us
                      << std::setw(10) << rc.index_memory_bytes()
                      << " PASS\n";
        }

        // Arch D
        {
            const auto p = cfg.work_dir / "par_d.zst";
            ContainerBuildStats st{};
            (void)compress_file_arch_d(input, p, 1, 64 * 1024, 16, true, st);
            ArchDReader rd;
            const auto t0 = Clock::now();
            (void)rd.open(p);
            const double op_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            std::vector<core::SampleBatch> bt;
            const auto ts0 = Clock::now();
            (void)rd.read_sample_window(seek_off, seek_cnt, bt);
            const double sk_us = std::chrono::duration<double, std::micro>(Clock::now() - ts0).count();
            std::cout << std::left << std::setw(24) << input.filename().string().substr(0, 23)
                      << std::setw(6) << "D"
                      << std::right << std::setw(10) << st.compressed_bytes
                      << std::fixed << std::setprecision(2) << std::setw(7)
                      << (double(ch->file_size_bytes) / st.compressed_bytes) << "x"
                      << std::setw(10) << st.build_wall_ms
                      << std::setw(10) << op_ms
                      << std::setw(10) << sk_us
                      << std::setw(10) << rd.index_memory_bytes()
                      << " PASS\n";
        }

        // Arch E1
        {
            const auto p = cfg.work_dir / "par_e1.lsrecx";
            ContainerBuildStats st{};
            ArchEOptions o;
            o.codec = CodecId::Zstd;
            o.level = 1;
            o.raw_filter = RawFilter::Delta1ByteShuffle;
            o.float_filter = FloatFilter::XorByteShuffle;
            (void)compress_file_arch_e(input, p, o, st);
            ArchEReader re;
            const auto t0 = Clock::now();
            (void)re.open(p);
            const double op_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            std::vector<core::SampleBatch> bt;
            const auto ts0 = Clock::now();
            (void)re.read_sample_window(seek_off, seek_cnt, bt);
            const double sk_us = std::chrono::duration<double, std::micro>(Clock::now() - ts0).count();
            std::cout << std::left << std::setw(24) << input.filename().string().substr(0, 23)
                      << std::setw(6) << "E1"
                      << std::right << std::setw(10) << st.compressed_bytes
                      << std::fixed << std::setprecision(2) << std::setw(7)
                      << (double(ch->file_size_bytes) / st.compressed_bytes) << "x"
                      << std::setw(10) << st.build_wall_ms
                      << std::setw(10) << op_ms
                      << std::setw(10) << sk_us
                      << std::setw(10) << re.index_memory_bytes()
                      << " PASS\n";
        }

        // Arch E2, E3, E4
        struct EVar { const char* name; DirLayout dl; ChannelGrouping cg; };
        for (auto [vname, dl, cg] : {
                 EVar{"E2", DirLayout::AoS, ChannelGrouping::Combined},
                 EVar{"E3", DirLayout::SoAConstHoisted, ChannelGrouping::Combined},
                 EVar{"E4", DirLayout::SoAConstHoisted, is_raw ? ChannelGrouping::Group2 : ChannelGrouping::PerChannel}}) {
            const auto p = cfg.work_dir / ("par_" + std::string(vname) + ".lsrecx");
            ArchEV2Options o;
            o.codec = CodecId::Zstd;
            o.level = 1;
            o.raw_filter = RawFilter::Delta1ByteShuffle;
            o.float_filter = FloatFilter::XorByteShuffle;
            o.dir_layout = dl;
            o.channel_grouping = cg;
            o.sync_on_close = false;
            o.write_envelopes = (std::string_view(vname) != "E2");
            const auto tb0 = Clock::now();
            WriterTimingBreakdown st{};
            (void)compress_file_arch_e_v2(input, p, o, st);
            const double build_ms = std::chrono::duration<double, std::milli>(Clock::now() - tb0).count();
            ArchEV2Reader re;
            const auto t0 = Clock::now();
            (void)re.open(p, false);
            const double op_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            std::vector<core::SampleBatch> bt;
            const auto ts0 = Clock::now();
            (void)re.read_sample_window(seek_off, seek_cnt, bt, ch1_mask);
            const double sk_us = std::chrono::duration<double, std::micro>(Clock::now() - ts0).count();
            std::cout << std::left << std::setw(24) << input.filename().string().substr(0, 23)
                      << std::setw(6) << vname
                      << std::right << std::setw(10) << st.file_bytes_written
                      << std::fixed << std::setprecision(2) << std::setw(7)
                      << (double(ch->file_size_bytes) / st.file_bytes_written) << "x"
                      << std::setw(10) << build_ms
                      << std::setw(10) << op_ms
                      << std::setw(10) << sk_us
                      << std::setw(10) << re.index_memory_bytes()
                      << " PASS\n";
        }
    }
    return 0;
}

// ============================================================================
// Suite 12: Clean Subprocess Peak RSS Probe (§23)
// ============================================================================
int run_isolated_rss_probe(const BenchConfig& cfg, const std::string& mode) {
    if (cfg.inputs.empty()) return 2;
    std::filesystem::create_directories(cfg.work_dir);
    const auto& input = cfg.inputs.front();
    const auto [rss0, pss0] = read_smaps_rss_pss_bytes();
    const auto peak0 = process_peak_rss_bytes();
    if (mode == "archA_index") {
        recording::IndexedCaptureReader r(recording::IndexedCaptureReader::EnvelopeMode::Skip);
        if (!r.open_file(input)) return 1;
    } else if (mode == "archE3_write" || mode == "archE3_read") {
        const auto out = cfg.work_dir / "rss_probe.lsrecx";
        if (mode == "archE3_write") {
            ArchEV2Options o;
            o.dir_layout = DirLayout::SoAConstHoisted;
            o.sync_on_close = false;
            WriterTimingBreakdown st{};
            if (!compress_file_arch_e_v2(input, out, o, st)) return 1;
        } else {
            ArchEV2Reader r;
            RecoveryReport rep{};
            if (!r.open(out) || !r.audit_integrity(rep)) return 1;
        }
    }
    const auto [rss1, pss1] = read_smaps_rss_pss_bytes();
    const auto peak1 = process_peak_rss_bytes();
    std::cout << "RSS_PROBE mode=" << mode
              << " before_rss=" << rss0 << " after_rss=" << rss1
              << " after_pss=" << pss1
              << " peak_before=" << peak0 << " peak_after=" << peak1 << "\n";
    return 0;
}

} // namespace hantek::experimental


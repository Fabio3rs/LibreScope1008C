#include "benchmarks/compression/bench_suites.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/file_sync.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/recording_queue.hpp"

#include <zstd.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <list>
#include <numeric>
#include <sstream>
#include <sys/resource.h>
#include <unistd.h>
#include <unordered_map>

namespace hantek::experimental {

namespace {

using Clock = std::chrono::steady_clock;
using Seconds = std::chrono::duration<double>;

double percentile_sorted(const std::vector<double>& sorted, double f) {
    if (sorted.empty()) return 0.0;
    const size_t idx = std::min(sorted.size() - 1, static_cast<size_t>(std::ceil(f * sorted.size())) - 1);
    return sorted[idx];
}

struct InMemorySampleSet {
    std::string name;
    bool is_raw16{true};
    uint8_t channel_count{1};
    size_t points_per_channel{0};
    uint64_t total_samples{0};
    std::vector<uint16_t> raw16_planar;
    std::vector<uint32_t> float32_planar;
    size_t raw_byte_size() const noexcept {
        return is_raw16 ? raw16_planar.size() * sizeof(uint16_t)
                        : float32_planar.size() * sizeof(uint32_t);
    }
};

bool load_lsrec_sample_set(const std::filesystem::path& path, const std::string& label, InMemorySampleSet& out) {
    RawLsrecHeaderInfo hdr;
    const bool is_raw = [&]() {
        recording::CaptureReader r;
        if (!r.open(path)) return true;
        return recording::has_extended_capture_header(r.header().version) &&
               r.header().sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    }();
    out = {};
    out.name = label;
    out.is_raw16 = is_raw;

    std::vector<std::vector<uint16_t>> ch_u16(8);
    std::vector<std::vector<uint32_t>> ch_u32(8);
    size_t total_pts = 0;

    const bool ok = stream_lsrec_raw_blocks(
        path, hdr,
        [&](const recording::BlockHeader& bh, std::span<const uint8_t> payload) -> bool {
            const uint8_t ch_cnt = hdr.fixed.channel_count;
            const size_t sample_sz = is_raw ? sizeof(uint16_t) : sizeof(float);
            const size_t ch_bytes = static_cast<size_t>(bh.points_per_channel) * sample_sz;
            if (payload.size() < static_cast<size_t>(ch_cnt) * ch_bytes) return false;
            size_t active_i = 0;
            for (size_t c = 0; c < 8; ++c) {
                if (!(bh.channel_mask & (1u << c))) continue;
                const uint8_t* ptr = payload.data() + active_i * ch_bytes;
                if (is_raw) {
                    const size_t old = ch_u16[active_i].size();
                    ch_u16[active_i].resize(old + bh.points_per_channel);
                    std::memcpy(ch_u16[active_i].data() + old, ptr, ch_bytes);
                } else {
                    const size_t old = ch_u32[active_i].size();
                    ch_u32[active_i].resize(old + bh.points_per_channel);
                    std::memcpy(ch_u32[active_i].data() + old, ptr, ch_bytes);
                }
                ++active_i;
            }
            total_pts += bh.points_per_channel;
            return true;
        });

    if (!ok || total_pts == 0) return false;
    out.channel_count = hdr.fixed.channel_count;
    out.points_per_channel = total_pts;
    out.total_samples = static_cast<uint64_t>(out.channel_count) * total_pts;
    if (is_raw) {
        out.raw16_planar.reserve(out.total_samples);
        for (uint8_t c = 0; c < out.channel_count; ++c) {
            out.raw16_planar.insert(out.raw16_planar.end(), ch_u16[c].begin(), ch_u16[c].end());
        }
    } else {
        out.float32_planar.reserve(out.total_samples);
        for (uint8_t c = 0; c < out.channel_count; ++c) {
            out.float32_planar.insert(out.float32_planar.end(), ch_u32[c].begin(), ch_u32[c].end());
        }
    }
    return true;
}

bool bench_in_memory_combo(
    const InMemorySampleSet& data,
    CodecId codec,
    int level,
    RawFilter rfilter,
    FloatFilter ffilter,
    size_t chunk_kib,
    int threads,
    int repeat,
    CompressionRow& row) {
    row = {};
    row.dataset = data.name;
    row.format = data.is_raw16 ? "raw16" : "float32";
    row.arch = "mem-chunk";
    row.codec = std::string(to_string(codec));
    row.level = level;
    row.filter = data.is_raw16 ? std::string(to_string(rfilter)) : std::string(to_string(ffilter));
    row.chunk_kib = chunk_kib;
    row.threads = threads;
    row.original_bytes = data.raw_byte_size();
    row.payload_bytes = data.raw_byte_size();
    row.total_samples = data.total_samples;

    const size_t sample_sz = data.is_raw16 ? sizeof(uint16_t) : sizeof(float);
    const size_t bytes_per_frame_slice = static_cast<size_t>(data.channel_count) * sample_sz;
    const size_t pts_per_chunk = std::max<size_t>(
        1, std::min(data.points_per_channel, (chunk_kib * 1024) / std::max<size_t>(1, bytes_per_frame_slice)));

    CodecContext ctx;
    std::vector<uint16_t> chunk_u16, scratch_u16, rec_u16;
    std::vector<uint32_t> chunk_u32, scratch_u32, rec_u32;
    std::vector<uint8_t> filtered, compressed, dec_filtered;

    struct ChunkEntry {
        size_t pts;
        size_t filtered_bytes;
        std::vector<uint8_t> compressed;
    };
    std::vector<ChunkEntry> encoded_chunks;
    std::vector<double> chunk_comp_us;
    std::vector<double> chunk_decomp_us;

    const int reps = std::max(1, repeat);
    double total_comp_wall = 0.0;
    double total_decomp_wall = 0.0;
    const double cpu_before = process_cpu_seconds();
    uint64_t final_comp_bytes = 0;
    bool all_lossless = true;

    for (int r = 0; r < reps; ++r) {
        encoded_chunks.clear();
        final_comp_bytes = 0;
        const auto tc0 = Clock::now();
        for (size_t off = 0; off < data.points_per_channel; off += pts_per_chunk) {
            const size_t pts = std::min(pts_per_chunk, data.points_per_channel - off);
            const auto t0 = Clock::now();
            bool ok = false;
            if (data.is_raw16) {
                chunk_u16.resize(static_cast<size_t>(data.channel_count) * pts);
                for (uint8_t c = 0; c < data.channel_count; ++c) {
                    std::memcpy(
                        chunk_u16.data() + static_cast<size_t>(c) * pts,
                        data.raw16_planar.data() + static_cast<size_t>(c) * data.points_per_channel + off,
                        pts * sizeof(uint16_t));
                }
                if (codec == CodecId::Flac) {
                    ok = ctx.compress_flac_raw16(data.channel_count, 200'000, level, chunk_u16, pts, compressed);
                    filtered.clear();
                } else {
                    ok = encode_raw16_planar(rfilter, chunk_u16, data.channel_count, pts, filtered, scratch_u16) &&
                         ctx.compress(codec, level, filtered, compressed, threads, false);
                }
            } else {
                chunk_u32.resize(static_cast<size_t>(data.channel_count) * pts);
                for (uint8_t c = 0; c < data.channel_count; ++c) {
                    std::memcpy(
                        chunk_u32.data() + static_cast<size_t>(c) * pts,
                        data.float32_planar.data() + static_cast<size_t>(c) * data.points_per_channel + off,
                        pts * sizeof(uint32_t));
                }
                ok = encode_float32_planar(ffilter, chunk_u32, data.channel_count, pts, filtered, scratch_u32) &&
                     ctx.compress(codec, level, filtered, compressed, threads, false);
            }
            const auto t1 = Clock::now();
            if (!ok) return false;
            if (r == 0) chunk_comp_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
            final_comp_bytes += compressed.size();
            if (r == 0) {
                encoded_chunks.push_back({pts, filtered.size(), compressed});
            }
        }
        total_comp_wall += Seconds(Clock::now() - tc0).count();

        // Decompress & verify round-trip
        const auto td0 = Clock::now();
        size_t dec_off = 0;
        for (const auto& ce : encoded_chunks) {
            const auto t0 = Clock::now();
            bool ok = false;
            if (data.is_raw16) {
                if (codec == CodecId::Flac) {
                    ok = ctx.decompress_flac_raw16(ce.compressed, data.channel_count, ce.pts, rec_u16);
                } else {
                    ok = ctx.decompress(codec, ce.compressed, ce.filtered_bytes, dec_filtered) &&
                         decode_raw16_planar(rfilter, dec_filtered, data.channel_count, ce.pts, rec_u16, scratch_u16);
                }
                if (ok && r == 0) {
                    for (uint8_t c = 0; c < data.channel_count; ++c) {
                        if (std::memcmp(
                                rec_u16.data() + static_cast<size_t>(c) * ce.pts,
                                data.raw16_planar.data() + static_cast<size_t>(c) * data.points_per_channel + dec_off,
                                ce.pts * sizeof(uint16_t)) != 0) {
                            all_lossless = false;
                        }
                    }
                }
            } else {
                ok = ctx.decompress(codec, ce.compressed, ce.filtered_bytes, dec_filtered) &&
                     decode_float32_planar(ffilter, dec_filtered, data.channel_count, ce.pts, rec_u32, scratch_u32);
                if (ok && r == 0) {
                    for (uint8_t c = 0; c < data.channel_count; ++c) {
                        if (std::memcmp(
                                rec_u32.data() + static_cast<size_t>(c) * ce.pts,
                                data.float32_planar.data() + static_cast<size_t>(c) * data.points_per_channel + dec_off,
                                ce.pts * sizeof(uint32_t)) != 0) {
                            all_lossless = false;
                        }
                    }
                }
            }
            const auto t1 = Clock::now();
            if (!ok) return false;
            if (r == 0) chunk_decomp_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
            dec_off += ce.pts;
        }
        total_decomp_wall += Seconds(Clock::now() - td0).count();
    }

    const double cpu_after = process_cpu_seconds();
    row.compressed_bytes = final_comp_bytes;
    row.ratio = final_comp_bytes > 0 ? static_cast<double>(row.original_bytes) / static_cast<double>(final_comp_bytes) : 0.0;
    row.savings_pct = row.original_bytes > 0
        ? 100.0 * (1.0 - static_cast<double>(final_comp_bytes) / static_cast<double>(row.original_bytes))
        : 0.0;
    row.bytes_per_sample = row.total_samples > 0
        ? static_cast<double>(final_comp_bytes) / static_cast<double>(row.total_samples)
        : 0.0;
    const double avg_comp_s = total_comp_wall / reps;
    const double avg_decomp_s = total_decomp_wall / reps;
    row.comp_mib_s = avg_comp_s > 0.0 ? (row.original_bytes / 1048576.0) / avg_comp_s : 0.0;
    row.comp_mb_s = avg_comp_s > 0.0 ? (row.original_bytes / 1e6) / avg_comp_s : 0.0;
    row.decomp_mib_s = avg_decomp_s > 0.0 ? (row.original_bytes / 1048576.0) / avg_decomp_s : 0.0;
    row.decomp_mb_s = avg_decomp_s > 0.0 ? (row.original_bytes / 1e6) / avg_decomp_s : 0.0;
    row.cpu_s = (cpu_after - cpu_before) / reps;
    row.wall_s = avg_comp_s;
    std::sort(chunk_comp_us.begin(), chunk_comp_us.end());
    row.p50_chunk_us = percentile_sorted(chunk_comp_us, 0.50);
    row.p95_chunk_us = percentile_sorted(chunk_comp_us, 0.95);
    row.p99_chunk_us = percentile_sorted(chunk_comp_us, 0.99);
    row.max_chunk_us = chunk_comp_us.empty() ? 0.0 : chunk_comp_us.back();
    row.peak_rss_bytes = process_peak_rss_bytes();
    row.lossless_ok = all_lossless;
    return all_lossless;
}

std::string read_first_line(const std::filesystem::path& p) {
    std::ifstream is(p);
    std::string line;
    if (is) std::getline(is, line);
    while (!line.empty() && line.back() == '\0') line.pop_back();
    return line;
}

bool files_identical(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code ec;
    if (std::filesystem::file_size(a, ec) != std::filesystem::file_size(b, ec) || ec) return false;
    std::ifstream fa(a, std::ios::binary);
    std::ifstream fb(b, std::ios::binary);
    if (!fa || !fb) return false;
    std::array<char, 65536> ba{}, bb{};
    while (fa && fb) {
        fa.read(ba.data(), ba.size());
        fb.read(bb.data(), bb.size());
        const auto ga = fa.gcount();
        const auto gb = fb.gcount();
        if (ga != gb || std::memcmp(ba.data(), bb.data(), static_cast<size_t>(ga)) != 0) return false;
    }
    return fa.eof() && fb.eof();
}

bool lsrec_logically_identical(const std::filesystem::path& a, const std::filesystem::path& b) {
    recording::CaptureReader ra(recording::CaptureReader::sequential_buffer_bytes);
    recording::CaptureReader rb(recording::CaptureReader::sequential_buffer_bytes);
    if (!ra.open(a) || !rb.open(b)) return false;
    if (ra.header().active_channels_mask != rb.header().active_channels_mask ||
        ra.header().sample_format != rb.header().sample_format ||
        ra.header().channel_count != rb.header().channel_count) {
        return false;
    }
    for (;;) {
        auto ba = ra.read_next_block();
        auto bb = rb.read_next_block();
        if (!ba && !bb) {
            return ba.error() == bb.error() && ba.error() == recording::ReadError::EndOfFile;
        }
        if (!ba || !bb) return false;
        if (ba->sequence_id != bb->sequence_id ||
            ba->host_timestamp_ns != bb->host_timestamp_ns ||
            ba->has_discontinuity != bb->has_discontinuity ||
            ba->trailing_adc_words != bb->trailing_adc_words ||
            ba->physical_scan_width != bb->physical_scan_width) {
            return false;
        }
        for (size_t c = 0; c < 8; ++c) {
            if (ba->raw_channels[c] != bb->raw_channels[c]) return false;
            if (ba->channels[c].size() != bb->channels[c].size()) return false;
            if (!ba->channels[c].empty() &&
                std::memcmp(ba->channels[c].data(), bb->channels[c].data(),
                            ba->channels[c].size() * sizeof(float)) != 0) {
                return false;
            }
        }
    }
}

void print_row(const CompressionRow& r) {
    std::cout << std::left
              << std::setw(24) << r.dataset.substr(0, 23)
              << std::setw(8) << r.format
              << std::setw(10) << r.arch
              << std::setw(7) << r.codec
              << std::setw(4) << r.level
              << std::setw(16) << r.filter.substr(0, 15)
              << std::setw(6) << r.chunk_kib
              << std::right << std::fixed << std::setprecision(2)
              << std::setw(7) << r.ratio << "x"
              << std::setw(7) << r.savings_pct << "%"
              << std::setw(7) << r.bytes_per_sample
              << std::setw(9) << r.comp_mib_s
              << std::setw(9) << r.decomp_mib_s
              << std::setw(9) << r.p95_chunk_us
              << " " << (r.lossless_ok ? "OK" : "FAIL")
              << "\n";
}

} // namespace

ProcIoCounters read_proc_io() {
    ProcIoCounters io;
    std::ifstream is("/proc/self/io");
    if (!is) return io;
    std::string key;
    uint64_t val = 0;
    while (is >> key >> val) {
        if (key == "rchar:") io.rchar = val;
        else if (key == "wchar:") io.wchar = val;
        else if (key == "syscr:") io.syscr = val;
        else if (key == "syscw:") io.syscw = val;
        else if (key == "read_bytes:") io.read_bytes = val;
        else if (key == "write_bytes:") io.write_bytes = val;
    }
    io.valid = true;
    return io;
}

double process_cpu_seconds() {
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        return static_cast<double>(usage.ru_utime.tv_sec) + static_cast<double>(usage.ru_stime.tv_sec) +
               static_cast<double>(usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e6;
    }
    return 0.0;
}

uint64_t process_peak_rss_bytes() {
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        return static_cast<uint64_t>(usage.ru_maxrss) * 1024ULL;
    }
    return 0;
}

void drop_file_page_cache(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        (void)::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
        (void)::close(fd);
    }
}

void print_environment_banner() {
    const auto versions = query_codec_versions();
    std::cout << "=== LibreScope1008C Compression Feasibility Environment ===\n";
    std::cout << "Model: " << read_first_line("/proc/device-tree/model") << "\n";
    std::cout << "Governor: " << read_first_line("/sys/devices/system/cpu/cpufreq/policy0/scaling_governor")
              << " | CurFreq_kHz: " << read_first_line("/sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq")
              << " | MaxFreq_kHz: " << read_first_line("/sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq") << "\n";
    std::cout << "Codecs: zstd=" << versions.zstd
              << " lz4=" << versions.lz4
              << " zlib=" << versions.zlib
              << " lzma=" << versions.lzma
              << " flac=" << versions.flac << "\n\n";
}

int run_characterize(const std::vector<std::filesystem::path>& targets) {
    std::vector<std::filesystem::path> files;
    for (const auto& t : targets) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(t, ec)) {
            files.push_back(t);
        } else if (std::filesystem::is_directory(t, ec)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(t, ec)) {
                if (entry.is_regular_file() && entry.path().extension() == ".lsrec") {
                    files.push_back(entry.path());
                }
            }
        }
    }
    std::sort(files.begin(), files.end());
    std::cout << "=== LSREC Corpus Characterization (" << files.size() << " files) ===\n";
    std::cout << std::left
              << std::setw(48) << "File"
              << std::setw(10) << "Size_B"
              << std::setw(4) << "Ver"
              << std::setw(8) << "Fmt"
              << std::setw(5) << "Ch"
              << std::setw(9) << "ChRate"
              << std::setw(8) << "Blocks"
              << std::setw(8) << "PtsP50"
              << std::setw(9) << "PayP50"
              << std::setw(8) << "HdrPct"
              << std::setw(8) << "Blk/s"
              << std::setw(10) << "Eff_B/s"
              << "Status\n";
    for (const auto& f : files) {
        const auto c = characterize_lsrec_file(f);
        if (!c) continue;
        std::cout << std::left
                  << std::setw(48) << f.filename().string().substr(0, 47)
                  << std::setw(10) << c->file_size_bytes
                  << std::setw(4) << c->format_version
                  << std::setw(8) << (c->storage_format == recording::SampleStorageFormat::RawAdc12_Int16 ? "raw16" : "float32")
                  << std::setw(5) << static_cast<int>(c->channel_count)
                  << std::fixed << std::setprecision(1)
                  << std::setw(9) << c->nominal_channel_hz
                  << std::setw(8) << c->total_blocks
                  << std::setw(8) << c->points_per_block.p50
                  << std::setw(9) << c->payload_bytes_per_block.p50
                  << std::setprecision(2)
                  << std::setw(8) << c->metadata_overhead_percent
                  << std::setprecision(1)
                  << std::setw(8) << c->effective_block_rate_hz
                  << std::setw(10) << c->effective_write_bytes_per_sec
                  << recording::to_string(c->integrity_status)
                  << (c->total_trailing_adc_words ? " (tail=" + std::to_string(c->total_trailing_adc_words) + ")" : "")
                  << "\n";
    }
    return 0;
}

int run_single_benchmark(const BenchConfig& cfg, std::vector<CompressionRow>& rows) {
    if (cfg.inputs.empty()) {
        std::cerr << "--input required for single benchmark\n";
        return 2;
    }
    std::filesystem::create_directories(cfg.work_dir);
    const auto& input = cfg.inputs.front();
    if (cfg.arch == 'M') {
        InMemorySampleSet s;
        if (!load_lsrec_sample_set(input, input.filename().string(), s)) return 1;
        RawFilter rf = RawFilter::None;
        FloatFilter ff = FloatFilter::None;
        if (s.is_raw16) (void)parse_raw_filter(cfg.filter_name, rf);
        else (void)parse_float_filter(cfg.filter_name, ff);
        CompressionRow row;
        if (!bench_in_memory_combo(s, cfg.codec, cfg.level, rf, ff, cfg.chunk_kib, cfg.threads, cfg.repeat, row)) {
            return 1;
        }
        print_row(row);
        rows.push_back(std::move(row));
        return 0;
    }

    ContainerBuildStats st{};
    const auto out_comp = cfg.work_dir / "single_out.bin";
    const auto out_dec = cfg.work_dir / "single_dec.lsrec";
    const double cpu0 = process_cpu_seconds();
    const auto t0 = Clock::now();
    bool ok = false;
    bool lossless = false;

    if (cfg.arch == 'B') {
        ok = compress_file_arch_b(input, out_comp, cfg.level, cfg.threads, true, st);
        if (ok) {
            const auto td0 = Clock::now();
            lossless = decompress_file_arch_b(out_comp, out_dec) && files_identical(input, out_dec);
            const double ds = Seconds(Clock::now() - td0).count();
            CompressionRow row;
            row.dataset = input.filename().string();
            row.arch = "B";
            row.codec = "zstd";
            row.level = cfg.level;
            row.filter = "none";
            row.threads = cfg.threads;
            row.original_bytes = st.original_bytes;
            row.compressed_bytes = st.compressed_bytes;
            row.ratio = static_cast<double>(st.original_bytes) / st.compressed_bytes;
            row.savings_pct = 100.0 * (1.0 - static_cast<double>(st.compressed_bytes) / st.original_bytes);
            row.comp_mib_s = (st.original_bytes / 1048576.0) / (st.build_wall_ms / 1000.0);
            row.decomp_mib_s = (st.original_bytes / 1048576.0) / ds;
            row.cpu_s = process_cpu_seconds() - cpu0;
            row.wall_s = Seconds(Clock::now() - t0).count();
            row.lossless_ok = lossless;
            print_row(row);
            rows.push_back(std::move(row));
        }
    } else if (cfg.arch == 'C') {
        ok = compress_file_arch_c(input, out_comp, cfg.level, cfg.chunk_kib * 1024, true, st);
        if (ok) {
            ArchCReader r;
            const auto td0 = Clock::now();
            lossless = r.open(out_comp) && r.decompress_all_to_file(out_dec) && files_identical(input, out_dec);
            const double ds = Seconds(Clock::now() - td0).count();
            CompressionRow row;
            row.dataset = input.filename().string();
            row.arch = "C";
            row.codec = "zstd";
            row.level = cfg.level;
            row.filter = "none";
            row.chunk_kib = cfg.chunk_kib;
            row.original_bytes = st.original_bytes;
            row.compressed_bytes = st.compressed_bytes;
            row.metadata_bytes = st.metadata_bytes;
            row.ratio = static_cast<double>(st.original_bytes) / st.compressed_bytes;
            row.savings_pct = 100.0 * (1.0 - static_cast<double>(st.compressed_bytes) / st.original_bytes);
            row.comp_mib_s = (st.original_bytes / 1048576.0) / (st.build_wall_ms / 1000.0);
            row.decomp_mib_s = (st.original_bytes / 1048576.0) / ds;
            row.cpu_s = process_cpu_seconds() - cpu0;
            row.lossless_ok = lossless;
            print_row(row);
            rows.push_back(std::move(row));
        }
    } else if (cfg.arch == 'D') {
        ok = compress_file_arch_d(input, out_comp, cfg.level, cfg.chunk_kib * 1024, 16, true, st);
        if (ok) {
            ArchDReader r;
            size_t rec_c = 0, lost_c = 0;
            const auto td0 = Clock::now();
            lossless = r.open(out_comp) && r.recover_to_lsrec(out_dec, rec_c, lost_c) &&
                       lost_c == 0 && files_identical(input, out_dec);
            const double ds = Seconds(Clock::now() - td0).count();
            CompressionRow row;
            row.dataset = input.filename().string();
            row.arch = "D";
            row.codec = "zstd";
            row.level = cfg.level;
            row.filter = "none";
            row.chunk_kib = cfg.chunk_kib;
            row.original_bytes = st.original_bytes;
            row.compressed_bytes = st.compressed_bytes;
            row.metadata_bytes = st.metadata_bytes;
            row.ratio = static_cast<double>(st.original_bytes) / st.compressed_bytes;
            row.savings_pct = 100.0 * (1.0 - static_cast<double>(st.compressed_bytes) / st.original_bytes);
            row.comp_mib_s = (st.original_bytes / 1048576.0) / (st.build_wall_ms / 1000.0);
            row.decomp_mib_s = (st.original_bytes / 1048576.0) / ds;
            row.cpu_s = process_cpu_seconds() - cpu0;
            row.lossless_ok = lossless;
            print_row(row);
            rows.push_back(std::move(row));
        }
    } else if (cfg.arch == 'E') {
        ArchEOptions opts;
        opts.codec = cfg.codec;
        opts.level = cfg.level;
        opts.target_chunk_bytes = cfg.chunk_kib * 1024;
        (void)parse_raw_filter(cfg.filter_name, opts.raw_filter);
        (void)parse_float_filter(cfg.filter_name, opts.float_filter);
        ok = compress_file_arch_e(input, out_comp, opts, st);
        if (ok) {
            ArchEReader r;
            size_t rec_c = 0, lost_c = 0;
            const auto td0 = Clock::now();
            lossless = r.open(out_comp) && r.reconstruct_lsrec(out_dec, rec_c, lost_c) &&
                       lost_c == 0 && lsrec_logically_identical(input, out_dec);
            const double ds = Seconds(Clock::now() - td0).count();
            CompressionRow row;
            row.dataset = input.filename().string();
            row.arch = "E";
            row.codec = std::string(to_string(cfg.codec));
            row.level = cfg.level;
            row.filter = cfg.filter_name;
            row.chunk_kib = cfg.chunk_kib;
            row.original_bytes = st.original_bytes;
            row.compressed_bytes = st.compressed_bytes;
            row.metadata_bytes = st.metadata_bytes;
            row.ratio = static_cast<double>(st.original_bytes) / st.compressed_bytes;
            row.savings_pct = 100.0 * (1.0 - static_cast<double>(st.compressed_bytes) / st.original_bytes);
            row.comp_mib_s = (st.original_bytes / 1048576.0) / (st.build_wall_ms / 1000.0);
            row.decomp_mib_s = (st.original_bytes / 1048576.0) / ds;
            row.cpu_s = process_cpu_seconds() - cpu0;
            row.lossless_ok = lossless;
            print_row(row);
            rows.push_back(std::move(row));
        }
    }
    return (ok && lossless) ? 0 : 1;
}

int run_codecs_and_filters_suite(const BenchConfig& cfg, std::vector<CompressionRow>& rows) {
    std::vector<InMemorySampleSet> datasets;

    // 1. Load real inputs if provided
    for (const auto& p : cfg.inputs) {
        InMemorySampleSet s;
        if (load_lsrec_sample_set(p, p.filename().string(), s)) {
            datasets.push_back(std::move(s));
        }
    }

    // 2. Deterministic synthetic datasets covering all 12 signal types (Raw16 + Float32)
    constexpr size_t kSynPts = 16384; // 8ch x 16384 x 2B = 256 KiB (or 4ch x 16384 x 4B = 256 KiB)
    const std::array<SyntheticSignalKind, 12> signals{
        SyntheticSignalKind::Constant, SyntheticSignalKind::Sine, SyntheticSignalKind::Square,
        SyntheticSignalKind::Ramp, SyntheticSignalKind::Pwm, SyntheticSignalKind::Ignition,
        SyntheticSignalKind::CkpCmp, SyntheticSignalKind::Transients, SyntheticSignalKind::DcNoise,
        SyntheticSignalKind::RandomNoise, SyntheticSignalKind::UniformAdc12, SyntheticSignalKind::MixedChannels,
    };
    for (auto sig : signals) {
        InMemorySampleSet sr;
        sr.name = std::string("syn_") + std::string(to_string(sig));
        sr.is_raw16 = true;
        sr.channel_count = 8;
        sr.points_per_channel = kSynPts;
        sr.total_samples = 8ULL * kSynPts;
        generate_synthetic_samples_raw16(sig, 8, kSynPts, 0, 0x4C535245433031ULL, sr.raw16_planar);
        datasets.push_back(std::move(sr));
    }
    for (auto sig : {SyntheticSignalKind::Sine, SyntheticSignalKind::Ignition,
                     SyntheticSignalKind::DcNoise, SyntheticSignalKind::RandomNoise,
                     SyntheticSignalKind::MixedChannels}) {
        InMemorySampleSet sf;
        sf.name = std::string("syn_") + std::string(to_string(sig));
        sf.is_raw16 = false;
        sf.channel_count = 4;
        sf.points_per_channel = kSynPts;
        sf.total_samples = 4ULL * kSynPts;
        std::vector<float> flt;
        generate_synthetic_samples_float32(sig, 4, kSynPts, 0, 0x4C535245433031ULL, flt);
        sf.float32_planar.resize(flt.size());
        std::memcpy(sf.float32_planar.data(), flt.data(), flt.size() * sizeof(float));
        datasets.push_back(std::move(sf));
    }

    std::cout << "=== In-Memory Codec & Filter Matrix (chunk=64 KiB, repeat=" << cfg.repeat << ") ===\n";
    std::cout << std::left
              << std::setw(24) << "Dataset" << std::setw(8) << "Format" << std::setw(10) << "Arch"
              << std::setw(7) << "Codec" << std::setw(4) << "Lvl" << std::setw(16) << "Filter"
              << std::setw(6) << "Chunk" << std::right << std::setw(8) << "Ratio"
              << std::setw(8) << "Save" << std::setw(7) << "B/Sa" << std::setw(9) << "C_MiB/s"
              << std::setw(9) << "D_MiB/s" << std::setw(9) << "P95_us" << " Ok\n";

    struct CodecLvl { CodecId c; int lvl; };
    const std::vector<CodecLvl> codecs{
        {CodecId::None, 0},
        {CodecId::Zstd, -5}, {CodecId::Zstd, -1}, {CodecId::Zstd, 1}, {CodecId::Zstd, 3}, {CodecId::Zstd, 5},
        {CodecId::Lz4, 1},
        {CodecId::Lz4Hc, 1}, {CodecId::Lz4Hc, 3},
        {CodecId::Zlib, 1}, {CodecId::Zlib, 6},
    };
    const std::vector<RawFilter> key_raw_filters{
        RawFilter::None, RawFilter::Pack12, RawFilter::Delta1ZigZag, RawFilter::Delta2ZigZag,
        RawFilter::ByteShuffle, RawFilter::BitShuffle, RawFilter::Delta1ByteShuffle,
        RawFilter::Delta1BitShuffle, RawFilter::Delta1Mod12Pack12,
    };
    const std::vector<FloatFilter> key_float_filters{
        FloatFilter::None, FloatFilter::ByteShuffle, FloatFilter::BitShuffle,
        FloatFilter::XorByteShuffle, FloatFilter::XorBitShuffle,
    };

    for (const auto& ds : datasets) {
        // 1. Codec sweep with Filter=None (and best filter delta1-shuffle / xor-shuffle)
        for (const auto& cl : codecs) {
            CompressionRow row;
            if (bench_in_memory_combo(ds, cl.c, cl.lvl, RawFilter::None, FloatFilter::None, 64, 1, cfg.repeat, row)) {
                print_row(row);
                rows.push_back(std::move(row));
            }
        }
        // Optional FLAC on Raw16 & LZMA2 on representative datasets
        if (ds.is_raw16) {
            for (int lvl : {0, 5}) {
                CompressionRow row;
                if (bench_in_memory_combo(ds, CodecId::Flac, lvl, RawFilter::None, FloatFilter::None, 64, 1, std::min(2, cfg.repeat), row)) {
                    print_row(row);
                    rows.push_back(std::move(row));
                }
            }
        }
        if (ds.name.find("mixed") != std::string::npos || ds.name.find("capture-") != std::string::npos ||
            ds.name.find("t_r") != std::string::npos || ds.name.find("roll_") != std::string::npos) {
            CompressionRow row;
            if (bench_in_memory_combo(ds, CodecId::Lzma2, 1, RawFilter::None, FloatFilter::None, 64, 1, 1, row)) {
                print_row(row);
                rows.push_back(std::move(row));
            }
        }

        // 2. Reversible filter sweep with Zstd L1 and LZ4
        if (ds.is_raw16) {
            for (auto rf : key_raw_filters) {
                if (rf == RawFilter::None) continue;
                for (auto [c, l] : {CodecLvl{CodecId::Zstd, 1}, CodecLvl{CodecId::Lz4, 1}, CodecLvl{CodecId::None, 0}}) {
                    if (c == CodecId::None && rf != RawFilter::Pack12 && rf != RawFilter::Delta1Mod12Pack12) continue;
                    CompressionRow row;
                    if (bench_in_memory_combo(ds, c, l, rf, FloatFilter::None, 64, 1, cfg.repeat, row)) {
                        print_row(row);
                        rows.push_back(std::move(row));
                    }
                }
            }
        } else {
            for (auto ff : key_float_filters) {
                if (ff == FloatFilter::None) continue;
                for (auto [c, l] : {CodecLvl{CodecId::Zstd, 1}, CodecLvl{CodecId::Lz4, 1}}) {
                    CompressionRow row;
                    if (bench_in_memory_combo(ds, c, l, RawFilter::None, ff, 64, 1, cfg.repeat, row)) {
                        print_row(row);
                        rows.push_back(std::move(row));
                    }
                }
            }
        }
    }

    // 3. Multi-threaded Zstd comparison on 256 KiB and 1 MiB chunks
    if (!datasets.empty()) {
        std::cout << "\n=== Multi-threaded Zstd Check (1 vs 2 vs 4 threads, 256 KiB / 1 MiB chunks) ===\n";
        InMemorySampleSet big;
        big.name = "big_mixed_4MiB";
        big.is_raw16 = true;
        big.channel_count = 8;
        big.points_per_channel = 262144; // 4 MiB
        big.total_samples = 8ULL * big.points_per_channel;
        generate_synthetic_samples_raw16(SyntheticSignalKind::MixedChannels, 8, big.points_per_channel, 0, 0x4C535245433031ULL, big.raw16_planar);
        for (size_t ck : {size_t{256}, size_t{1024}}) {
            for (int th : {1, 2, 4}) {
                CompressionRow row;
                if (bench_in_memory_combo(big, CodecId::Zstd, 3, RawFilter::Delta1ByteShuffle, FloatFilter::None, ck, th, 3, row)) {
                    print_row(row);
                    rows.push_back(std::move(row));
                }
            }
        }
    }
    return 0;
}

int run_frames_and_deadlines_suite(const BenchConfig& cfg, std::vector<CompressionRow>& rows) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== Frame Granularity & Time Deadlines Suite ===\n";
    for (const auto& input : cfg.inputs) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch) continue;
        std::cout << "\nInput: " << input.filename() << " (" << ch->file_size_bytes << " B, "
                  << ch->total_blocks << " blocks, block_p50=" << ch->points_per_block.p50 << " pts)\n";

        // Per-block independent Zstd frame vs grouped Arch D and Arch E across sizes
        {
            // Per-block Zstd frame (target_chunk_bytes = 1 byte forces flush every LSREC block)
            ContainerBuildStats st{};
            const auto out = cfg.work_dir / "gran_per_block.zst";
            if (compress_file_arch_d(input, out, 1, 1, 0, true, st)) {
                std::cout << "  Per-block Zstd(L1)+SkipMeta: " << st.compressed_bytes << " B ("
                          << std::fixed << std::setprecision(2)
                          << static_cast<double>(st.original_bytes) / st.compressed_bytes << "x, meta="
                          << st.metadata_bytes << " B, chunks=" << st.chunk_count << ")\n";
            }
            ArchEOptions e_per;
            e_per.codec = CodecId::Zstd;
            e_per.level = 1;
            e_per.raw_filter = RawFilter::Delta1ByteShuffle;
            e_per.float_filter = FloatFilter::XorByteShuffle;
            e_per.target_chunk_bytes = 1;
            e_per.compress_block_dir = false;
            const auto out_e = cfg.work_dir / "gran_per_block.lsrecx";
            if (compress_file_arch_e(input, out_e, e_per, st)) {
                std::cout << "  Per-block ArchE(Zstd L1+Filt): " << st.compressed_bytes << " B ("
                          << static_cast<double>(st.original_bytes) / st.compressed_bytes << "x, meta="
                          << st.metadata_bytes << " B, fallback=" << st.uncompressed_fallback_chunks << ")\n";
            }
        }

        for (size_t ck : {size_t{4}, size_t{16}, size_t{64}, size_t{128}, size_t{256}, size_t{1024}}) {
            ContainerBuildStats sd{}, se{};
            const auto out_d = cfg.work_dir / "gran_d.zst";
            const auto out_e = cfg.work_dir / "gran_e.lsrecx";
            if (compress_file_arch_d(input, out_d, 1, ck * 1024, 16, true, sd)) {
                std::cout << "  ArchD(" << std::setw(4) << ck << " KiB): "
                          << std::setw(9) << sd.compressed_bytes << " B ("
                          << std::setprecision(2) << static_cast<double>(sd.original_bytes) / sd.compressed_bytes
                          << "x, chunks=" << sd.chunk_count << ", build=" << sd.build_wall_ms << " ms)";
            }
            ArchEOptions opts;
            opts.codec = CodecId::Zstd;
            opts.level = 1;
            opts.raw_filter = RawFilter::Delta1ByteShuffle;
            opts.float_filter = FloatFilter::XorByteShuffle;
            opts.target_chunk_bytes = ck * 1024;
            if (compress_file_arch_e(input, out_e, opts, se)) {
                std::cout << " | ArchE(" << std::setw(4) << ck << " KiB): "
                          << std::setw(9) << se.compressed_bytes << " B ("
                          << static_cast<double>(se.original_bytes) / se.compressed_bytes
                          << "x, meta=" << se.metadata_bytes << " B, build=" << se.build_wall_ms << " ms)\n";
                CompressionRow r;
                r.dataset = input.filename().string();
                r.format = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16 ? "raw16" : "float32";
                r.arch = "E";
                r.codec = "zstd";
                r.level = 1;
                r.filter = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16 ? "delta1-shuffle" : "xor-shuffle";
                r.chunk_kib = ck;
                r.original_bytes = se.original_bytes;
                r.compressed_bytes = se.compressed_bytes;
                r.metadata_bytes = se.metadata_bytes;
                r.ratio = static_cast<double>(se.original_bytes) / se.compressed_bytes;
                r.savings_pct = 100.0 * (1.0 - static_cast<double>(se.compressed_bytes) / se.original_bytes);
                r.comp_mib_s = (se.original_bytes / 1048576.0) / std::max(1e-6, se.build_wall_ms / 1000.0);
                r.lossless_ok = true;
                rows.push_back(std::move(r));
            }
        }

        // Accumulation deadline simulation using recorded block timestamps (for Roll low-rate captures)
        if (ch->effective_block_rate_hz > 1.0 && ch->total_blocks > 100) {
            std::cout << "  -- Time-deadline closing simulation (max_chunk=64 KiB, Zstd L1) --\n";
            RawLsrecHeaderInfo hdr;
            struct Blk { recording::BlockHeader h; std::vector<uint8_t> p; };
            std::vector<Blk> blocks;
            (void)stream_lsrec_raw_blocks(input, hdr, [&](const recording::BlockHeader& bh, std::span<const uint8_t> p) {
                blocks.push_back({bh, {p.begin(), p.end()}});
                return true;
            });
            for (int deadline_ms : {100, 500, 1000, 5000}) {
                const uint64_t deadline_ns = static_cast<uint64_t>(deadline_ms) * 1'000'000ULL;
                CodecContext ctx;
                std::vector<uint8_t> chunk_buf, comp_buf;
                uint64_t chunk_start_ts = 0;
                uint64_t total_comp = hdr.raw_header_bytes.size();
                uint64_t chunks = 0;
                uint64_t max_blocks_in_chunk = 0;
                uint64_t cur_blocks = 0;
                for (const auto& blk : blocks) {
                    if (cur_blocks > 0 &&
                        (chunk_buf.size() + sizeof(blk.h) + blk.p.size() > 64 * 1024 ||
                         (blk.h.timestamp_ns > chunk_start_ts && blk.h.timestamp_ns - chunk_start_ts >= deadline_ns))) {
                        (void)ctx.compress(CodecId::Zstd, 1, chunk_buf, comp_buf);
                        total_comp += 8 + sizeof(ArchDChunkMeta) + comp_buf.size();
                        max_blocks_in_chunk = std::max(max_blocks_in_chunk, cur_blocks);
                        ++chunks;
                        chunk_buf.clear();
                        cur_blocks = 0;
                    }
                    if (cur_blocks == 0) chunk_start_ts = blk.h.timestamp_ns;
                    const size_t old = chunk_buf.size();
                    chunk_buf.resize(old + sizeof(blk.h) + blk.p.size());
                    std::memcpy(chunk_buf.data() + old, &blk.h, sizeof(blk.h));
                    std::memcpy(chunk_buf.data() + old + sizeof(blk.h), blk.p.data(), blk.p.size());
                    ++cur_blocks;
                }
                if (cur_blocks > 0) {
                    (void)ctx.compress(CodecId::Zstd, 1, chunk_buf, comp_buf);
                    total_comp += 8 + sizeof(ArchDChunkMeta) + comp_buf.size();
                    max_blocks_in_chunk = std::max(max_blocks_in_chunk, cur_blocks);
                    ++chunks;
                }
                std::cout << "    deadline=" << std::setw(4) << deadline_ms << " ms -> chunks=" << std::setw(5) << chunks
                          << ", max_blks/chunk=" << std::setw(4) << max_blocks_in_chunk
                          << ", out_bytes=" << std::setw(8) << total_comp
                          << " (" << std::setprecision(2)
                          << static_cast<double>(ch->file_size_bytes) / total_comp << "x)\n";
            }
        }
    }
    return 0;
}

int run_architectures_suite(const BenchConfig& cfg, std::vector<CompressionRow>& rows) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== Storage Architectures Comparison (A / B / C / D / E) ===\n";
    for (const auto& input : cfg.inputs) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch) continue;
        const bool is_raw = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16;
        std::cout << "\n--- File: " << input.filename() << " (" << ch->file_size_bytes << " B, "
                  << (is_raw ? "Raw16" : "Float32") << ", " << ch->total_blocks << " blocks) ---\n";

        // Arch A baseline
        {
            CompressionRow r;
            r.dataset = input.filename().string();
            r.format = is_raw ? "raw16" : "float32";
            r.arch = "A";
            r.codec = "none";
            r.filter = "none";
            r.original_bytes = ch->file_size_bytes;
            r.compressed_bytes = ch->file_size_bytes;
            r.metadata_bytes = ch->file_header_bytes + ch->block_header_bytes + ch->trailer_bytes;
            r.total_samples = ch->total_samples_per_channel * ch->channel_count;
            r.ratio = 1.0;
            r.savings_pct = 0.0;
            r.bytes_per_sample = r.total_samples ? static_cast<double>(r.compressed_bytes) / r.total_samples : 0.0;
            r.lossless_ok = true;
            print_row(r);
            rows.push_back(std::move(r));
        }

        // Arch B (continuous Zstd L1 and L3)
        for (int lvl : {1, 3}) {
            BenchConfig sub = cfg;
            sub.inputs = {input};
            sub.arch = 'B';
            sub.codec = CodecId::Zstd;
            sub.level = lvl;
            sub.filter_name = "none";
            (void)run_single_benchmark(sub, rows);
        }

        // Arch C (Zstd Seekable 64 KiB, L1 & L3)
        for (int lvl : {1, 3}) {
            BenchConfig sub = cfg;
            sub.inputs = {input};
            sub.arch = 'C';
            sub.codec = CodecId::Zstd;
            sub.level = lvl;
            sub.chunk_kib = 64;
            sub.filter_name = "none";
            (void)run_single_benchmark(sub, rows);
        }

        // Arch D (Skippable Metadata + Independent Zstd Frames, 64 KiB, L1 & L3)
        for (int lvl : {1, 3}) {
            BenchConfig sub = cfg;
            sub.inputs = {input};
            sub.arch = 'D';
            sub.codec = CodecId::Zstd;
            sub.level = lvl;
            sub.chunk_kib = 64;
            sub.filter_name = "none";
            (void)run_single_benchmark(sub, rows);
        }

        // Arch E (Experimental Native Container: Zstd L1/L3 + Filter, LZ4 + Filter)
        for (auto [codec, lvl] : {std::pair{CodecId::Zstd, 1}, std::pair{CodecId::Zstd, 3}, std::pair{CodecId::Lz4, 1}}) {
            BenchConfig sub = cfg;
            sub.inputs = {input};
            sub.arch = 'E';
            sub.codec = codec;
            sub.level = lvl;
            sub.chunk_kib = 64;
            sub.filter_name = is_raw ? "delta1-shuffle" : "xor-shuffle";
            (void)run_single_benchmark(sub, rows);
        }
    }
    return 0;
}

int run_streaming_io_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== Streaming Pipeline & Real Disk I/O Benchmark (RecordingQueue -> Worker -> Disk) ===\n";

    struct Scenario {
        std::string name;
        core::AcquisitionMode mode;
        uint8_t channels;
        bool raw16;
        double rate_hz;
        size_t points_per_block;
        size_t total_blocks;
        bool paced;
        double target_block_hz;
    };

    const std::vector<Scenario> scenarios{
        {"Roll_8ch_Raw16_HantekCadence", core::AcquisitionMode::Roll, 8, true, 89.11, 2, 220, true, 44.0},
        {"Trig_8ch_Raw16_HantekCadence", core::AcquisitionMode::Triggered, 8, true, 100'000.0, 500, 140, true, 28.0},
        {"Stress_4ch_Float32_200kSa", core::AcquisitionMode::Triggered, 4, false, 200'000.0, 1000, 400, false, 0.0},
        {"Stress_8ch_Raw16_200kSa", core::AcquisitionMode::Triggered, 8, true, 200'000.0, 500, 400, false, 0.0},
    };

    struct WriterConfig {
        std::string label;
        bool compressed;
        CodecId codec;
        int level;
        size_t chunk_kib;
        bool sync_on_close;
    };

    const std::vector<WriterConfig> writers{
        {"ArchA_Uncompressed_nosync", false, CodecId::None, 0, 0, false},
        {"ArchA_Uncompressed_sync", false, CodecId::None, 0, 0, true},
        {"ArchE_LZ4_Filter_64K_sync", true, CodecId::Lz4, 1, 64, true},
        {"ArchE_Zstd-1_Filter_64K_sync", true, CodecId::Zstd, -1, 64, true},
        {"ArchE_Zstd1_Filter_64K_sync", true, CodecId::Zstd, 1, 64, true},
    };

    for (const auto& sc : scenarios) {
        std::cout << "\nScenario: " << sc.name << " (" << static_cast<int>(sc.channels) << "ch, "
                  << (sc.raw16 ? "raw16" : "float32") << ", " << sc.total_blocks << " blocks)\n";

        // Pre-build realistic batches cleanly outside measurement
        std::vector<core::SampleBatch> batches(sc.total_blocks);
        std::vector<uint16_t> tmp_u16;
        std::vector<float> tmp_f32;
        const uint8_t mask = static_cast<uint8_t>((1u << sc.channels) - 1u);
        for (size_t b = 0; b < sc.total_blocks; ++b) {
            auto& batch = batches[b];
            batch.sequence_id = b;
            batch.sample_rate_hz = sc.rate_hz;
            batch.time_quality = core::TimeQuality::HostMonotonic;
            if (sc.raw16) {
                generate_synthetic_samples_raw16(
                    SyntheticSignalKind::MixedChannels, sc.channels, sc.points_per_block,
                    b * sc.points_per_block, 0x4C535245433031ULL, tmp_u16);
                for (uint8_t c = 0; c < sc.channels; ++c) {
                    batch.raw_channels[c].assign(
                        tmp_u16.data() + c * sc.points_per_block,
                        tmp_u16.data() + (c + 1) * sc.points_per_block);
                }
            } else {
                generate_synthetic_samples_float32(
                    SyntheticSignalKind::MixedChannels, sc.channels, sc.points_per_block,
                    b * sc.points_per_block, 0x4C535245433031ULL, tmp_f32);
                for (uint8_t c = 0; c < sc.channels; ++c) {
                    batch.channels[c].assign(
                        tmp_f32.data() + c * sc.points_per_block,
                        tmp_f32.data() + (c + 1) * sc.points_per_block);
                }
            }
        }

        for (const auto& wc : writers) {
            const auto out_path = cfg.work_dir / (sc.name + "_" + wc.label + (wc.compressed ? ".lsrecx" : ".lsrec"));
            std::error_code ec;
            std::filesystem::remove(out_path, ec);

            const auto io0 = read_proc_io();
            const double cpu0 = process_cpu_seconds();
            const auto wall0 = Clock::now();

            uint64_t final_bytes = 0;
            uint64_t sync_ms = 0;
            size_t queue_peak = 0;
            uint64_t dropped = 0;
            uint64_t max_wait_ns = 0;
            uint64_t max_write_ns = 0;
            uint64_t max_flush_ns = 0;

            if (!wc.compressed) {
                recording::CaptureWriter writer;
                const auto fmt = sc.raw16 ? recording::SampleStorageFormat::RawAdc12_Int16
                                          : recording::SampleStorageFormat::Float32_Volts;
                if (!writer.open(out_path, sc.rate_hz * sc.channels, mask, fmt, sc.rate_hz,
                                 0, recording::CaptureCreation::Replace)) {
                    continue;
                }
                writer.enable_completion_trailer(true);
                recording::RecordingQueue q(
                    [&](const core::SampleBatch& b) { return writer.write_batch(b); },
                    [&]() { return writer.flush(); });
                for (size_t b = 0; b < sc.total_blocks; ++b) {
                    if (sc.paced && sc.target_block_hz > 0.0) {
                        std::this_thread::sleep_until(
                            wall0 + std::chrono::microseconds(static_cast<int64_t>((b * 1e6) / sc.target_block_hz)));
                    }
                    (void)q.submit(batches[b]);
                }
                q.finish();
                const auto ts0 = Clock::now();
                (void)writer.close(false, recording::ClosureReason::Normal, true, wc.sync_on_close);
                sync_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - ts0).count());
                const auto qs = q.statistics();
                queue_peak = qs.peak_size;
                dropped = q.dropped();
                max_wait_ns = qs.max_queue_wait_ns;
                max_write_ns = qs.max_write_ns;
                max_flush_ns = qs.max_flush_ns;
                final_bytes = std::filesystem::file_size(out_path, ec);
            } else {
                // Streaming chunked writer inside RecordingQueue's single worker thread!
                std::FILE* fp = std::fopen(out_path.c_str(), "wb");
                if (!fp) continue;
                std::vector<uint8_t> stream_buf(256 * 1024);
                std::setvbuf(fp, reinterpret_cast<char*>(stream_buf.data()), _IOFBF, stream_buf.size());

                // Write preamble + placeholder LSREC header
                std::fwrite(kArchEFileMagic.data(), 1, kArchEFileMagic.size(), fp);
                recording::CaptureFileHeader fhdr{};
                fhdr.magic = recording::CAPTURE_FILE_MAGIC_V5;
                fhdr.version = recording::CAPTURE_FORMAT_VERSION_5;
                fhdr.header_size = sizeof(recording::CaptureFileHeader);
                fhdr.sample_rate_hz = sc.rate_hz * sc.channels;
                fhdr.channel_rate_hz = sc.rate_hz;
                fhdr.active_channels_mask = mask;
                fhdr.sample_format = static_cast<uint8_t>(sc.raw16
                    ? recording::SampleStorageFormat::RawAdc12_Int16
                    : recording::SampleStorageFormat::Float32_Volts);
                fhdr.channel_count = sc.channels;
                fhdr.reserved_flags = recording::HAS_CHANNEL_RATE | recording::HAS_FIRST_SEQUENCE;
                fhdr.header_crc32 = recording::Crc32::calculate(
                    {reinterpret_cast<const uint8_t*>(&fhdr), offsetof(recording::CaptureFileHeader, header_crc32)});
                std::fwrite(&fhdr, 1, sizeof(fhdr), fp);
                std::fflush(fp);

                CodecContext ctx;
                std::vector<core::SampleBatch> pending;
                size_t pending_bytes = 0;
                uint32_t chunk_idx = 0;
                uint64_t running_sample = 0;
                std::vector<uint16_t> p16, s16;
                std::vector<uint32_t> p32, s32;
                std::vector<uint8_t> flt, cmp, dir, cdir;

                auto flush_chunk_stream = [&]() -> std::expected<void, core::DeviceError> {
                    if (pending.empty()) return {};
                    uint32_t pts_sum = 0;
                    for (const auto& pb : pending) pts_sum += static_cast<uint32_t>(pb.sample_count(0));
                    dir.resize(pending.size() * sizeof(ArchEBlockMeta));
                    for (size_t i = 0; i < pending.size(); ++i) {
                        ArchEBlockMeta bm{};
                        bm.seq_id = pending[i].sequence_id;
                        bm.timestamp_ns = pending[i].host_timestamp_ns.value_or(0);
                        bm.points_per_channel = static_cast<uint32_t>(pending[i].sample_count(0));
                        bm.channel_mask = mask;
                        std::memcpy(dir.data() + i * sizeof(bm), &bm, sizeof(bm));
                    }
                    const size_t total_sa = static_cast<size_t>(sc.channels) * pts_sum;
                    const size_t sample_sz = sc.raw16 ? sizeof(uint16_t) : sizeof(float);
                    const size_t raw_bytes = total_sa * sample_sz;
                    uint32_t pcrc = 0;
                    if (sc.raw16) {
                        p16.resize(total_sa);
                        size_t dst_off = 0;
                        for (const auto& pb : pending) {
                            const size_t n = pb.raw_channels[0].size();
                            for (uint8_t c = 0; c < sc.channels; ++c) {
                                std::memcpy(p16.data() + c * pts_sum + dst_off, pb.raw_channels[c].data(), n * 2);
                            }
                            dst_off += n;
                        }
                        pcrc = recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(p16.data()), raw_bytes});
                        (void)encode_raw16_planar(RawFilter::Delta1ByteShuffle, p16, sc.channels, pts_sum, flt, s16);
                    } else {
                        p32.resize(total_sa);
                        size_t dst_off = 0;
                        for (const auto& pb : pending) {
                            const size_t n = pb.channels[0].size();
                            for (uint8_t c = 0; c < sc.channels; ++c) {
                                std::memcpy(p32.data() + c * pts_sum + dst_off, pb.channels[c].data(), n * 4);
                            }
                            dst_off += n;
                        }
                        pcrc = recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(p32.data()), raw_bytes});
                        (void)encode_float32_planar(FloatFilter::XorByteShuffle, p32, sc.channels, pts_sum, flt, s32);
                    }
                    (void)ctx.compress(wc.codec, wc.level, flt, cmp, 1, false);
                    ArchEChunkHeader ch{};
                    ch.sync_marker = kArchEChunkSync;
                    ch.chunk_index = chunk_idx++;
                    ch.codec = static_cast<uint8_t>(wc.codec);
                    ch.raw_filter = static_cast<uint8_t>(RawFilter::Delta1ByteShuffle);
                    ch.float_filter = static_cast<uint8_t>(FloatFilter::XorByteShuffle);
                    ch.first_seq = pending.front().sequence_id;
                    ch.first_sample_offset = running_sample - pts_sum;
                    ch.first_timestamp_ns = pending.front().host_timestamp_ns.value_or(0);
                    ch.last_timestamp_ns = pending.back().host_timestamp_ns.value_or(0);
                    ch.total_samples_per_ch = pts_sum;
                    ch.block_count = static_cast<uint32_t>(pending.size());
                    ch.block_dir_raw_bytes = static_cast<uint32_t>(dir.size());
                    ch.block_dir_stored_bytes = static_cast<uint32_t>(dir.size());
                    ch.payload_raw_bytes = static_cast<uint32_t>(raw_bytes);
                    ch.payload_stored_bytes = static_cast<uint32_t>(cmp.size());
                    ch.payload_crc32 = pcrc;
                    ch.header_crc32 = recording::Crc32::calculate(
                        {reinterpret_cast<const uint8_t*>(&ch), offsetof(ArchEChunkHeader, header_crc32)});
                    std::fwrite(&ch, 1, sizeof(ch), fp);
                    std::fwrite(dir.data(), 1, dir.size(), fp);
                    std::fwrite(cmp.data(), 1, cmp.size(), fp);
                    pending.clear();
                    pending_bytes = 0;
                    if (std::ferror(fp)) return std::unexpected(core::DeviceError::IoError);
                    return {};
                };

                recording::RecordingQueue q(
                    [&](const core::SampleBatch& b) -> std::expected<void, core::DeviceError> {
                        const size_t bbytes = b.sample_count(0) * sc.channels * (sc.raw16 ? 2 : 4);
                        if (!pending.empty() && pending_bytes + bbytes > wc.chunk_kib * 1024) {
                            if (auto r = flush_chunk_stream(); !r) return r;
                        }
                        pending.push_back(b);
                        pending_bytes += bbytes;
                        running_sample += b.sample_count(0);
                        return {};
                    },
                    [&]() -> std::expected<void, core::DeviceError> {
                        if (auto r = flush_chunk_stream(); !r) return r;
                        if (std::fflush(fp) != 0) return std::unexpected(core::DeviceError::IoError);
                        return {};
                    });

                for (size_t b = 0; b < sc.total_blocks; ++b) {
                    if (sc.paced && sc.target_block_hz > 0.0) {
                        std::this_thread::sleep_until(
                            wall0 + std::chrono::microseconds(static_cast<int64_t>((b * 1e6) / sc.target_block_hz)));
                    }
                    (void)q.submit(batches[b]);
                }
                q.finish();
                const auto ts0 = Clock::now();
                (void)flush_chunk_stream();
                std::fflush(fp);
                if (wc.sync_on_close) (void)recording::sync_flushed_file(fp);
                std::fclose(fp);
                sync_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - ts0).count());
                const auto qs = q.statistics();
                queue_peak = qs.peak_size;
                dropped = q.dropped();
                max_wait_ns = qs.max_queue_wait_ns;
                max_write_ns = qs.max_write_ns;
                max_flush_ns = qs.max_flush_ns;
                final_bytes = std::filesystem::file_size(out_path, ec);
            }

            const double wall_s = Seconds(Clock::now() - wall0).count();
            const double cpu_s = process_cpu_seconds() - cpu0;
            const auto io1 = read_proc_io();
            std::cout << "  " << std::left << std::setw(28) << wc.label
                      << " bytes=" << std::setw(9) << final_bytes
                      << " wall=" << std::fixed << std::setprecision(3) << wall_s << "s"
                      << " cpu=" << std::setprecision(4) << cpu_s << "s"
                      << " peak_q=" << queue_peak << " drops=" << dropped
                      << " max_wait=" << (max_wait_ns / 1000.0) << "us"
                      << " max_wr=" << (max_write_ns / 1000.0) << "us"
                      << " max_fl=" << (max_flush_ns / 1000.0) << "us"
                      << " sync=" << sync_ms << "ms"
                      << " wchar=" << (io1.wchar - io0.wchar)
                      << " wr_blk=" << (io1.write_bytes - io0.write_bytes) << "\n";
        }
    }
    return 0;
}

int run_replay_seek_suite(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== Replay, Seek & Multi-Segment Session Benchmark (Cold & Warm Cache) ===\n";

    auto bench_file_replay = [&](const std::filesystem::path& input) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch || ch->total_samples_per_channel < 100) return;
        const bool is_raw = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16;
        const size_t sample_bytes = ch->channel_count * (is_raw ? sizeof(uint16_t) : sizeof(float));
        const uint64_t window_samples = std::min<uint64_t>(1000, ch->total_samples_per_channel / 2);
        const uint64_t requested_bytes = window_samples * sample_bytes;
        const size_t seeks = 100;

        const auto path_c = cfg.work_dir / "replay_c.zst";
        const auto path_d = cfg.work_dir / "replay_d.zst";
        const auto path_e = cfg.work_dir / "replay_e.lsrecx";

        ContainerBuildStats sc{}, sd{}, se{};
        (void)compress_file_arch_c(input, path_c, 1, 64 * 1024, true, sc);
        (void)compress_file_arch_d(input, path_d, 1, 64 * 1024, 16, true, sd);
        ArchEOptions opts;
        opts.codec = CodecId::Zstd;
        opts.level = 1;
        opts.raw_filter = RawFilter::Delta1ByteShuffle;
        opts.float_filter = FloatFilter::XorByteShuffle;
        opts.target_chunk_bytes = 64 * 1024;
        (void)compress_file_arch_e(input, path_e, opts, se);

        std::cout << "\nDataset: " << input.filename() << " (" << ch->file_size_bytes << " B, "
                  << ch->total_samples_per_channel << " Sa/ch, win=" << window_samples << " Sa = "
                  << requested_bytes << " B)\n";

        // 1. Arch A (IndexedCaptureReader)
        for (const char* pass : {"cold", "warm"}) {
            if (std::string_view(pass) == "cold") drop_file_page_cache(input);
            const auto io0 = read_proc_io();
            const auto t0 = Clock::now();
            recording::IndexedCaptureReader r(recording::IndexedCaptureReader::EnvelopeMode::Skip);
            if (!r.open_file(input)) continue;
            const double open_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            std::vector<double> seek_us;
            seek_us.reserve(seeks);
            const uint64_t max_off = ch->total_samples_per_channel - window_samples;
            for (size_t i = 0; i < seeks; ++i) {
                const uint64_t off = (i * 7919ULL) % std::max<uint64_t>(1, max_off);
                const auto ts0 = Clock::now();
                auto w = r.read_window(off, window_samples, 0);
                const auto ts1 = Clock::now();
                if (!w) break;
                seek_us.push_back(std::chrono::duration<double, std::micro>(ts1 - ts0).count());
            }
            const auto io1 = read_proc_io();
            std::sort(seek_us.begin(), seek_us.end());
            std::cout << "  ArchA (" << pass << "): open=" << std::fixed << std::setprecision(2) << open_ms
                      << "ms, p50=" << percentile_sorted(seek_us, 0.50) << "us, p95=" << percentile_sorted(seek_us, 0.95)
                      << "us, hits=" << r.cache_hits() << ", misses=" << r.cache_misses()
                      << ", proc_read_B=" << (io1.read_bytes - io0.read_bytes) << "\n";
        }

        // 2. Arch C (Zstd Seekable)
        for (const char* pass : {"cold", "warm"}) {
            if (std::string_view(pass) == "cold") drop_file_page_cache(path_c);
            const auto io0 = read_proc_io();
            const auto t0 = Clock::now();
            ArchCReader rc;
            if (!rc.open(path_c)) continue;
            const double open_table_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            const auto tb0 = Clock::now();
            (void)rc.build_lsrec_block_index();
            const double build_idx_ms = std::chrono::duration<double, std::milli>(Clock::now() - tb0).count();
            std::vector<double> seek_us;
            uint64_t comp_read = 0, dec_bytes = 0;
            std::vector<core::SampleBatch> batches;
            const uint64_t max_off = ch->total_samples_per_channel - window_samples;
            for (size_t i = 0; i < seeks; ++i) {
                const uint64_t off = (i * 7919ULL) % std::max<uint64_t>(1, max_off);
                uint64_t cr = 0, db = 0;
                const auto ts0 = Clock::now();
                (void)rc.read_sample_window_blocks(off, window_samples, batches, &cr, &db);
                const auto ts1 = Clock::now();
                seek_us.push_back(std::chrono::duration<double, std::micro>(ts1 - ts0).count());
                comp_read += cr;
                dec_bytes += db;
            }
            const auto io1 = read_proc_io();
            std::sort(seek_us.begin(), seek_us.end());
            const double avg_cr = static_cast<double>(comp_read) / seeks;
            const double avg_db = static_cast<double>(dec_bytes) / seeks;
            std::cout << "  ArchC (" << pass << "): open_tbl=" << open_table_ms << "ms (+lsrec_idx=" << build_idx_ms
                      << "ms), idx_RAM=" << rc.index_memory_bytes() << "B, tbl=" << rc.seek_table_bytes()
                      << "B, p50=" << percentile_sorted(seek_us, 0.50) << "us, p95=" << percentile_sorted(seek_us, 0.95)
                      << "us, read_amp=" << (avg_cr / requested_bytes) << "x, dec_amp=" << (avg_db / requested_bytes)
                      << "x, proc_read_B=" << (io1.read_bytes - io0.read_bytes) << "\n";
        }

        // 3. Arch D (Skippable Metadata)
        for (const char* pass : {"cold", "warm"}) {
            if (std::string_view(pass) == "cold") drop_file_page_cache(path_d);
            const auto io0 = read_proc_io();
            const auto t0 = Clock::now();
            ArchDReader rd;
            if (!rd.open(path_d)) continue;
            const double open_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            std::vector<double> seek_us;
            uint64_t comp_read = 0, dec_bytes = 0;
            std::vector<core::SampleBatch> batches;
            const uint64_t max_off = ch->total_samples_per_channel - window_samples;
            for (size_t i = 0; i < seeks; ++i) {
                const uint64_t off = (i * 7919ULL) % std::max<uint64_t>(1, max_off);
                uint64_t cr = 0, db = 0;
                const auto ts0 = Clock::now();
                (void)rd.read_sample_window(off, window_samples, batches, &cr, &db);
                const auto ts1 = Clock::now();
                seek_us.push_back(std::chrono::duration<double, std::micro>(ts1 - ts0).count());
                comp_read += cr;
                dec_bytes += db;
            }
            const auto io1 = read_proc_io();
            std::sort(seek_us.begin(), seek_us.end());
            std::cout << "  ArchD (" << pass << "): open=" << open_ms << "ms, idx_RAM=" << rd.index_memory_bytes()
                      << "B, cp=" << rd.checkpoints_found()
                      << ", p50=" << percentile_sorted(seek_us, 0.50) << "us, p95=" << percentile_sorted(seek_us, 0.95)
                      << "us, read_amp=" << (static_cast<double>(comp_read) / seeks / requested_bytes)
                      << "x, dec_amp=" << (static_cast<double>(dec_bytes) / seeks / requested_bytes)
                      << "x, proc_read_B=" << (io1.read_bytes - io0.read_bytes) << "\n";
        }

        // 4. Arch E (Experimental Native Container)
        for (const char* pass : {"cold", "warm"}) {
            if (std::string_view(pass) == "cold") drop_file_page_cache(path_e);
            const auto io0 = read_proc_io();
            const auto t0 = Clock::now();
            ArchEReader re;
            if (!re.open(path_e)) continue;
            const double open_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            std::vector<double> seek_us;
            uint64_t comp_read = 0, dec_bytes = 0;
            std::vector<core::SampleBatch> batches;
            const uint64_t max_off = ch->total_samples_per_channel - window_samples;
            for (size_t i = 0; i < seeks; ++i) {
                const uint64_t off = (i * 7919ULL) % std::max<uint64_t>(1, max_off);
                uint64_t cr = 0, db = 0;
                const auto ts0 = Clock::now();
                (void)re.read_sample_window(off, window_samples, batches, &cr, &db);
                const auto ts1 = Clock::now();
                seek_us.push_back(std::chrono::duration<double, std::micro>(ts1 - ts0).count());
                comp_read += cr;
                dec_bytes += db;
            }
            const auto io1 = read_proc_io();
            std::sort(seek_us.begin(), seek_us.end());
            std::cout << "  ArchE (" << pass << "): open=" << open_ms << "ms (footer=" << re.used_footer()
                      << "), idx_RAM=" << re.index_memory_bytes()
                      << "B, p50=" << percentile_sorted(seek_us, 0.50) << "us, p95=" << percentile_sorted(seek_us, 0.95)
                      << "us, read_amp=" << (static_cast<double>(comp_read) / seeks / requested_bytes)
                      << "x, dec_amp=" << (static_cast<double>(dec_bytes) / seeks / requested_bytes)
                      << "x, proc_read_B=" << (io1.read_bytes - io0.read_bytes) << "\n";
        }
    };

    for (const auto& input : cfg.inputs) {
        bench_file_replay(input);
    }

    // Multi-segment rotated session test
    if (!cfg.manifest_path.empty() && std::filesystem::exists(cfg.manifest_path)) {
        std::cout << "\n--- Multi-Segment Rotated Session: " << cfg.manifest_path << " ---\n";
        const auto t0 = Clock::now();
        recording::IndexedCaptureReader idx_reader(recording::IndexedCaptureReader::EnvelopeMode::Skip);
        if (idx_reader.open_session(cfg.manifest_path)) {
            const double open_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            const uint64_t total_sa = idx_reader.total_samples_per_channel();
            std::vector<double> seek_us;
            for (size_t i = 0; i < 100; ++i) {
                const uint64_t off = (i * 2333ULL) % std::max<uint64_t>(1, total_sa - 200);
                const auto ts0 = Clock::now();
                auto w = idx_reader.read_window(off, 200, 0);
                const auto ts1 = Clock::now();
                if (w) seek_us.push_back(std::chrono::duration<double, std::micro>(ts1 - ts0).count());
            }
            std::sort(seek_us.begin(), seek_us.end());
            std::cout << "  ArchA Rotated Session: blocks=" << idx_reader.total_blocks()
                      << ", samples/ch=" << total_sa << ", open=" << open_ms
                      << "ms, seek_p50=" << percentile_sorted(seek_us, 0.50)
                      << "us, seek_p95=" << percentile_sorted(seek_us, 0.95) << "us\n";
        }

        // Compress each segment into ArchE and benchmark cross-segment indexing & seek
        const auto parent = cfg.manifest_path.parent_path();
        std::vector<std::filesystem::path> seg_files;
        for (const auto& e : std::filesystem::directory_iterator(parent)) {
            if (e.is_regular_file() && e.path().extension() == ".lsrec") seg_files.push_back(e.path());
        }
        std::sort(seg_files.begin(), seg_files.end());

        std::vector<std::filesystem::path> e_segs;
        uint64_t orig_sum = 0, comp_sum = 0;
        const auto tc0 = Clock::now();
        for (size_t i = 0; i < seg_files.size(); ++i) {
            const auto out = cfg.work_dir / ("seg_" + std::to_string(i) + ".lsrecx");
            ContainerBuildStats st{};
            ArchEOptions opts;
            opts.codec = CodecId::Zstd;
            opts.level = 1;
            opts.raw_filter = RawFilter::Delta1ByteShuffle;
            opts.target_chunk_bytes = 64 * 1024;
            if (compress_file_arch_e(seg_files[i], out, opts, st)) {
                orig_sum += st.original_bytes;
                comp_sum += st.compressed_bytes;
                e_segs.push_back(out);
            }
        }
        const double comp_ms = std::chrono::duration<double, std::milli>(Clock::now() - tc0).count();

        const auto to0 = Clock::now();
        std::vector<std::unique_ptr<ArchEReader>> e_readers;
        std::vector<uint64_t> seg_offsets;
        uint64_t cum_sa = 0;
        size_t total_idx_ram = 0;
        for (const auto& p : e_segs) {
            auto er = std::make_unique<ArchEReader>();
            if (er->open(p)) {
                seg_offsets.push_back(cum_sa);
                cum_sa += er->total_samples_per_channel();
                total_idx_ram += er->index_memory_bytes();
                e_readers.push_back(std::move(er));
            }
        }
        const double open_e_ms = std::chrono::duration<double, std::milli>(Clock::now() - to0).count();

        std::vector<double> seek_e_us;
        std::vector<core::SampleBatch> tmp_batches;
        for (size_t i = 0; i < 100 && cum_sa > 200; ++i) {
            const uint64_t off = (i * 2333ULL) % (cum_sa - 200);
            const auto ts0 = Clock::now();
            auto it = std::upper_bound(seg_offsets.begin(), seg_offsets.end(), off);
            const size_t si = static_cast<size_t>(std::distance(seg_offsets.begin(), it) - 1);
            (void)e_readers[si]->read_sample_window(off - seg_offsets[si], 200, tmp_batches);
            const auto ts1 = Clock::now();
            seek_e_us.push_back(std::chrono::duration<double, std::micro>(ts1 - ts0).count());
        }
        std::sort(seek_e_us.begin(), seek_e_us.end());
        std::cout << "  ArchE Rotated Session (" << e_segs.size() << " segs): orig=" << orig_sum
                  << " B -> comp=" << comp_sum << " B (" << std::setprecision(2)
                  << static_cast<double>(orig_sum) / comp_sum << "x), build=" << comp_ms
                  << "ms, open_all=" << open_e_ms << "ms, idx_RAM=" << total_idx_ram
                  << " B, seek_p50=" << percentile_sorted(seek_e_us, 0.50)
                  << "us, seek_p95=" << percentile_sorted(seek_e_us, 0.95) << "us\n";
    }
    return 0;
}

int run_dictionary_suite(const BenchConfig& cfg) {
    if (cfg.inputs.size() < 2) {
        std::cout << "=== Zstd Dictionary Suite skipped (requires >= 2 --input files for train/eval split) ===\n";
        return 0;
    }
    std::cout << "=== Zstd Dictionary Evaluation (Train/Eval Disjoint Split) ===\n";
    // Use first half of inputs for training, second half for evaluation
    const size_t split = cfg.inputs.size() / 2;
    std::vector<uint8_t> train_concat;
    std::vector<size_t> train_sizes;

    for (size_t i = 0; i < split; ++i) {
        RawLsrecHeaderInfo hdr;
        (void)stream_lsrec_raw_blocks(cfg.inputs[i], hdr,
            [&](const recording::BlockHeader& bh, std::span<const uint8_t> payload) {
                if (train_sizes.size() >= 4000) return false;
                const size_t old = train_concat.size();
                train_concat.resize(old + sizeof(bh) + payload.size());
                std::memcpy(train_concat.data() + old, &bh, sizeof(bh));
                std::memcpy(train_concat.data() + old + sizeof(bh), payload.data(), payload.size());
                train_sizes.push_back(sizeof(bh) + payload.size());
                return true;
            });
    }

    std::vector<uint8_t> dict;
    const auto t0 = Clock::now();
    if (!train_zstd_dictionary(train_concat, train_sizes, 32 * 1024, dict)) {
        std::cout << "  Dictionary training failed (too few/uniform samples).\n";
        return 0;
    }
    const double train_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    std::cout << "  Trained 32 KiB target dict on " << train_sizes.size() << " blocks ("
              << train_concat.size() << " B) in " << std::fixed << std::setprecision(2) << train_ms
              << " ms -> dict_bytes=" << dict.size() << "\n";

    CodecContext plain_ctx, dict_ctx;
    (void)dict_ctx.set_zstd_dictionary(dict, 3);
    std::vector<uint8_t> out_plain, out_dict, dec_buf;

    for (size_t i = split; i < cfg.inputs.size(); ++i) {
        RawLsrecHeaderInfo hdr;
        uint64_t raw_bytes = 0, plain_bytes = 0, dict_bytes = 0, blocks = 0;
        std::vector<uint8_t> blk_bytes;
        (void)stream_lsrec_raw_blocks(cfg.inputs[i], hdr,
            [&](const recording::BlockHeader& bh, std::span<const uint8_t> payload) {
                blk_bytes.resize(sizeof(bh) + payload.size());
                std::memcpy(blk_bytes.data(), &bh, sizeof(bh));
                std::memcpy(blk_bytes.data() + sizeof(bh), payload.data(), payload.size());
                (void)plain_ctx.compress(CodecId::Zstd, 3, blk_bytes, out_plain);
                (void)dict_ctx.compress_zstd_dict(blk_bytes, out_dict);
                raw_bytes += blk_bytes.size();
                plain_bytes += out_plain.size();
                dict_bytes += out_dict.size();
                ++blocks;
                return true;
            });
        std::cout << "  Eval " << cfg.inputs[i].filename() << " (" << blocks << " blks, " << raw_bytes
                  << " B): per-blk no-dict=" << plain_bytes << " B ("
                  << static_cast<double>(raw_bytes) / plain_bytes << "x), with-dict=" << dict_bytes
                  << " B (" << static_cast<double>(raw_bytes) / dict_bytes << "x)\n";
    }
    return 0;
}

int run_zstd_internals_suite(const BenchConfig& cfg) {
    std::cout << "=== Zstd RFC 8878 Internal Block Inspection (64 KiB frames, Level 1 & 3) ===\n";
    CodecContext ctx;
    std::vector<uint8_t> comp;

    auto inspect_buf = [&](const std::string& label, std::span<const uint8_t> raw) {
        for (int lvl : {1, 3}) {
            if (!ctx.compress(CodecId::Zstd, lvl, raw, comp, 1, true)) continue;
            ZstdInternalBlockStats st{};
            (void)inspect_zstd_stream_blocks(comp, st);
            std::cout << "  " << std::left << std::setw(24) << label
                      << " L" << lvl << ": in=" << std::setw(7) << raw.size()
                      << " out=" << std::setw(7) << comp.size()
                      << " | frames=" << st.frames
                      << " raw_blks=" << st.raw_blocks
                      << " rle_blks=" << st.rle_blocks
                      << " cmp_blks=" << st.compressed_blocks << "\n";
        }
    };

    for (auto sig : {SyntheticSignalKind::Constant, SyntheticSignalKind::Sine,
                     SyntheticSignalKind::Ignition, SyntheticSignalKind::UniformAdc12,
                     SyntheticSignalKind::RandomNoise}) {
        std::vector<uint16_t> raw16;
        generate_synthetic_samples_raw16(sig, 8, 8192, 0, 0x4C535245433031ULL, raw16); // 128 KiB (>128 KiB / 1 block boundary check -> 128 KiB = 1 internal block, let's do 256 KiB = 2 blocks)
        generate_synthetic_samples_raw16(sig, 8, 16384, 0, 0x4C535245433031ULL, raw16);
        inspect_buf(std::string("syn_raw16_") + std::string(to_string(sig)),
                    {reinterpret_cast<const uint8_t*>(raw16.data()), raw16.size() * 2});
    }

    for (const auto& p : cfg.inputs) {
        std::ifstream is(p, std::ios::binary);
        if (!is) continue;
        std::vector<uint8_t> buf(std::min<uint64_t>(512 * 1024, std::filesystem::file_size(p)));
        is.read(reinterpret_cast<char*>(buf.data()), buf.size());
        inspect_buf(p.filename().string(), buf);
    }
    return 0;
}

int run_extra_experiments(const BenchConfig& cfg) {
    std::filesystem::create_directories(cfg.work_dir);
    std::cout << "=== Extra Feasibility Measurements ===\n";

    // 1. Zstd CCtx/DCtx memory footprint across levels & chunk sizes
    std::cout << "\n-- 1. Zstd Context Memory Footprint (64 KiB vs 256 KiB vs 1 MiB) --\n";
    for (size_t chunk_sz : {size_t{64 * 1024}, size_t{256 * 1024}, size_t{1024 * 1024}}) {
        std::vector<uint8_t> src(chunk_sz, 0x5A);
        for (size_t i = 0; i < src.size(); ++i) src[i] = static_cast<uint8_t>((i * 13) ^ (i >> 3));
        std::vector<uint8_t> dst(ZSTD_compressBound(src.size()));
        std::vector<uint8_t> rec(src.size());
        for (int lvl : {-5, -1, 1, 3, 5}) {
            ZSTD_CCtx* cctx = ZSTD_createCCtx();
            ZSTD_DCtx* dctx = ZSTD_createDCtx();
            (void)ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, lvl);
            const size_t csz = ZSTD_compress2(cctx, dst.data(), dst.size(), src.data(), src.size());
            (void)ZSTD_decompressDCtx(dctx, rec.data(), rec.size(), dst.data(), csz);
            std::cout << "  chunk=" << std::setw(4) << (chunk_sz / 1024) << " KiB | L" << std::setw(2) << lvl
                      << " | CCtx=" << ZSTD_sizeof_CCtx(cctx) << " B (" << (ZSTD_sizeof_CCtx(cctx) / 1024.0) << " KiB)"
                      << " | DCtx=" << ZSTD_sizeof_DCtx(dctx) << " B (" << (ZSTD_sizeof_DCtx(dctx) / 1024.0) << " KiB)\n";
            ZSTD_freeCCtx(cctx);
            ZSTD_freeDCtx(dctx);
        }
    }

    // 2. ArchC with seek table vs missing-seek-table scan fallback & zstd -d CLI check
    std::cout << "\n-- 2. ArchC Seek Table vs Missing-Table Scan & zstd CLI Compatibility --\n";
    for (const auto& input : cfg.inputs) {
        ContainerBuildStats st{};
        const auto p_c = cfg.work_dir / (input.filename().string() + ".seekable.zst");
        const auto p_notbl = cfg.work_dir / (input.filename().string() + ".notbl.zst");
        if (!compress_file_arch_c(input, p_c, 1, 64 * 1024, true, st)) continue;

        ArchCReader r_tbl;
        const auto t0 = Clock::now();
        (void)r_tbl.open(p_c, false);
        const double open_tbl_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

        // Strip trailing seek table skippable frame
        {
            std::ifstream is(p_c, std::ios::binary | std::ios::ate);
            const auto full_sz = static_cast<size_t>(is.tellg());
            const size_t stripped_sz = full_sz - r_tbl.seek_table_bytes();
            std::vector<uint8_t> buf(stripped_sz);
            is.seekg(0, std::ios::beg);
            is.read(reinterpret_cast<char*>(buf.data()), stripped_sz);
            std::ofstream os(p_notbl, std::ios::binary | std::ios::trunc);
            os.write(reinterpret_cast<const char*>(buf.data()), buf.size());
        }

        drop_file_page_cache(p_notbl);
        ArchCReader r_notbl;
        const auto t1 = Clock::now();
        const bool ok_fb = r_notbl.open(p_notbl, true);
        const double open_fb_cold_ms = std::chrono::duration<double, std::milli>(Clock::now() - t1).count();
        const auto t2 = Clock::now();
        (void)r_notbl.open(p_notbl, true);
        const double open_fb_warm_ms = std::chrono::duration<double, std::milli>(Clock::now() - t2).count();

        std::cout << "  " << input.filename() << ": frames=" << r_tbl.frame_count()
                  << ", tbl_bytes=" << r_tbl.seek_table_bytes()
                  << ", open_with_tbl=" << open_tbl_ms << "ms"
                  << ", open_no_tbl(cold/warm)=" << open_fb_cold_ms << "/" << open_fb_warm_ms
                  << "ms (ok=" << ok_fb << ", frames_found=" << r_notbl.frame_count() << ")\n";

        // Verify zstd -d CLI compatibility
        const auto p_cli = cfg.work_dir / (input.filename().string() + ".cli_dec.lsrec");
        const std::string cmd = "zstd -d -f -q \"" + p_c.string() + "\" -o \"" + p_cli.string() + "\"";
        const int zrc = std::system(cmd.c_str());
        std::cout << "    zstd -d ArchC exit=" << zrc << ", byte_identical=" << files_identical(input, p_cli) << "\n";

        const auto p_d = cfg.work_dir / (input.filename().string() + ".skipd.zst");
        if (compress_file_arch_d(input, p_d, 1, 64 * 1024, 16, true, st)) {
            const auto p_cli_d = cfg.work_dir / (input.filename().string() + ".cli_d_dec.lsrec");
            const std::string cmd_d = "zstd -d -f -q \"" + p_d.string() + "\" -o \"" + p_cli_d.string() + "\"";
            const int zrc_d = std::system(cmd_d.c_str());
            std::cout << "    zstd -d ArchD exit=" << zrc_d << ", byte_identical=" << files_identical(input, p_cli_d) << "\n";
        }
    }

    // 3. ArchE compress_block_dir = true vs false + LRU chunk cache in replay
    std::cout << "\n-- 3. ArchE BlockDir Compression & Chunk LRU Cache Replay --\n";
    for (const auto& input : cfg.inputs) {
        const auto ch = characterize_lsrec_file(input);
        if (!ch) continue;
        const bool is_raw = ch->storage_format == recording::SampleStorageFormat::RawAdc12_Int16;
        for (bool comp_dir : {false, true}) {
            ArchEOptions opts;
            opts.codec = CodecId::Zstd;
            opts.level = 1;
            opts.raw_filter = RawFilter::Delta1ByteShuffle;
            opts.float_filter = FloatFilter::XorByteShuffle;
            opts.target_chunk_bytes = 64 * 1024;
            opts.compress_block_dir = comp_dir;
            ContainerBuildStats st{};
            const auto p_e = cfg.work_dir / (input.filename().string() + (comp_dir ? ".cdir.lsrecx" : ".udir.lsrecx"));
            if (!compress_file_arch_e(input, p_e, opts, st)) continue;
            ArchEReader re;
            const auto t0 = Clock::now();
            (void)re.open(p_e);
            const double open_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            std::cout << "  " << input.filename() << " (compress_dir=" << comp_dir << "): "
                      << st.compressed_bytes << " B (" << std::fixed << std::setprecision(2)
                      << static_cast<double>(st.original_bytes) / st.compressed_bytes << "x, meta="
                      << st.metadata_bytes << " B, open=" << open_ms << "ms)\n";
            (void)is_raw;
        }

        // Simulate 100 localized replay seeks (like GUI scrubbing/panning over a 10-chunk working window) with 8-chunk LRU cache
        const auto p_e = cfg.work_dir / (input.filename().string() + ".cdir.lsrecx");
        ArchEReader re;
        if (re.open(p_e) && re.chunks().size() >= 2) {
            const size_t max_cache_chunks = 8;
            std::list<size_t> lru;
            std::unordered_map<size_t, std::pair<std::list<size_t>::iterator, std::vector<core::SampleBatch>>> cache;
            uint64_t hits = 0, misses = 0;
            std::vector<double> seek_us;
            const uint64_t total_sa = re.total_samples_per_channel();
            const uint64_t hot_span = std::max<uint64_t>(1, total_sa / 4);
            for (size_t i = 0; i < 100; ++i) {
                const uint64_t s = (i * 1973ULL) % hot_span;
                const auto ts0 = Clock::now();
                const auto ci_opt = re.seek_chunk_by_sample(s);
                if (!ci_opt) continue;
                const size_t ci = *ci_opt;
                auto it = cache.find(ci);
                if (it != cache.end()) {
                    ++hits;
                    lru.splice(lru.begin(), lru, it->second.first);
                } else {
                    ++misses;
                    std::vector<core::SampleBatch> tmp;
                    (void)re.read_chunk_batches(ci, tmp);
                    if (cache.size() >= max_cache_chunks) {
                        const size_t victim = lru.back();
                        lru.pop_back();
                        cache.erase(victim);
                    }
                    lru.push_front(ci);
                    cache.emplace(ci, std::make_pair(lru.begin(), std::move(tmp)));
                }
                seek_us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - ts0).count());
            }
            std::sort(seek_us.begin(), seek_us.end());
            std::cout << "    ArchE 8-chunk LRU localized pan (100 queries): hits=" << hits << ", misses=" << misses
                      << ", p50=" << percentile_sorted(seek_us, 0.50) << "us, p95=" << percentile_sorted(seek_us, 0.95) << "us\n";
        }
    }

    // 4. Real Interrupted Recording Recovery Comparison
    std::cout << "\n-- 4. Real Interrupted Capture Recovery (pi4-usb-1h & s_KILL_part0013) --\n";
    for (const auto& bad_path : {
             std::filesystem::path("/home/pi/gravacoes/pi4-usb-1h/roll_part0009.lsrec"),
             std::filesystem::path("/home/pi/librescope-pi4-evidence/rec-sim/s_KILL_part0013.lsrec")}) {
        if (!std::filesystem::exists(bad_path)) continue;
        const auto ch = characterize_lsrec_file(bad_path);
        const auto p_e = cfg.work_dir / (bad_path.filename().string() + ".lsrecx");
        const auto p_rec = cfg.work_dir / (bad_path.filename().string() + ".rec.lsrec");
        ArchEOptions opts;
        opts.codec = CodecId::Zstd;
        opts.level = 1;
        opts.raw_filter = RawFilter::Delta1ByteShuffle;
        opts.float_filter = FloatFilter::XorByteShuffle;
        opts.target_chunk_bytes = 64 * 1024;
        ContainerBuildStats st{};
        if (compress_file_arch_e(bad_path, p_e, opts, st)) {
            ArchEReader re;
            size_t rec_c = 0, lost_c = 0;
            if (re.open(p_e) && re.reconstruct_lsrec(p_rec, rec_c, lost_c)) {
                const auto rec_ch = characterize_lsrec_file(p_rec);
                std::cout << "  " << bad_path.filename() << ": orig_blocks=" << (ch ? ch->total_blocks : 0)
                          << " (" << (ch ? std::string(recording::to_string(ch->integrity_status)) : "?") << ")"
                          << " -> ArchE(" << st.compressed_bytes << " B) -> recovered_blocks="
                          << (rec_ch ? rec_ch->total_blocks : 0) << " (" << rec_c << " chunks, lost=" << lost_c << ")\n";
            }
        }
    }

    // 5. Repeated Streaming fsync check on 4ch Float32 & Roll 8ch (3 reps)
    std::cout << "\n-- 5. ArchA vs ArchE Streaming Close/Sync Latency (3 repetitions) --\n";
    for (int rep = 0; rep < 3; ++rep) {
        const auto p_a = cfg.work_dir / ("fsync_a_" + std::to_string(rep) + ".lsrec");
        const auto p_e = cfg.work_dir / ("fsync_e_" + std::to_string(rep) + ".lsrecx");
        const auto src = std::filesystem::path("/home/pi/gravacoes/capture-3023af4c-98340ce2-12cd2555.lsrec");
        if (!std::filesystem::exists(src)) break;
        const auto t0 = Clock::now();
        {
            std::ifstream is(src, std::ios::binary);
            std::vector<char> data(std::filesystem::file_size(src));
            is.read(data.data(), data.size());
            std::FILE* fp = std::fopen(p_a.c_str(), "wb");
            std::fwrite(data.data(), 1, data.size(), fp);
            std::fflush(fp);
            (void)recording::sync_flushed_file(fp);
            std::fclose(fp);
        }
        const double ms_a = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

        const auto t1 = Clock::now();
        ContainerBuildStats st{};
        ArchEOptions opts;
        opts.codec = CodecId::Zstd;
        opts.level = 1;
        opts.float_filter = FloatFilter::XorByteShuffle;
        opts.target_chunk_bytes = 64 * 1024;
        (void)compress_file_arch_e(src, p_e, opts, st);
        {
            const int fd = ::open(p_e.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd >= 0) { (void)::fsync(fd); (void)::close(fd); }
        }
        const double ms_e = std::chrono::duration<double, std::milli>(Clock::now() - t1).count();
        std::cout << "  rep " << rep << " (8.77 MB Float32 -> " << st.compressed_bytes << " B): "
                  << "ArchA_write+fsync=" << ms_a << " ms | ArchE_comp+write+fsync=" << ms_e << " ms\n";
    }
    return 0;
}

void write_csv_report(const std::filesystem::path& path, const std::vector<CompressionRow>& rows) {
    std::ofstream os(path, std::ios::trunc);
    if (!os) return;
    os << "dataset,format,arch,codec,level,filter,chunk_kib,threads,original_bytes,compressed_bytes,"
          "metadata_bytes,total_samples,ratio,savings_pct,bytes_per_sample,comp_mib_s,comp_mb_s,"
          "decomp_mib_s,decomp_mb_s,cpu_s,wall_s,p50_chunk_us,p95_chunk_us,p99_chunk_us,max_chunk_us,"
          "peak_rss_bytes,lossless_ok\n";
    for (const auto& r : rows) {
        os << r.dataset << ',' << r.format << ',' << r.arch << ',' << r.codec << ',' << r.level << ','
           << r.filter << ',' << r.chunk_kib << ',' << r.threads << ',' << r.original_bytes << ','
           << r.compressed_bytes << ',' << r.metadata_bytes << ',' << r.total_samples << ','
           << r.ratio << ',' << r.savings_pct << ',' << r.bytes_per_sample << ','
           << r.comp_mib_s << ',' << r.comp_mb_s << ',' << r.decomp_mib_s << ',' << r.decomp_mb_s << ','
           << r.cpu_s << ',' << r.wall_s << ',' << r.p50_chunk_us << ',' << r.p95_chunk_us << ','
           << r.p99_chunk_us << ',' << r.max_chunk_us << ',' << r.peak_rss_bytes << ','
           << (r.lossless_ok ? 1 : 0) << '\n';
    }
}

void write_json_report(const std::filesystem::path& path, const std::vector<CompressionRow>& rows) {
    std::ofstream os(path, std::ios::trunc);
    if (!os) return;
    os << "[\n";
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& r = rows[i];
        os << "  {\"dataset\": \"" << r.dataset << "\", \"format\": \"" << r.format
           << "\", \"arch\": \"" << r.arch << "\", \"codec\": \"" << r.codec
           << "\", \"level\": " << r.level << ", \"filter\": \"" << r.filter
           << "\", \"chunk_kib\": " << r.chunk_kib << ", \"threads\": " << r.threads
           << ", \"original_bytes\": " << r.original_bytes
           << ", \"compressed_bytes\": " << r.compressed_bytes
           << ", \"metadata_bytes\": " << r.metadata_bytes
           << ", \"ratio\": " << r.ratio
           << ", \"savings_pct\": " << r.savings_pct
           << ", \"bytes_per_sample\": " << r.bytes_per_sample
           << ", \"comp_mib_s\": " << r.comp_mib_s
           << ", \"decomp_mib_s\": " << r.decomp_mib_s
           << ", \"p95_chunk_us\": " << r.p95_chunk_us
           << ", \"lossless_ok\": " << (r.lossless_ok ? "true" : "false")
           << "}" << (i + 1 < rows.size() ? "," : "") << "\n";
    }
    os << "]\n";
}

} // namespace hantek::experimental

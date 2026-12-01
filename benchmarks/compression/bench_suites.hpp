#pragma once

#include "benchmarks/compression/codecs.hpp"
#include "benchmarks/compression/experimental_containers.hpp"
#include "benchmarks/compression/lsrec_corpus.hpp"
#include "benchmarks/compression/reversible_filters.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace hantek::experimental {

struct BenchConfig {
    std::filesystem::path work_dir{"/tmp/lsrec_comp_bench"};
    std::vector<std::filesystem::path> inputs;
    std::filesystem::path manifest_path;
    CodecId codec{CodecId::Zstd};
    int level{1};
    size_t chunk_kib{64};
    std::string filter_name{"none"};
    int threads{1};
    int repeat{5};
    char arch{'E'};
    std::filesystem::path csv_path;
    std::filesystem::path json_path;
    // Round 3 policy sweeps; empty selects the suite defaults. 0 means "off".
    std::vector<double> chunk_deadlines_s;
    std::vector<double> fsync_intervals_s;
    std::vector<double> stall_seconds;
};

struct CompressionRow {
    std::string dataset;
    std::string format;
    std::string arch;
    std::string codec;
    int level{0};
    std::string filter;
    size_t chunk_kib{0};
    int threads{1};
    uint64_t original_bytes{0};
    uint64_t payload_bytes{0};
    uint64_t compressed_bytes{0};
    uint64_t metadata_bytes{0};
    uint64_t total_samples{0};
    double ratio{1.0};
    double savings_pct{0.0};
    double bytes_per_sample{0.0};
    double comp_mib_s{0.0};
    double comp_mb_s{0.0};
    double decomp_mib_s{0.0};
    double decomp_mb_s{0.0};
    double cpu_s{0.0};
    double wall_s{0.0};
    double p50_chunk_us{0.0};
    double p95_chunk_us{0.0};
    double p99_chunk_us{0.0};
    double max_chunk_us{0.0};
    uint64_t peak_rss_bytes{0};
    bool lossless_ok{false};
};

struct ProcIoCounters {
    uint64_t rchar{0};
    uint64_t wchar{0};
    uint64_t syscr{0};
    uint64_t syscw{0};
    uint64_t read_bytes{0};
    uint64_t write_bytes{0};
    bool valid{false};
};

[[nodiscard]] ProcIoCounters read_proc_io();
[[nodiscard]] double process_cpu_seconds();
[[nodiscard]] uint64_t process_peak_rss_bytes();
void drop_file_page_cache(const std::filesystem::path& path);
void print_environment_banner();

int run_characterize(const std::vector<std::filesystem::path>& targets);
int run_single_benchmark(const BenchConfig& cfg, std::vector<CompressionRow>& rows);
int run_codecs_and_filters_suite(const BenchConfig& cfg, std::vector<CompressionRow>& rows);
int run_frames_and_deadlines_suite(const BenchConfig& cfg, std::vector<CompressionRow>& rows);
int run_architectures_suite(const BenchConfig& cfg, std::vector<CompressionRow>& rows);
int run_streaming_io_suite(const BenchConfig& cfg);
int run_replay_seek_suite(const BenchConfig& cfg);
int run_dictionary_suite(const BenchConfig& cfg);
int run_zstd_internals_suite(const BenchConfig& cfg);
int run_extra_experiments(const BenchConfig& cfg);

void write_csv_report(const std::filesystem::path& path, const std::vector<CompressionRow>& rows);
void write_json_report(const std::filesystem::path& path, const std::vector<CompressionRow>& rows);

} // namespace hantek::experimental

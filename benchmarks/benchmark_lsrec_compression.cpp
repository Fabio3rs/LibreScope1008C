#include "benchmarks/compression/bench_suites.hpp"
#include "benchmarks/compression/bench_suites_v2.hpp"
#include "benchmarks/compression/bench_suites_rt.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {

bool parse_int(std::string_view sv, int& out) noexcept {
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), out);
    return ec == std::errc{} && ptr == sv.data() + sv.size();
}

void print_usage() {
    std::cout << "Usage:\n"
              << "  benchmark_lsrec_compression --characterize <path_or_dir> [...]\n"
              << "  benchmark_lsrec_compression --suite <name> [options]\n"
              << "Suites (Round 1): all, single, codecs, filters, frames, arch, streaming, replay, dict, internals, extra\n"
              << "Suites (Round 2): revalidate, fair_ab, columnar, channels, granularity, indexes, durability, large, soak, profiling, pareto, all_v2\n"
              << "Options:\n"
              << "  --input <file.lsrec>         Input LSREC file (repeatable)\n"
              << "  --manifest <file.json>       Input rotated session manifest\n"
              << "  --codec <none|zstd|lz4|lz4hc|zlib|flac|lzma2>\n"
              << "  --level <int>                Codec compression level (default 1)\n"
              << "  --chunk-kib <int>            Target uncompressed chunk size in KiB (default 64)\n"
              << "  --filter <name>              Reversible filter\n"
              << "  --threads <int>              Compression worker threads (default 1)\n"
              << "  --repeat <int>               Repetitions per measurement (default 5)\n"
              << "  --duration <sec>             Duration for soak suite / per fsync_cadence run (default 60)\n"
              << "  --chunk-deadline <s[,s...]>  Chunk deadlines in seconds, 0 = off (deadline_policy, fsync_cadence)\n"
              << "  --fsync-interval <s[,s...]>  fsync intervals in seconds, 0 = off (fsync_cadence)\n"
              << "  --stall <s[,s...]>           Injected writer stalls in seconds (stall)\n"
              << "  Round 3 suites: deadline_policy, idle_deadline, fsync_cadence, stall, all_rt\n"
              << "  --rss-probe <mode>           Isolated single-run RSS probe (archA_index|archE3_write|archE3_read)\n"
              << "  --arch <A|B|C|D|E|M>         Architecture for --suite single (M=in-memory)\n"
              << "  --work-dir <dir>             Scratch directory for file outputs\n"
              << "  --csv <file.csv>             Write CSV summary\n"
              << "  --json <file.json>           Write JSON summary\n";
}

} // namespace

int main(int argc, char** argv) {
    using namespace hantek::experimental;

    if (argc < 2) {
        print_usage();
        return 2;
    }

    BenchConfig cfg;
    std::string suite = "single";
    int duration_sec = 60;
    std::string rss_probe_mode;
    std::vector<std::filesystem::path> characterize_targets;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        auto need_val = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << name << "\n";
                std::exit(2);
            }
            return argv[++i];
        };

        if (arg == "--help" || arg == "-h") {
            print_usage();
            return 0;
        } else if (arg == "--characterize") {
            suite = "characterize";
            characterize_targets.emplace_back(need_val("--characterize"));
        } else if (arg == "--suite") {
            suite = need_val("--suite");
        } else if (arg == "--input") {
            cfg.inputs.emplace_back(need_val("--input"));
        } else if (arg == "--manifest") {
            cfg.manifest_path = need_val("--manifest");
        } else if (arg == "--codec") {
            const auto* v = need_val("--codec");
            if (!parse_codec(v, cfg.codec)) {
                std::cerr << "Unknown codec: " << v << "\n";
                return 2;
            }
        } else if (arg == "--level") {
            if (!parse_int(need_val("--level"), cfg.level)) return 2;
        } else if (arg == "--chunk-kib") {
            int kib = 0;
            if (!parse_int(need_val("--chunk-kib"), kib) || kib < 1) return 2;
            cfg.chunk_kib = static_cast<size_t>(kib);
        } else if (arg == "--filter") {
            cfg.filter_name = need_val("--filter");
        } else if (arg == "--threads") {
            if (!parse_int(need_val("--threads"), cfg.threads) || cfg.threads < 1) return 2;
        } else if (arg == "--repeat") {
            if (!parse_int(need_val("--repeat"), cfg.repeat) || cfg.repeat < 1) return 2;
        } else if (arg == "--duration") {
            if (!parse_int(need_val("--duration"), duration_sec) || duration_sec < 1) return 2;
        } else if (arg == "--chunk-deadline" || arg == "--fsync-interval" || arg == "--stall") {
            auto& list = arg == "--chunk-deadline" ? cfg.chunk_deadlines_s
                       : arg == "--fsync-interval" ? cfg.fsync_intervals_s : cfg.stall_seconds;
            const std::string spec = need_val(arg.data());
            size_t pos = 0;
            while (pos <= spec.size()) {
                const size_t comma = std::min(spec.find(',', pos), spec.size());
                char* end = nullptr;
                const std::string item = spec.substr(pos, comma - pos);
                const double v = std::strtod(item.c_str(), &end);
                if (item.empty() || end != item.c_str() + item.size() || v < 0) {
                    std::cerr << "Invalid value for " << arg << ": " << spec << "\n";
                    return 2;
                }
                list.push_back(v);
                pos = comma + 1;
            }
        } else if (arg == "--rss-probe") {
            suite = "rss_probe";
            rss_probe_mode = need_val("--rss-probe");
        } else if (arg == "--arch") {
            const std::string_view v = need_val("--arch");
            if (v.size() != 1) return 2;
            cfg.arch = v[0];
        } else if (arg == "--work-dir") {
            cfg.work_dir = need_val("--work-dir");
        } else if (arg == "--csv") {
            cfg.csv_path = need_val("--csv");
        } else if (arg == "--json") {
            cfg.json_path = need_val("--json");
        } else if (!arg.starts_with("--") && suite == "characterize") {
            characterize_targets.emplace_back(arg);
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            return 2;
        }
    }

    if (suite == "rss_probe") {
        return run_isolated_rss_probe(cfg, rss_probe_mode);
    }

    print_environment_banner();
    std::vector<CompressionRow> rows;
    int rc = 0;

    if (suite == "characterize") {
        rc = run_characterize(characterize_targets);
    } else if (suite == "single") {
        rc = run_single_benchmark(cfg, rows);
    } else if (suite == "codecs" || suite == "filters") {
        rc = run_codecs_and_filters_suite(cfg, rows);
    } else if (suite == "frames") {
        rc = run_frames_and_deadlines_suite(cfg, rows);
    } else if (suite == "arch") {
        rc = run_architectures_suite(cfg, rows);
    } else if (suite == "streaming") {
        rc = run_streaming_io_suite(cfg);
    } else if (suite == "replay") {
        rc = run_replay_seek_suite(cfg);
    } else if (suite == "dict") {
        rc = run_dictionary_suite(cfg);
    } else if (suite == "internals") {
        rc = run_zstd_internals_suite(cfg);
    } else if (suite == "extra") {
        rc = run_extra_experiments(cfg);
    } else if (suite == "all") {
        rc |= run_codecs_and_filters_suite(cfg, rows);
        rc |= run_frames_and_deadlines_suite(cfg, rows);
        rc |= run_architectures_suite(cfg, rows);
        rc |= run_zstd_internals_suite(cfg);
        rc |= run_dictionary_suite(cfg);
        rc |= run_replay_seek_suite(cfg);
        rc |= run_streaming_io_suite(cfg);
    } else if (suite == "revalidate") {
        rc = run_revalidate_suite(cfg);
    } else if (suite == "fair_ab") {
        rc = run_fair_ab_suite(cfg);
    } else if (suite == "columnar") {
        rc = run_columnar_and_crc_suite(cfg);
    } else if (suite == "channels") {
        rc = run_channel_selective_suite(cfg);
    } else if (suite == "granularity") {
        rc = run_granularity_and_deadlines_suite(cfg);
    } else if (suite == "indexes") {
        rc = run_indexes_cache_envelopes_suite(cfg);
    } else if (suite == "durability") {
        rc = run_durability_recovery_rotated_suite(cfg);
    } else if (suite == "large") {
        rc = run_large_files_suite(cfg);
    } else if (suite == "soak") {
        rc = run_sustained_soak_suite(cfg, duration_sec);
    } else if (suite == "profiling") {
        rc = run_profiling_neon_suite(cfg);
    } else if (suite == "pareto") {
        rc = run_pareto_summary_suite(cfg);
    } else if (suite == "deadline_policy") {
        rc = run_deadline_policy_suite(cfg);
    } else if (suite == "idle_deadline") {
        rc = run_idle_deadline_suite(cfg);
    } else if (suite == "fsync_cadence") {
        rc = run_fsync_cadence_suite(cfg, duration_sec);
    } else if (suite == "stall") {
        rc = run_stall_tolerance_suite(cfg);
    } else if (suite == "all_rt") {
        rc |= run_deadline_policy_suite(cfg);
        rc |= run_idle_deadline_suite(cfg);
        rc |= run_stall_tolerance_suite(cfg);
        rc |= run_fsync_cadence_suite(cfg, duration_sec);
    } else if (suite == "all_v2") {
        rc |= run_revalidate_suite(cfg);
        rc |= run_fair_ab_suite(cfg);
        rc |= run_columnar_and_crc_suite(cfg);
        rc |= run_channel_selective_suite(cfg);
        rc |= run_granularity_and_deadlines_suite(cfg);
        rc |= run_indexes_cache_envelopes_suite(cfg);
        rc |= run_durability_recovery_rotated_suite(cfg);
        rc |= run_profiling_neon_suite(cfg);
        rc |= run_pareto_summary_suite(cfg);
    } else {
        std::cerr << "Unknown suite: " << suite << "\n";
        return 2;
    }

    if (!cfg.csv_path.empty() && !rows.empty()) write_csv_report(cfg.csv_path, rows);
    if (!cfg.json_path.empty() && !rows.empty()) write_json_report(cfg.json_path, rows);
    return rc;
}

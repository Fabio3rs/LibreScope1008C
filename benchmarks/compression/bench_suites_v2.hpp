#pragma once

#include "benchmarks/compression/bench_suites.hpp"

#include <filesystem>
#include <string>

namespace hantek::experimental {

int run_revalidate_suite(const BenchConfig& cfg);
int run_fair_ab_suite(const BenchConfig& cfg);
int run_columnar_and_crc_suite(const BenchConfig& cfg);
int run_channel_selective_suite(const BenchConfig& cfg);
int run_granularity_and_deadlines_suite(const BenchConfig& cfg);
int run_indexes_cache_envelopes_suite(const BenchConfig& cfg);
int run_durability_recovery_rotated_suite(const BenchConfig& cfg);
int run_large_files_suite(const BenchConfig& cfg);
int run_sustained_soak_suite(const BenchConfig& cfg, int duration_sec = 60);
int run_profiling_neon_suite(const BenchConfig& cfg);
int run_pareto_summary_suite(const BenchConfig& cfg);
int run_isolated_rss_probe(const BenchConfig& cfg, const std::string& mode);

} // namespace hantek::experimental

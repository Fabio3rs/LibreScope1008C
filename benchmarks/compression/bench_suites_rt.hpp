#pragma once

#include "benchmarks/compression/bench_suites.hpp"

namespace hantek::experimental {

// Round 3: real-time chunk deadline and fsync policy.
// deadline_policy: offline ratio x chunk deadline (block timestamps) x chunk target x CRC strategy,
//                  each output reconstructed and compared byte for byte with the input.
// idle_deadline:   live RecordingQueue + writer; how long an open chunk stays in RAM after input stops.
// fsync_cadence:   live replay of real captures at their native block rate, Arch A vs E, fsync every N s.
// stall:           one injected writer stall of S s; queue peak, drops and memory held by the backlog.
int run_deadline_policy_suite(const BenchConfig& cfg);
int run_idle_deadline_suite(const BenchConfig& cfg);
int run_fsync_cadence_suite(const BenchConfig& cfg, int duration_sec);
int run_stall_tolerance_suite(const BenchConfig& cfg);

} // namespace hantek::experimental

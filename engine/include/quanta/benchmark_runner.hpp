#pragma once

#include <string>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/workload.hpp"

namespace quanta {

struct BenchmarkOptions {
  std::string workload_name = "all";  // blur | voxel | matmul | all
  std::string target_mode = "both";   // cpu | gpu | both
  std::string out_path;               // CSV path (or directory if workload == all)
  int warmup_iters = 10;              // §6.3: 10 warm-up iterations
  int measure_iters = 30;             // §6.3: >=30 measured iterations
};

/// Runs the benchmark sweep following all §6 rules and writes CSV (§6.4).
int run_benchmarks(const Config& cfg, const BenchmarkOptions& opts);

/// Reads CSVs from `in_dir`, fits alpha/beta per (workload, target),
/// prints summary stats (including median & p95 and fit error), and writes `out_json`.
int run_fit_command(const std::string& in_dir, const std::string& out_json);

/// Verifies Scheduler v1 decisions against measured times on held-out sizes.
int run_verify_command(const Config& cfg, const std::string& fits_json,
                       const std::string& results_dir);

}  // namespace quanta

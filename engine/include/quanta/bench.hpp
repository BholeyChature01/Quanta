#pragma once

#include <string>
#include <vector>
#include "quanta/config.hpp"
#include "quanta/workload.hpp"

namespace quanta {

struct BenchSummaryRow {
  std::string workload;
  std::string target;
  size_t size = 0;
  std::string unit;
  int threads = 1;
  double median_total_ms = 0.0;
  double p95_total_ms = 0.0;
  double median_h2d_ms = 0.0;
  double median_kernel_ms = 0.0;
  double median_d2h_ms = 0.0;
};

struct BenchOptions {
  int warmup_iters = 10;
  int measure_iters = 30;
  std::string out_csv_path;
  std::string target_filter = "all";  // "all", "cpu", "gpu"
  std::vector<size_t> custom_sizes;
};

std::vector<BenchSummaryRow> run_benchmark(Workload& workload, const Config& cfg,
                                           const BenchOptions& opts);

}  // namespace quanta

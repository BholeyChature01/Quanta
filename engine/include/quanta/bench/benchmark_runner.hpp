#pragma once

#include <string>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/workload.hpp"

namespace quanta {

struct BenchmarkOptions {
  std::string workload_name = "all";
  std::string target_mode = "both";
  std::string out_path;
  int warmup_iters = 10;
  int measure_iters = 30;
};

int run_benchmarks(const Config& cfg, const BenchmarkOptions& opts);

int run_fit_command(const std::string& in_dir, const std::string& out_json);

int run_verify_command(const Config& cfg, const std::string& fits_json,
                       const std::string& results_dir);

}

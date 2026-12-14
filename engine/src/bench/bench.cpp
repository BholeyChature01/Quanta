#include "quanta/bench.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <vector>

#if QUANTA_HAS_CUDA
#include "quanta/cuda_utils.hpp"
#endif

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace quanta {

namespace {

std::string get_hostname() {
#ifdef _WIN32
  char buf[256];
  DWORD sz = sizeof(buf);
  if (GetComputerNameA(buf, &sz)) return std::string(buf);
  return "windows-host";
#else
  char buf[256];
  if (gethostname(buf, sizeof(buf)) == 0) return std::string(buf);
  return "unix-host";
#endif
}

std::string get_git_commit() {
#ifdef _WIN32
  FILE* pipe = _popen("git rev-parse --short HEAD 2>NUL", "r");
#else
  FILE* pipe = popen("git rev-parse --short HEAD 2>/dev/null", "r");
#endif
  if (!pipe) return "nogit";
  char buf[64] = {};
  std::string result;
  if (fgets(buf, sizeof(buf), pipe)) {
    result = buf;
    while (!result.empty() && (result.back() == '\n' || result.back() == '\r')) {
      result.pop_back();
    }
  }
#ifdef _WIN32
  _pclose(pipe);
#else
  pclose(pipe);
#endif
  return result.empty() ? "nogit" : result;
}

double percentile(std::vector<double> v, double pct) {
  if (v.empty()) return 0.0;
  std::sort(v.begin(), v.end());
  double idx = (pct / 100.0) * static_cast<double>(v.size() - 1);
  size_t lo = static_cast<size_t>(idx);
  size_t hi = std::min(lo + 1, v.size() - 1);
  double frac = idx - static_cast<double>(lo);
  return v[lo] * (1.0 - frac) + v[hi] * frac;
}

}  // namespace

std::vector<BenchSummaryRow> run_benchmark(Workload& workload, const Config& cfg,
                                           const BenchOptions& opts) {
  const int threads = cfg.effective_omp_threads();
  const std::string host = get_hostname();
  const std::string commit = get_git_commit();
  std::string gpu_name = "none";

#if QUANTA_HAS_CUDA
  const bool run_gpu = (opts.target_filter == "all" || opts.target_filter == "gpu");
  if (run_gpu) {
    cuda::init_cuda_context();
    gpu_name = cuda::get_gpu_name();
  }
#else
  const bool run_gpu = false;
#endif
  const bool run_cpu = (opts.target_filter == "all" || opts.target_filter == "cpu");

  std::ofstream csv;
  if (!opts.out_csv_path.empty()) {
    std::filesystem::path p(opts.out_csv_path);
    if (p.has_parent_path()) {
      std::filesystem::create_directories(p.parent_path());
    }
    csv.open(opts.out_csv_path, std::ios::out | std::ios::trunc);
    if (!csv.is_open()) {
      throw std::runtime_error("Failed to open output CSV: " + opts.out_csv_path);
    }
    csv << "workload,target,size,unit,threads,iter,h2d_ms,kernel_ms,d2h_ms,total_ms,host,gpu_name,commit\n";
  }

  const auto sizes =
      opts.custom_sizes.empty() ? workload.default_sweep_sizes() : opts.custom_sizes;

  std::vector<BenchSummaryRow> summary;

  for (size_t sz : sizes) {
    auto input = workload.make_input(sz, 42);
    const size_t n_units = workload.size_units(*input);
    auto cpu_out = workload.make_output(*input);
    auto gpu_out = workload.make_output(*input);

    // Output equivalence verification before recording timings
    if (run_cpu && run_gpu) {
      auto rc = workload.run_cpu(*input, *cpu_out, threads);
      auto rg = workload.run_gpu(*input, *gpu_out);
      if (!rc.ok) throw std::runtime_error("CPU run failed: " + rc.error);
      if (!rg.ok) throw std::runtime_error("GPU run failed: " + rg.error);
      if (!workload.outputs_match(*cpu_out, *gpu_out)) {
        throw std::runtime_error("CPU/GPU output mismatch for " + workload.name() +
                                 " at size " + std::to_string(n_units));
      }
    }

    auto bench_target = [&](const std::string& target_name, bool is_gpu) {
      for (int w = 0; w < opts.warmup_iters; ++w) {
        auto r = is_gpu ? workload.run_gpu(*input, *gpu_out)
                        : workload.run_cpu(*input, *cpu_out, threads);
        if (!r.ok) throw std::runtime_error(target_name + " warmup failed: " + r.error);
      }

      std::vector<double> totals, h2ds, kerns, d2hs;
      totals.reserve(static_cast<size_t>(opts.measure_iters));

      for (int it = 0; it < opts.measure_iters; ++it) {
        auto r = is_gpu ? workload.run_gpu(*input, *gpu_out)
                        : workload.run_cpu(*input, *cpu_out, threads);
        if (!r.ok) throw std::runtime_error(target_name + " iter failed: " + r.error);

        totals.push_back(r.total_ms);
        h2ds.push_back(r.h2d_ms);
        kerns.push_back(r.kernel_ms);
        d2hs.push_back(r.d2h_ms);

        if (csv.is_open()) {
          csv << workload.name() << ',' << target_name << ',' << n_units << ','
              << workload.unit_name() << ',' << (is_gpu ? 1 : threads) << ',' << it << ','
              << std::fixed << std::setprecision(6) << r.h2d_ms << ',' << r.kernel_ms << ','
              << r.d2h_ms << ',' << r.total_ms << ',' << host << ','
              << (is_gpu ? gpu_name : "none") << ',' << commit << '\n';
        }
      }

      BenchSummaryRow row;
      row.workload = workload.name();
      row.target = target_name;
      row.size = n_units;
      row.unit = workload.unit_name();
      row.threads = is_gpu ? 1 : threads;
      row.median_total_ms = percentile(totals, 50.0);
      row.p95_total_ms = percentile(totals, 95.0);
      row.median_h2d_ms = percentile(h2ds, 50.0);
      row.median_kernel_ms = percentile(kerns, 50.0);
      row.median_d2h_ms = percentile(d2hs, 50.0);
      summary.push_back(row);
    };

    if (run_cpu) bench_target("cpu", false);
    if (run_gpu) bench_target("gpu", true);
  }

  return summary;
}

}  // namespace quanta

#include "quanta/bench/benchmark_runner.hpp"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/scheduler/scheduler.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace quanta {

namespace {

std::string get_host_name() {
#ifdef _WIN32
  const char* comp = std::getenv("COMPUTERNAME");
  if (comp && *comp) return std::string(comp);
#else
  const char* host = std::getenv("HOSTNAME");
  if (host && *host) return std::string(host);
#endif
  return "localhost";
}

std::string get_commit_hash() {
#ifdef QUANTA_GIT_COMMIT
  return std::string(QUANTA_GIT_COMMIT);
#else
  return "unknown";
#endif
}

std::vector<std::unique_ptr<Workload>> select_workloads(const std::string& name) {
  std::vector<std::unique_ptr<Workload>> out;
  if (name == "blur" || name == "all") out.push_back(make_blur_workload());
  if (name == "voxel" || name == "all") out.push_back(make_voxel_workload());
  if (name == "matmul" || name == "all") out.push_back(make_matmul_workload());
  if (name == "follow" || name == "all") out.push_back(make_follow_workload());
  return out;
}

double percentile_sorted(const std::vector<double>& sorted, double p) {
  if (sorted.empty()) return 0.0;
  const double idx = (p / 100.0) * static_cast<double>(sorted.size() - 1);
  const size_t lo = static_cast<size_t>(std::floor(idx));
  const size_t hi = static_cast<size_t>(std::ceil(idx));
  const double frac = idx - static_cast<double>(lo);
  return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

struct CsvRow {
  std::string workload;
  std::string target;
  size_t size = 0;
  std::string unit;
  double total_ms = 0.0;
};

std::vector<CsvRow> read_csv_file(const fs::path& path) {
  std::vector<CsvRow> rows;
  std::ifstream in(path);
  if (!in.is_open()) return rows;

  std::string line;
  bool header_skipped = false;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    if (!header_skipped) {
      header_skipped = true;
      // Only §6.4 bench CSVs; other CSVs in the folder (e.g. demo_*.csv) are not ours.
      if (line.rfind("workload,target,size,", 0) != 0) return rows;
      continue;
    }
    std::stringstream ss(line);
    std::string field;
    std::vector<std::string> cols;
    while (std::getline(ss, field, ',')) {
      cols.push_back(field);
    }
    if (cols.size() < 10) continue;
    CsvRow r;
    r.workload = cols[0];
    r.target = cols[1];
    r.size = static_cast<size_t>(std::stoull(cols[2]));
    r.unit = cols[3];
    r.total_ms = std::stod(cols[9]);
    rows.push_back(r);
  }
  return rows;
}

}  // namespace

int run_benchmarks(const Config& cfg, const BenchmarkOptions& opts) {
  const auto workloads = select_workloads(opts.workload_name);
  if (workloads.empty()) {
    std::cerr << "Unknown workload: " << opts.workload_name << "\n";
    return 1;
  }

  const bool run_cpu = (opts.target_mode == "cpu" || opts.target_mode == "both");
  const bool want_gpu = (opts.target_mode == "gpu" || opts.target_mode == "both");
  const bool has_gpu = cuda_is_available();

  if (want_gpu && has_gpu) {
    init_cuda_context();  // §6.3: create CUDA context before any measurement
  } else if (want_gpu && !has_gpu) {
    std::cout << "[QUANTA] CUDA GPU not available; skipping GPU target.\n";
  }

  const int threads = cfg.effective_omp_threads();
  const std::string host = get_host_name();
  const std::string gpu_name = has_gpu ? get_gpu_name() : "none";
  const std::string commit = get_commit_hash();

  std::cout << "[QUANTA] Benchmark starting: host=" << host << " threads=" << threads
            << " gpu=\"" << gpu_name << "\" warmup=" << opts.warmup_iters
            << " iters=" << opts.measure_iters << "\n";

  for (const auto& wl : workloads) {
    fs::path out_file;
    if (opts.workload_name == "all") {
      fs::path base = opts.out_path.empty() ? fs::path("bench/results") : fs::path(opts.out_path);
      if (base.extension() == ".csv") base = base.parent_path();
      out_file = base / (wl->name() + ".csv");
    } else {
      out_file = opts.out_path.empty()
                     ? fs::path("bench/results") / (wl->name() + ".csv")
                     : fs::path(opts.out_path);
    }

    if (!out_file.parent_path().empty()) {
      fs::create_directories(out_file.parent_path());
    }

    std::ofstream csv(out_file);
    if (!csv.is_open()) {
      std::cerr << "Failed to open CSV output: " << out_file << "\n";
      return 1;
    }
    // §6.4 CSV schema
    csv << "workload,target,size,unit,threads,iter,h2d_ms,kernel_ms,d2h_ms,total_ms,host,gpu_name,commit\n";

    const auto sweep = wl->default_sweep();
    for (size_t sz_param : sweep) {
      WorkloadInput input = wl->make_input(sz_param);
      const size_t n = wl->size_units(input);

      WorkloadOutput cpu_out, gpu_out;

      // §6.3: Verify CPU and GPU outputs match before recording timings
      if (run_cpu) {
        wl->run_cpu(input, cpu_out, threads);
      }
      if (want_gpu && has_gpu) {
        wl->run_gpu(input, gpu_out);
        if (run_cpu && !wl->outputs_match(cpu_out, gpu_out)) {
          std::cerr << "[ERROR] CPU/GPU output mismatch for " << wl->name() << " size=" << n
                    << "\n";
          return 2;
        }
      }

      if (run_cpu) {
        for (int w = 0; w < opts.warmup_iters; ++w) {
          wl->run_cpu(input, cpu_out, threads);
        }
        std::vector<double> totals;
        totals.reserve(opts.measure_iters);
        for (int it = 0; it < opts.measure_iters; ++it) {
          const WorkloadResult r = wl->run_cpu(input, cpu_out, threads);
          totals.push_back(r.total_ms);
          csv << wl->name() << ",cpu," << n << "," << wl->unit_name() << "," << threads << ","
              << it << "," << std::fixed << std::setprecision(6) << r.h2d_ms << "," << r.kernel_ms
              << "," << r.d2h_ms << "," << r.total_ms << "," << host << ",\"" << gpu_name
              << "\"," << commit << "\n";
        }
        std::sort(totals.begin(), totals.end());
        std::cout << "  " << wl->name() << " [cpu] size=" << n
                  << " p50=" << std::fixed << std::setprecision(3) << percentile_sorted(totals, 50)
                  << " ms p95=" << percentile_sorted(totals, 95) << " ms\n";
      }

      if (want_gpu && has_gpu) {
        for (int w = 0; w < opts.warmup_iters; ++w) {
          wl->run_gpu(input, gpu_out);
        }
        std::vector<double> totals;
        totals.reserve(opts.measure_iters);
        for (int it = 0; it < opts.measure_iters; ++it) {
          const WorkloadResult r = wl->run_gpu(input, gpu_out);
          totals.push_back(r.total_ms);
          csv << wl->name() << ",gpu," << n << "," << wl->unit_name() << ",1," << it << ","
              << std::fixed << std::setprecision(6) << r.h2d_ms << "," << r.kernel_ms << ","
              << r.d2h_ms << "," << r.total_ms << "," << host << ",\"" << gpu_name << "\","
              << commit << "\n";
        }
        std::sort(totals.begin(), totals.end());
        std::cout << "  " << wl->name() << " [gpu] size=" << n
                  << " p50=" << std::fixed << std::setprecision(3) << percentile_sorted(totals, 50)
                  << " ms p95=" << percentile_sorted(totals, 95) << " ms\n";
      }
    }
    std::cout << "[QUANTA] Wrote " << out_file << "\n";
  }

  return 0;
}

int run_fit_command(const std::string& in_dir, const std::string& out_json) {
  fs::path dir(in_dir);
  if (!fs::exists(dir)) {
    std::cerr << "Results directory does not exist: " << in_dir << "\n";
    return 1;
  }

  // Group by (workload, target, size) -> vector<total_ms>
  std::map<std::pair<std::string, std::string>, std::map<size_t, std::vector<double>>> grouped;
  for (const auto& entry : fs::directory_iterator(dir)) {
    if (entry.path().extension() != ".csv") continue;
    const auto rows = read_csv_file(entry.path());
    for (const auto& r : rows) {
      grouped[{r.workload, r.target}][r.size].push_back(r.total_ms);
    }
  }

  if (grouped.empty()) {
    std::cerr << "No CSV rows found in " << in_dir << "\n";
    return 1;
  }

  sched::CostModel model;
  for (auto& kv : grouped) {
    const std::string& wl = kv.first.first;
    const std::string& tgt_str = kv.first.second;
    std::vector<double> sizes;
    std::vector<double> medians;
    for (auto& sz_kv : kv.second) {
      auto& vals = sz_kv.second;
      std::sort(vals.begin(), vals.end());
      sizes.push_back(static_cast<double>(sz_kv.first));
      medians.push_back(percentile_sorted(vals, 50.0));
    }
    const sched::LinearFit fit = sched::fit_alpha_beta(sizes, medians);
    model.set_fit(wl, target_from_string(tgt_str), fit);

    std::cout << "[FIT] " << wl << " (" << tgt_str << "): alpha=" << std::fixed
              << std::setprecision(4) << fit.alpha_ms << " ms, beta=" << std::scientific
              << std::setprecision(4) << fit.beta_ms_per_unit << " ms/unit, R^2=" << std::fixed
              << std::setprecision(4) << fit.r_squared
              << ", median_rel_err=" << std::setprecision(2) << fit.median_rel_error_pct << "%\n";
  }

  fs::path out_p(out_json);
  if (!out_p.parent_path().empty()) {
    fs::create_directories(out_p.parent_path());
  }
  if (!model.save_json(out_json)) {
    std::cerr << "Failed to write fits JSON: " << out_json << "\n";
    return 1;
  }
  std::cout << "[QUANTA] Saved fits to " << out_json << "\n";
  return 0;
}

int run_verify_command(const Config& cfg, const std::string& fits_json,
                       const std::string& results_dir) {
  sched::CostModel model;
  if (!model.load_json(fits_json)) {
    std::cerr << "Failed to load fits from " << fits_json << "\n";
    return 1;
  }

  sched::Scheduler sched(cfg, model);
  const auto workloads = select_workloads("all");
  const int threads = cfg.effective_omp_threads();
  const bool has_gpu = cuda_is_available();
  if (has_gpu) init_cuda_context();

  std::vector<Target> available = {Target::Cpu};
  if (has_gpu) available.push_back(Target::Gpu);

  std::cout << "[VERIFY] Checking Scheduler v1 on held-out sizes (non-power-of-two):\n";
  int total_checks = 0;
  int correct_picks = 0;

  for (const auto& wl : workloads) {
    // Held-out sizes midway between powers of two
    std::vector<size_t> held_out;
    if (wl->name() == "blur") {
      held_out = {48000, 196608, 786432, 3145728};
    } else if (wl->name() == "voxel") {
      held_out = {3072, 24576, 196608, 786432};
    } else if (wl->name() == "follow") {
      held_out = {24576, 98304, 393216, 1572864};
    } else {
      held_out = {3072, 24576, 196608, 1572864};
    }

    for (size_t sz : held_out) {
      WorkloadInput in = wl->make_input(sz);
      const size_t n = wl->size_units(in);
      const auto decision = sched.decide(wl->name(), n, available);

      WorkloadOutput out_cpu, out_gpu;
      wl->run_cpu(in, out_cpu, threads);  // warmup
      const double cpu_ms = wl->run_cpu(in, out_cpu, threads).total_ms;
      double gpu_ms = 1e9;
      if (has_gpu) {
        wl->run_gpu(in, out_gpu);  // warmup
        gpu_ms = wl->run_gpu(in, out_gpu).total_ms;
      }

      const Target actual_faster = (has_gpu && gpu_ms < cpu_ms) ? Target::Gpu : Target::Cpu;
      const bool match = (decision.chosen == actual_faster);
      if (match) ++correct_picks;
      ++total_checks;

      std::cout << "  " << wl->name() << " n=" << n
                << " -> picked=" << target_to_string(decision.chosen)
                << " (pred=" << std::fixed << std::setprecision(3) << decision.predicted_ms
                << " ms), measured cpu=" << cpu_ms << " ms";
      if (has_gpu) std::cout << ", gpu=" << gpu_ms << " ms";
      std::cout << " [" << (match ? "OK" : "DIFF") << "]\n";
    }
  }

  std::cout << "[VERIFY] " << correct_picks << "/" << total_checks
            << " held-out sizes matched actual fastest target.\n";
  (void)results_dir;
  return 0;
}

}  // namespace quanta

#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/scheduler/scheduler.hpp"
#include "quanta/workloads/blur.hpp"
#include "quanta/workloads/matmul.hpp"
#include "quanta/workloads/voxel.hpp"

#if QUANTA_HAS_CUDA
#include "quanta/cuda_utils.hpp"
#endif

namespace {

void test_workload(quanta::Workload& wl, size_t size_param, int threads) {
  auto input = wl.make_input(size_param, 123);
  auto out1 = wl.make_output(*input);
  auto out2 = wl.make_output(*input);

  auto r1 = wl.run_cpu(*input, *out1, threads);
  assert(r1.ok);
  assert(r1.total_ms >= 0.0);

  auto r2 = wl.run_cpu(*input, *out2, 1);
  assert(r2.ok);
  assert(wl.outputs_match(*out1, *out2));

#if QUANTA_HAS_CUDA
  auto out_gpu = wl.make_output(*input);
  auto rg = wl.run_gpu(*input, *out_gpu);
  assert(rg.ok);
  assert(rg.total_ms >= 0.0);
  assert(wl.outputs_match(*out1, *out_gpu));
#endif

  std::cout << "[PASS] workload " << wl.name() << " (n=" << wl.size_units(*input) << ")\n";
}

void test_cost_model_and_scheduler() {
  using namespace quanta;
  using namespace quanta::sched;

  // Synthetic CPU vs GPU crossover:
  // CPU: alpha = 0.2 ms, beta = 1e-4 ms/unit
  // GPU: alpha = 1.5 ms, beta = 1e-5 ms/unit -> crossover around n = 14,444
  std::vector<std::pair<size_t, double>> cpu_samples = {
      {1000, 0.3}, {10000, 1.2}, {100000, 10.2}, {1000000, 100.2}};
  std::vector<std::pair<size_t, double>> gpu_samples = {
      {1000, 1.51}, {10000, 1.60}, {100000, 2.50}, {1000000, 11.50}};

  auto cpu_fit = CostModel::fit_from_samples("blur", "cpu", cpu_samples);
  auto gpu_fit = CostModel::fit_from_samples("blur", "gpu", gpu_samples);
  assert(std::fabs(cpu_fit.alpha_ms - 0.2) < 1e-4);
  assert(std::fabs(gpu_fit.alpha_ms - 1.5) < 1e-4);
  assert(cpu_fit.r_squared > 0.999);
  assert(gpu_fit.r_squared > 0.999);

  CostModel model;
  model.set_fit(cpu_fit);
  model.set_fit(gpu_fit);

  const std::string tmp_json = "test_fits_tmp.json";
  assert(model.save_json(tmp_json));
  CostModel loaded;
  assert(loaded.load_json(tmp_json));
  std::filesystem::remove(tmp_json);

  Config cfg;
  cfg.frame_deadline_ms = 100.0;
  cfg.safety_margin_ms = 10.0;

  Scheduler sched(cfg, loaded);
  std::vector<Target> targets = {Target::Cpu, Target::Gpu};

  // Small n -> CPU wins
  auto d_small = sched.decide("blur", 1024, targets);
  assert(!d_small.fallback_triggered);
  assert(d_small.chosen == Target::Cpu);
  assert(d_small.decision_time_us < 100.0);

  // Large n -> GPU wins
  auto d_large = sched.decide("blur", 500000, targets);
  assert(!d_large.fallback_triggered);
  assert(d_large.chosen == Target::Gpu);

  // Huge n -> exceeds deadline (100 - 10 = 90ms) -> Robot fallback
  auto d_huge = sched.decide("blur", 100000000, targets);
  assert(d_huge.fallback_triggered);
  assert(d_huge.chosen == Target::Robot);

  // EMA update test
  double before = sched.model().predict_compute_ms("blur", Target::Cpu, 10000);
  sched.model().update_ema("blur", Target::Cpu, 10000, before + 5.0, 0.2);
  double after = sched.model().predict_compute_ms("blur", Target::Cpu, 10000);
  assert(after > before);

  std::cout << "[PASS] CostModel & Scheduler\n";
}

}  // namespace

int main() {
#if QUANTA_HAS_CUDA
  quanta::cuda::init_cuda_context();
#endif

  quanta::Config cfg;
  int threads = cfg.effective_omp_threads();

  quanta::BlurWorkload blur;
  quanta::VoxelWorkload voxel;
  quanta::MatmulWorkload matmul;

  test_workload(blur, 16384, threads);
  test_workload(voxel, 4096, threads);
  test_workload(matmul, 4096, threads);
  test_cost_model_and_scheduler();

  std::cout << "All tests passed.\n";
  return 0;
}

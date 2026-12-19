#include "quanta/config.hpp"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/executors/executor.hpp"
#include "quanta/workloads/gpu_hog.hpp"
#include "quanta/profiler/gpu_monitor.hpp"
#include "quanta/scheduler/scheduler.hpp"
#include "quanta/workload.hpp"
#include "test_check.hpp"

#include <chrono>
#include <cmath>
#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <map>
#include <tuple>
#include <memory>
#include <mutex>
#include <stdexcept>

#include "quanta/follow.h"
#include <thread>
#include <vector>

namespace {

void test_workloads_cpu_and_gpu_equivalence() {
  quanta::Config cfg;
  const int threads = cfg.effective_omp_threads();
  const bool has_gpu = quanta::cuda_is_available();
  if (has_gpu) quanta::init_cuda_context();

  // 1. Blur
  {
    auto wl = quanta::make_blur_workload();
    auto in = wl->make_input(19200);
    quanta::WorkloadOutput out_cpu, out_gpu;
    auto res_cpu = wl->run_cpu(in, out_cpu, threads);
    EXPECT_TRUE(res_cpu.total_ms >= 0.0);
    EXPECT_TRUE(out_cpu.image.size() == wl->size_units(in));
    // Determinism check
    quanta::WorkloadOutput out_cpu2;
    wl->run_cpu(in, out_cpu2, threads);
    EXPECT_TRUE(wl->outputs_match(out_cpu, out_cpu2));
    if (has_gpu) {
      auto res_gpu = wl->run_gpu(in, out_gpu);
      EXPECT_TRUE(res_gpu.gpu_available);
      EXPECT_TRUE(wl->outputs_match(out_cpu, out_gpu));
    }
  }

  // 1b. Follow (colour blob): CPU and GPU must equal the robot library's detector exactly.
  {
    auto wl = quanta::make_follow_workload();
    EXPECT_TRUE(wl->name() == "follow");
    for (size_t size : {size_t{12288}, size_t{1048576}}) {
      auto in = wl->make_input(size);
      EXPECT_TRUE(in.image.size() == static_cast<size_t>(in.width) * in.height * 3);
      EXPECT_TRUE(wl->size_units(in) == static_cast<size_t>(in.width) * in.height);
      const quanta::Blob ref = quanta::detect_color(in.image.data(), in.width, in.height, in.color);
      EXPECT_TRUE(ref.count > 50);
      quanta::WorkloadOutput out_cpu, out_gpu;
      wl->run_cpu(in, out_cpu, threads);
      EXPECT_TRUE(out_cpu.blob_count == ref.count && out_cpu.blob_sum_x == ref.sum_x &&
                  out_cpu.blob_sum_y == ref.sum_y);
      if (has_gpu) {
        auto res_gpu = wl->run_gpu(in, out_gpu);
        EXPECT_TRUE(res_gpu.gpu_available);
        EXPECT_TRUE(wl->outputs_match(out_cpu, out_gpu));
        EXPECT_TRUE(res_gpu.total_ms < 50.0);  // max_kernel_ms
      }
    }
    EXPECT_TRUE(wl->make_input(12288).width == 128 && wl->make_input(12288).height == 96);
  }

  // 2. Voxel
  {
    auto wl = quanta::make_voxel_workload();
    auto in = wl->make_input(4096);
    quanta::WorkloadOutput out_cpu, out_gpu;
    auto res_cpu = wl->run_cpu(in, out_cpu, threads);
    EXPECT_TRUE(res_cpu.total_ms >= 0.0);
    EXPECT_TRUE(!out_cpu.points.empty());
    EXPECT_TRUE(out_cpu.points.size() <= in.points.size());
    if (has_gpu) {
      auto res_gpu = wl->run_gpu(in, out_gpu);
      EXPECT_TRUE(res_gpu.gpu_available);
      EXPECT_TRUE(wl->outputs_match(out_cpu, out_gpu));
      // Dense cloud (~4 pts/voxel): regression for the old tolerance-sort comparator.
      auto big = wl->make_input(1048576);
      quanta::WorkloadOutput big_cpu, big_gpu;
      wl->run_cpu(big, big_cpu, threads);
      wl->run_gpu(big, big_gpu);
      EXPECT_TRUE(wl->outputs_match(big_cpu, big_gpu));
    }
  }

  // 2b. Voxel CPU vs a brute-force reference (no GPU needed): packed-key path on a normal cloud,
  // wide-key fallback on a sparse +-50 km cloud whose cell index does not fit the packed form.
  {
    auto wl = quanta::make_voxel_workload();
    auto reference = [](const quanta::WorkloadInput& in) {
      std::map<std::tuple<int, int, int>, std::array<double, 4>> cells;
      const float inv = 1.0f / in.voxel_size;
      for (const auto& p : in.points) {
        auto& c = cells[{static_cast<int>(std::floor(p.x * inv)),
                         static_cast<int>(std::floor(p.y * inv)),
                         static_cast<int>(std::floor(p.z * inv))}];
        c[0] += p.x, c[1] += p.y, c[2] += p.z, c[3] += 1.0;
      }
      quanta::WorkloadOutput out;
      for (const auto& kv : cells) {
        const auto& c = kv.second;
        out.points.push_back({static_cast<float>(c[0] / c[3]), static_cast<float>(c[1] / c[3]),
                              static_cast<float>(c[2] / c[3])});
      }
      return out;
    };
    quanta::WorkloadInput sparse;
    sparse.voxel_size = 0.05f;
    sparse.points = {{0.01f, 0.01f, 0.01f}, {50000.f, 50000.f, 50000.f}, {1.f, 2.f, -1.f},
                     {0.02f, 0.02f, 0.02f}, {-50000.f, -50000.f, -50000.f}};
    for (const auto& in : {wl->make_input(4096), sparse}) {
      quanta::WorkloadOutput out;
      wl->run_cpu(in, out, threads);
      EXPECT_TRUE(wl->outputs_match(out, reference(in)));
    }
  }

  // 3. Matmul
  {
    auto wl = quanta::make_matmul_workload();
    auto in = wl->make_input(4096);
    quanta::WorkloadOutput out_cpu, out_gpu;
    auto res_cpu = wl->run_cpu(in, out_cpu, threads);
    EXPECT_TRUE(res_cpu.total_ms >= 0.0);
    EXPECT_TRUE(out_cpu.mat_c.size() == wl->size_units(in));
    if (has_gpu) {
      auto res_gpu = wl->run_gpu(in, out_gpu);
      EXPECT_TRUE(res_gpu.gpu_available);
      EXPECT_TRUE(wl->outputs_match(out_cpu, out_gpu));
      // 65536 batches > gridDim.z limit (65535): regression for the batch-stride loop.
      auto big = wl->make_input(16777216);
      quanta::WorkloadOutput big_cpu, big_gpu;
      wl->run_cpu(big, big_cpu, threads);
      wl->run_gpu(big, big_gpu);
      EXPECT_TRUE(wl->outputs_match(big_cpu, big_gpu));
    }
  }
}

void test_cost_model_fit_and_json() {
  std::vector<double> sizes = {1000, 2000, 4000, 8000};
  std::vector<double> medians = {1.5, 2.5, 4.5, 8.5};  // alpha=0.5, beta=0.001
  auto fit = quanta::sched::fit_alpha_beta(sizes, medians);
  EXPECT_NEAR(fit.alpha_ms, 0.5, 1e-6);
  EXPECT_NEAR(fit.beta_ms_per_unit, 0.001, 1e-9);
  EXPECT_NEAR(fit.r_squared, 1.0, 1e-6);

  // Proportional data where OLS gives alpha < 0 and huge relative error at small n.
  std::vector<double> s2 = {1e3, 1e4, 1e5, 1e6};
  std::vector<double> m2 = {0.0012, 0.011, 0.1, 1.3};
  auto f2 = quanta::sched::fit_alpha_beta(s2, m2);
  EXPECT_TRUE(f2.alpha_ms >= 0.0);
  EXPECT_TRUE(f2.median_rel_error_pct <= 15.0);

  quanta::sched::CostModel model;
  model.set_fit("blur", quanta::Target::Cpu, fit);
  const auto tmp = std::filesystem::temp_directory_path() / "quanta_test_fits.json";
  EXPECT_TRUE(model.save_json(tmp.string()));

  quanta::sched::CostModel loaded;
  EXPECT_TRUE(loaded.load_json(tmp.string()));
  EXPECT_TRUE(loaded.has_fit("blur", quanta::Target::Cpu));
  const auto* lf = loaded.get_fit("blur", quanta::Target::Cpu);
  EXPECT_TRUE(lf != nullptr);
  if (lf) {
    EXPECT_NEAR(lf->alpha_ms, 0.5, 1e-5);
    EXPECT_NEAR(lf->beta_ms_per_unit, 0.001, 1e-8);
  }
  std::filesystem::remove(tmp);
}

void test_cost_model_online_scale() {
  quanta::sched::CostModel m;
  m.set_fit("blur", quanta::Target::Gpu, quanta::sched::LinearFit{1.0, 0.001, 1.0, 0.0, 5});
  EXPECT_NEAR(m.scale("blur", quanta::Target::Gpu), 1.0, 1e-12);
  const double base = m.predict_latency_ms("blur", quanta::Target::Gpu, 1000);  // 2.0
  EXPECT_NEAR(base, 2.0, 1e-9);
  m.observe("blur", quanta::Target::Gpu, 1000, 4.0, 0.2);  // ratio 2; EMA of log(ratio)
  EXPECT_NEAR(m.scale("blur", quanta::Target::Gpu), std::pow(2.0, 0.2), 1e-9);
  EXPECT_NEAR(m.predict_latency_ms("blur", quanta::Target::Gpu, 1000), 2.0 * std::pow(2.0, 0.2),
              1e-9);
  for (int i = 0; i < 100; ++i) m.observe("blur", quanta::Target::Gpu, 1000, 4.0, 0.2);
  EXPECT_NEAR(m.scale("blur", quanta::Target::Gpu), 2.0, 1e-3);
  // Outlier ratio clamped to [0.01, 100]
  quanta::sched::CostModel m2;
  m2.set_fit("blur", quanta::Target::Cpu, quanta::sched::LinearFit{1.0, 0.0, 1.0, 0.0, 5});
  m2.observe("blur", quanta::Target::Cpu, 1, 1000.0, 0.2);
  EXPECT_NEAR(m2.scale("blur", quanta::Target::Cpu), std::pow(100.0, 0.2), 1e-9);
  m2.observe("blur", quanta::Target::Cpu, 1, 0.0, 1.0);  // measured 0
  EXPECT_NEAR(m2.scale("blur", quanta::Target::Cpu), 0.01, 1e-9);
  // Symmetric: 10x up then back down recovers as fast as it rose.
  quanta::sched::CostModel m4;
  m4.set_fit("voxel", quanta::Target::Gpu, quanta::sched::LinearFit{1.0, 0.0, 1.0, 0.0, 5});
  for (int i = 0; i < 4; ++i) m4.observe("voxel", quanta::Target::Gpu, 1, 10.0, 0.2);
  const double up = m4.scale("voxel", quanta::Target::Gpu);
  for (int i = 0; i < 4; ++i) m4.observe("voxel", quanta::Target::Gpu, 1, 1.0, 0.2);
  EXPECT_NEAR(std::log(m4.scale("voxel", quanta::Target::Gpu)), std::log(up) * std::pow(0.8, 4),
              1e-9);
  // Base prediction 0 -> observe is a no-op, no NaN
  quanta::sched::CostModel m3;
  m3.set_fit("voxel", quanta::Target::Cpu, quanta::sched::LinearFit{0.0, 0.0, 1.0, 0.0, 5});
  m3.observe("voxel", quanta::Target::Cpu, 10, 5.0, 0.2);
  EXPECT_NEAR(m3.scale("voxel", quanta::Target::Cpu), 1.0, 1e-12);
  // Unknown fit -> no-op
  m3.observe("matmul", quanta::Target::Gpu, 10, 5.0, 0.2);
  EXPECT_NEAR(m3.scale("matmul", quanta::Target::Gpu), 1.0, 1e-12);
}

struct ThrowingWorkload : quanta::Workload {
  std::string name() const override { return "boom"; }
  std::string unit_name() const override { return "unit"; }
  size_t size_units(const quanta::WorkloadInput&) const override { return 1; }
  quanta::WorkloadResult run_cpu(const quanta::WorkloadInput&, quanta::WorkloadOutput&,
                                 int) override {
    throw std::runtime_error("boom");
  }
  quanta::WorkloadResult run_gpu(const quanta::WorkloadInput&, quanta::WorkloadOutput&) override {
    throw std::runtime_error("boom");
  }
  bool outputs_match(const quanta::WorkloadOutput&, const quanta::WorkloadOutput&) const override {
    return true;
  }
  quanta::WorkloadInput make_input(size_t) const override { return {}; }
  std::vector<size_t> default_sweep() const override { return {}; }
};

// Holds the CPU executor busy so queued_ms() can be checked without racing the worker.
struct SleepWorkload : ThrowingWorkload {
  std::string name() const override { return "sleep"; }
  quanta::WorkloadResult run_cpu(const quanta::WorkloadInput&, quanta::WorkloadOutput&,
                                 int) override {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    return {};
  }
};

void test_executor() {
  using quanta::exec::TaskResult;
  using quanta::exec::TaskStatus;
  // 1) FIFO + observe + drain
  quanta::Config cfg;
  quanta::sched::CostModel model;
  model.set_fit("matmul", quanta::Target::Cpu, quanta::sched::LinearFit{0.001, 1e-9, 1, 0, 5});
  auto wl = quanta::make_matmul_workload();
  auto in = std::make_shared<const quanta::WorkloadInput>(wl->make_input(65536));
  std::vector<uint64_t> order;
  std::mutex mu;
  SleepWorkload sleeper;
  {
    quanta::exec::Executor ex(quanta::Target::Cpu, model, cfg);
    ex.submit({100, &sleeper, in, 1, 1000.0, {}});
    for (uint64_t i = 0; i < 5; ++i)
      ex.submit({i, wl.get(), in, 65536, 1.0, [&](const TaskResult& r) {
                   std::lock_guard<std::mutex> g(mu);
                   EXPECT_TRUE(r.status == TaskStatus::Ok);
                   order.push_back(r.id);
                 }});
    EXPECT_TRUE(ex.queued_ms() > 900.0);  // sleeper still running
    ex.drain();
    EXPECT_NEAR(ex.queued_ms(), 0.0, 1e-12);
  }
  EXPECT_TRUE((order == std::vector<uint64_t>{0, 1, 2, 3, 4}));
  EXPECT_TRUE(model.scale("matmul", quanta::Target::Cpu) != 1.0);
  // 2) throwing task reports Error, next task still runs
  ThrowingWorkload boom;
  int errors = 0, oks = 0;
  {
    quanta::exec::Executor ex(quanta::Target::Cpu, model, cfg);
    ex.submit({10, &boom, in, 1, 1.0, [&](const TaskResult& r) {
                 if (r.status == TaskStatus::Error && r.error == "boom") ++errors;
               }});
    ex.submit({11, wl.get(), in, 65536, 1.0, [&](const TaskResult& r) {
                 if (r.status == TaskStatus::Ok) ++oks;
               }});
  }  // 3) destructor with queued work drains, no hang
  EXPECT_TRUE(errors == 1 && oks == 1);
  // 4) running task past its prediction: waiting work is scaled by the observed slowdown
  {
    quanta::exec::Executor ex(quanta::Target::Cpu, model, cfg);
    ex.submit({20, &sleeper, in, 1, 1.0, {}});  // predicted 1 ms, really sleeps 50 ms
    ex.submit({21, wl.get(), in, 65536, 2.0, {}});
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_TRUE(ex.queued_ms() > 2.0 * 15.0);  // slowdown >= ~20x observed so far
    EXPECT_TRUE(ex.overrun_ms() > 15.0);        // >= ~19 ms past its 1 ms prediction
  }
  {
    quanta::exec::Executor ex(quanta::Target::Cpu, model, cfg);
    EXPECT_NEAR(ex.overrun_ms(), 0.0, 1e-12);  // idle
  }
}

void test_scheduler_v1_crossover_and_deadline() {
  quanta::Config cfg;
  cfg.frame_deadline_ms = 100.0;
  cfg.safety_margin_ms = 10.0;

  quanta::sched::CostModel model;
  // CPU: low fixed overhead (0.1 ms), higher slope (0.01 ms/unit)
  model.set_fit("blur", quanta::Target::Cpu, quanta::sched::LinearFit{0.1, 0.01, 1.0, 0.0, 5});
  // GPU: higher fixed overhead (2.0 ms), lower slope (0.001 ms/unit)
  model.set_fit("blur", quanta::Target::Gpu, quanta::sched::LinearFit{2.0, 0.001, 1.0, 0.0, 5});

  quanta::sched::Scheduler sched(cfg, model);
  const std::vector<quanta::Target> avail = {quanta::Target::Cpu, quanta::Target::Gpu};

  // Small input (n=50): CPU=0.6 ms, GPU=2.05 ms -> CPU wins
  auto d_small = sched.decide("blur", 50, avail);
  EXPECT_TRUE(d_small.chosen == quanta::Target::Cpu);

  // Large input (n=2000): CPU=20.1 ms, GPU=4.0 ms -> GPU wins
  auto d_large = sched.decide("blur", 2000, avail);
  EXPECT_TRUE(d_large.chosen == quanta::Target::Gpu);

  // Huge input (n=200000): CPU=2000.1 ms, GPU=202.0 ms -> both exceed deadline -> Fallback
  auto d_huge = sched.decide("blur", 200000, avail);
  EXPECT_TRUE(d_huge.chosen == quanta::Target::Fallback);

  // Queue term moves the decision: GPU faster in compute but 30 ms queued.
  auto d_q = sched.decide("blur", 2000, avail, [](quanta::Target t) {
    return t == quanta::Target::Gpu ? 30.0 : 0.0;
  });
  EXPECT_TRUE(d_q.chosen == quanta::Target::Cpu);  // CPU 20.1 ms vs GPU 4.0 + 30 ms

  // gpu_load_cap: a target over the cap only gets work that cannot meet the deadline elsewhere.
  auto load = [](quanta::Target t) { return t == quanta::Target::Gpu ? 0.95 : -1.0; };
  auto d_cap = sched.decide("blur", 2000, avail, {}, load);  // GPU 4.0 ms but over cap
  EXPECT_TRUE(d_cap.chosen == quanta::Target::Cpu);
  EXPECT_TRUE(d_cap.candidates.size() == 2 && d_cap.candidates[1].overloaded &&
              !d_cap.candidates[0].overloaded);
  auto d_cap2 = sched.decide("blur", 9000, avail, {}, load);  // CPU 90.1 + 10 misses
  EXPECT_TRUE(d_cap2.chosen == quanta::Target::Gpu);
  auto d_ok = sched.decide("blur", 2000, avail, {}, [](quanta::Target) { return 0.5; });
  EXPECT_TRUE(d_ok.chosen == quanta::Target::Gpu);  // under the cap: normal rule

  // A running task far past its prediction (> safety_margin_ms) marks its target overloaded
  // before load sampling or the scale can notice.
  auto overrun = [](double gpu_ms) {
    return [gpu_ms](quanta::Target t) { return t == quanta::Target::Gpu ? gpu_ms : 0.0; };
  };
  auto d_stall = sched.decide("blur", 2000, avail, {}, {}, overrun(12.0));
  EXPECT_TRUE(d_stall.chosen == quanta::Target::Cpu && d_stall.candidates[1].overloaded);
  auto d_small_overrun = sched.decide("blur", 2000, avail, {}, {}, overrun(5.0));
  EXPECT_TRUE(d_small_overrun.chosen == quanta::Target::Gpu);  // within the margin: ignored
}

quanta::sched::PlacementDecision mk(quanta::Target chosen, double cpu_ms, double gpu_ms,
                                    bool cpu_ok, bool gpu_ok) {
  quanta::sched::PlacementDecision d;
  d.chosen = chosen;
  quanta::sched::TargetEstimate c, g;
  c.target = quanta::Target::Cpu;
  c.t_total_ms = cpu_ms;
  c.meets_deadline = cpu_ok;
  g.target = quanta::Target::Gpu;
  g.t_total_ms = gpu_ms;
  g.meets_deadline = gpu_ok;
  d.candidates = {c, g};
  return d;
}

void test_hysteresis() {
  using quanta::Target;
  quanta::Config cfg;
  quanta::sched::Hysteresis h(cfg);
  EXPECT_TRUE(h.apply("w", mk(Target::Gpu, 10, 5, true, true)) == Target::Gpu);  // first adopted
  for (int i = 0; i < 4; ++i)  // 20% win, frames 1-4
    EXPECT_TRUE(h.apply("w", mk(Target::Cpu, 4, 5, true, true)) == Target::Gpu);
  EXPECT_TRUE(h.apply("w", mk(Target::Cpu, 4, 5, true, true)) == Target::Cpu);  // 5th -> switch
  for (int i = 0; i < 10; ++i)  // 10% win never switches
    EXPECT_TRUE(h.apply("w", mk(Target::Gpu, 10, 9, true, true)) == Target::Cpu);
  for (int i = 0; i < 4; ++i) h.apply("w", mk(Target::Gpu, 10, 5, true, true));
  h.apply("w", mk(Target::Cpu, 10, 9.5, true, true));                            // breaks streak
  EXPECT_TRUE(h.apply("w", mk(Target::Gpu, 10, 5, true, true)) == Target::Cpu);  // streak = 1
  // Current target misses the deadline -> switch immediately.
  EXPECT_TRUE(h.apply("w", mk(Target::Gpu, 200, 5, false, true)) == Target::Gpu);
  EXPECT_TRUE(h.apply("w", mk(Target::Fallback, 200, 200, false, false)) == Target::Fallback);
  quanta::sched::PlacementDecision only_cpu = mk(Target::Cpu, 4, 0, true, false);
  only_cpu.candidates.pop_back();  // GPU absent from candidates
  quanta::sched::Hysteresis h2(cfg);
  h2.apply("x", mk(Target::Gpu, 10, 5, true, true));
  EXPECT_TRUE(h2.apply("x", only_cpu) == Target::Cpu);  // current vanished -> immediate
  quanta::sched::Hysteresis h3(cfg);
  h3.apply("y", mk(Target::Gpu, 10, 5, true, true));
  auto capped = mk(Target::Cpu, 10, 9, true, true);  // CPU does not win by 15%...
  capped.candidates[1].overloaded = true;             // ...but the GPU is over its load cap
  EXPECT_TRUE(h3.apply("y", capped) == Target::Cpu);  // -> immediate
}

void test_gpu_monitor() {
  quanta::GpuLoadMonitor mon;
  if (!quanta::cuda_is_available()) {
    EXPECT_TRUE(mon.load() < 0.0);  // unknown without a GPU
    return;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  const double idle = mon.load();
  EXPECT_TRUE(idle >= 0.0 && idle <= 1.0);
  EXPECT_TRUE(quanta::start_gpu_hog(8.0));
  double busy = 0.0;
  for (int i = 0; i < 40 && busy <= 0.85; ++i) {  // NVML averages over up to ~1 s
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    busy = mon.load();
  }
  quanta::stop_gpu_hog();
  std::cout << "[INFO] GPU load (NVML): idle " << idle << ", with hog " << busy << "\n";
  EXPECT_TRUE(busy > 0.85);
}

void test_gpu_hog() {
  if (!quanta::cuda_is_available()) {
    EXPECT_TRUE(!quanta::start_gpu_hog(8.0));  // CPU-only: refuses, starts nothing
    return;
  }
  auto wl = quanta::make_blur_workload();
  auto in = wl->make_input(1048576);
  quanta::WorkloadOutput o;
  for (int i = 0; i < 5; ++i) wl->run_gpu(in, o);  // warm
  auto t = [&] {
    auto a = std::chrono::steady_clock::now();
    wl->run_gpu(in, o);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a)
        .count();
  };
  auto median_ms = [&] {
    std::vector<double> v;
    for (int i = 0; i < 11; ++i) v.push_back(t());
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
  };
  const double idle = median_ms();
  EXPECT_TRUE(!quanta::start_gpu_hog(20.0));  // > 10 ms refused
  EXPECT_TRUE(quanta::start_gpu_hog(8.0));    // returns once the hog is running
  EXPECT_TRUE(!quanta::start_gpu_hog(8.0));   // already running
  const double busy = median_ms();
  quanta::stop_gpu_hog();
  const double kmax = quanta::gpu_hog_max_kernel_ms();
  std::cout << "[INFO] longest hog kernel " << kmax << " ms\n";
  EXPECT_TRUE(kmax > 7.0 && kmax <= 10.0);  // ~8 ms, far below max_kernel_ms (50)
  quanta::stop_gpu_hog();  // idempotent
  std::cout << "[INFO] blur 1M px run_gpu median: idle " << idle << " ms, with hog " << busy
            << " ms\n";
  EXPECT_TRUE(busy > idle + 1.0);  // contention is visible
}

}  // namespace

int main() {
  test_workloads_cpu_and_gpu_equivalence();
  test_cost_model_fit_and_json();
  test_cost_model_online_scale();
  test_executor();
  test_scheduler_v1_crossover_and_deadline();
  test_hysteresis();
  test_gpu_hog();
  test_gpu_monitor();
  run_dashboard_tests();
  run_robot_service_tests();

  if (g_failures == 0) {
    std::cout << "[PASS] All QUANTA tests passed.\n";
    return 0;
  }
  std::cerr << "[FAIL] " << g_failures << " test assertion(s) failed.\n";
  return 1;
}

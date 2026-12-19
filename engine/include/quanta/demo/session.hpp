#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/executors/executor.hpp"
#include "quanta/profiler/gpu_monitor.hpp"
#include "quanta/scheduler/scheduler.hpp"
#include "quanta/telemetry/telemetry.hpp"
#include "quanta/workload.hpp"

namespace quanta {

/// One task (or fallback / probe) of a demo run, as written to the demo CSV.
struct DemoRow {
  int64_t frame = 0;
  std::string workload;
  size_t size = 0;
  Target target = Target::Cpu;
  bool hog = false;
  double t_submit_ms = 0.0, queue_wait_ms = 0.0, exec_ms = 0.0, latency_ms = 0.0;
  double predicted_ms = 0.0, decision_us = 0.0, scale = 1.0, gpu_load = -1.0;
  std::string status;  // ok | probe | fallback | error: <msg>
};

struct DemoSummary {
  int64_t tasks = 0, misses = 0, fallbacks = 0, errors = 0;
  double latency_p50_ms = 0.0, latency_p95_ms = 0.0, latency_p99_ms = 0.0;
  double decision_us_p50 = 0.0, decision_us_p99 = 0.0;
  double hog_max_kernel_ms = 0.0;
};

/// Latest decision for one workload stream: all candidates, the scheduler's raw pick and the
/// target actually used (after hysteresis, or forced by the gpu policy).
struct PlacementSnapshot {
  std::string workload;
  size_t size = 0;
  sched::PlacementDecision decision;
  Target scheduler_pick = Target::Fallback;
  Target chosen = Target::Fallback;
};

struct WorkloadInfo {
  std::string name;
  size_t size = 0;
  std::string unit;
};

/// One run of the GPU contention demo (Phase 2): blur/voxel/matmul streams, CPU and GPU
/// executors, scheduler + hysteresis, shadow probes and an optional GPU hog. The caller paces
/// frames (step) and drives the hog; `demo` does it on a timer, `live` on commands.
class DemoSession {
 public:
  /// policy: "quanta" | "gpu". `telemetry` may be null. The model's fits must be loaded.
  DemoSession(const Config& cfg, sched::CostModel& model, std::string policy, bool has_gpu,
              GpuLoadMonitor& gpu_monitor, TelemetryAggregator* telemetry,
              int probe_every_frames = 5, double hog_kernel_ms = 8.0);
  ~DemoSession();  // finish()
  DemoSession(const DemoSession&) = delete;
  DemoSession& operator=(const DemoSession&) = delete;

  /// Decides and submits one frame of every stream (probes after the frame's real tasks).
  void step(int64_t frame);
  /// Starts/stops the GPU hog. Returns false if it cannot (no GPU, start failed).
  bool set_hog(bool on);
  bool hog() const { return hog_on_; }
  /// Stops the hog and waits for all queued work. Idempotent.
  void finish();

  /// Totals over real tasks (probes excluded). Complete only after finish().
  DemoSummary summary() const;
  /// Copy of all rows sorted by (frame, workload, status).
  std::vector<DemoRow> rows() const;
  /// Thread-safe; one entry per stream once it has been stepped.
  std::vector<PlacementSnapshot> latest_placements() const;
  /// Queued work on a target in ms (T_queue,d); 0 for a target this session lacks.
  double queued_ms(Target t) const;
  const std::vector<Target>& targets() const { return targets_; }
  const std::string& policy() const { return policy_; }
  std::vector<std::string> workloads() const;
  std::vector<WorkloadInfo> workloads_info() const;
  /// Names and units of the demo streams without building inputs (size = 0).
  static std::vector<WorkloadInfo> stream_names();
  const sched::CostModel& model() const { return model_; }

 private:
  struct Stream {
    std::unique_ptr<Workload> workload;
    std::shared_ptr<const WorkloadInput> input;
    size_t size_units = 0;
  };
  exec::Executor& executor_for(Target t) const;
  void submit(Stream& st, const sched::PlacementDecision& d, const DemoRow& base, Target t,
              bool probe);
  void record(DemoRow row);

  const Config& cfg_;
  sched::CostModel& model_;
  const std::string policy_;
  const bool has_gpu_;
  GpuLoadMonitor& gpu_monitor_;
  TelemetryAggregator* telemetry_;
  const int probe_every_frames_;
  const double hog_kernel_ms_;

  std::vector<Stream> streams_;
  std::vector<Target> targets_;
  sched::Scheduler scheduler_;
  sched::Hysteresis hysteresis_;
  uint64_t next_id_ = 0;
  std::atomic<bool> hog_on_{false};  // read by step() while live commands set it
  bool finished_ = false;
  double hog_max_kernel_ms_ = 0.0;
  exec::Clock::time_point t0_;

  mutable std::mutex mu_;  // rows_ and placements_
  std::vector<DemoRow> rows_;
  std::vector<PlacementSnapshot> placements_;

  // Declared last: destroyed first, draining tasks whose callbacks use the members above.
  std::unique_ptr<exec::Executor> cpu_ex_;
  std::unique_ptr<exec::Executor> gpu_ex_;
};

}  // namespace quanta

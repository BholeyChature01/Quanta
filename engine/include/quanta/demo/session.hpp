#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/executors/executor.hpp"
#include "quanta/profiler/gpu_monitor.hpp"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/scheduler/scheduler.hpp"
#include "quanta/telemetry/telemetry.hpp"
#include "quanta/workload.hpp"

namespace quanta {

struct DemoRow {
  int64_t frame = 0;
  std::string workload;
  size_t size = 0;
  Target target = Target::Cpu;
  bool hog = false;
  double t_submit_ms = 0.0, queue_wait_ms = 0.0, exec_ms = 0.0, latency_ms = 0.0;
  double predicted_ms = 0.0, decision_us = 0.0, scale = 1.0, gpu_load = -1.0;
  std::string status;
};

struct DemoSummary {
  int64_t tasks = 0, misses = 0, fallbacks = 0, errors = 0;
  double latency_p50_ms = 0.0, latency_p95_ms = 0.0, latency_p99_ms = 0.0;
  double decision_us_p50 = 0.0, decision_us_p99 = 0.0;
  double hog_max_kernel_ms = 0.0;
};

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

class DemoSession {
 public:
  DemoSession(const Config& cfg, sched::CostModel& model, std::string policy, bool has_gpu,
              GpuLoadMonitor& gpu_monitor, TelemetryAggregator* telemetry,
              int probe_every_frames = 5, double hog_kernel_ms = 8.0);
  ~DemoSession();
  DemoSession(const DemoSession&) = delete;
  DemoSession& operator=(const DemoSession&) = delete;

  void step(int64_t frame);
  bool set_hog(bool on);
  bool hog() const { return hog_on_; }
  void finish();

  DemoSummary summary() const;
  std::vector<DemoRow> rows() const;
  std::vector<PlacementSnapshot> latest_placements() const;
  double queued_ms(Target t) const;
  const std::vector<Target>& targets() const { return targets_; }
  const std::string& policy() const { return policy_; }
  std::vector<std::string> workloads() const;
  std::vector<WorkloadInfo> workloads_info() const;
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
  std::atomic<bool> hog_on_{false};
  bool finished_ = false;
  double hog_max_kernel_ms_ = 0.0;
  exec::Clock::time_point t0_;

  mutable std::mutex mu_;
  std::vector<DemoRow> rows_;
  std::vector<PlacementSnapshot> placements_;

  std::unique_ptr<exec::Executor> cpu_ex_;
  std::unique_ptr<exec::Executor> gpu_ex_;
};

}

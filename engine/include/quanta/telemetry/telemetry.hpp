#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "quanta/workload.hpp"

namespace quanta {

/// One finished task (or fallback decision) as seen by telemetry.
struct TaskSample {
  std::string workload;
  Target target = Target::Cpu;
  double latency_ms = 0.0;    // submit -> finish
  double predicted_ms = 0.0;  // scheduler's T_d for the target it ran on
  bool missed = false;
  bool probe = false;
  bool fallback = false;
  bool error = false;
};

/// Collects samples from executor threads; the telemetry thread swaps the window out each tick.
/// add() holds the mutex only to append (§6.8: telemetry must not block executors).
class TelemetryAggregator {
 public:
  void add(TaskSample s);
  std::vector<TaskSample> swap();

 private:
  std::mutex mu_;
  std::vector<TaskSample> window_;
};

/// Per (workload, target) summary of one window. Latency stats cover real tasks only (probes,
/// fallbacks and errors are counted but excluded); percentiles are nearest-rank.
struct GroupStats {
  std::string workload;
  Target target = Target::Cpu;
  int64_t count = 0, misses = 0, fallbacks = 0, errors = 0, probes = 0;
  double p50_ms = 0.0, p95_ms = 0.0, max_ms = 0.0, predicted_mean_ms = 0.0;
};

std::vector<GroupStats> summarise(const std::vector<TaskSample>& window);

/// Nearest-rank percentile of an unsorted vector (0 if empty); same rule as the demo summary.
double percentile(std::vector<double> v, double p);

}  // namespace quanta

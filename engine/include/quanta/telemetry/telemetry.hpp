#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "quanta/workload.hpp"

namespace quanta {

struct TaskSample {
  std::string workload;
  Target target = Target::Cpu;
  double latency_ms = 0.0;
  double predicted_ms = 0.0;
  bool missed = false;
  bool probe = false;
  bool fallback = false;
  bool error = false;
};

class TelemetryAggregator {
 public:
  void add(TaskSample s);
  std::vector<TaskSample> swap();

 private:
  std::mutex mu_;
  std::vector<TaskSample> window_;
};

struct GroupStats {
  std::string workload;
  Target target = Target::Cpu;
  int64_t count = 0, misses = 0, fallbacks = 0, errors = 0, probes = 0;
  double p50_ms = 0.0, p95_ms = 0.0, max_ms = 0.0, predicted_mean_ms = 0.0;
};

std::vector<GroupStats> summarise(const std::vector<TaskSample>& window);

double percentile(std::vector<double> v, double p);

}

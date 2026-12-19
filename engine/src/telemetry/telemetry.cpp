#include "quanta/telemetry/telemetry.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace quanta {

void TelemetryAggregator::add(TaskSample s) {
  std::lock_guard<std::mutex> lock(mu_);
  window_.push_back(std::move(s));
}

std::vector<TaskSample> TelemetryAggregator::swap() {
  std::vector<TaskSample> out;
  std::lock_guard<std::mutex> lock(mu_);
  out.swap(window_);
  return out;
}

double percentile(std::vector<double> v, double p) {
  if (v.empty()) return 0.0;
  std::sort(v.begin(), v.end());
  return v[static_cast<size_t>(p / 100.0 * static_cast<double>(v.size() - 1))];
}

std::vector<GroupStats> summarise(const std::vector<TaskSample>& window) {
  struct Acc {
    GroupStats g;
    std::vector<double> lat;
    double pred_sum = 0.0;
  };
  std::map<std::pair<std::string, Target>, Acc> groups;
  for (const TaskSample& s : window) {
    Acc& a = groups[{s.workload, s.target}];
    a.g.workload = s.workload;
    a.g.target = s.target;
    if (s.fallback) ++a.g.fallbacks;
    else if (s.error) ++a.g.errors;
    else if (s.probe) ++a.g.probes;
    else {
      ++a.g.count;
      a.g.misses += s.missed;
      a.lat.push_back(s.latency_ms);
      a.pred_sum += s.predicted_ms;
    }
  }
  std::vector<GroupStats> out;
  for (auto& kv : groups) {
    Acc& a = kv.second;
    if (!a.lat.empty()) {
      a.g.p50_ms = percentile(a.lat, 50);
      a.g.p95_ms = percentile(a.lat, 95);
      a.g.max_ms = *std::max_element(a.lat.begin(), a.lat.end());
      a.g.predicted_mean_ms = a.pred_sum / static_cast<double>(a.lat.size());
    }
    out.push_back(a.g);
  }
  return out;
}

}  // namespace quanta

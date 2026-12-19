#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/workload.hpp"

namespace quanta {
namespace sched {

struct TargetEstimate {
  Target target = Target::Cpu;
  double t_send_ms = 0.0;
  double t_queue_ms = 0.0;
  double t_compute_ms = 0.0;
  double t_return_ms = 0.0;
  double t_total_ms = 0.0;
  bool meets_deadline = false;
  bool overloaded = false;
};

struct PlacementDecision {
  Target chosen = Target::Fallback;
  double predicted_ms = 0.0;
  double deadline_ms = 0.0;
  std::vector<TargetEstimate> candidates;
};

class Scheduler {
 public:
  Scheduler(const Config& cfg, const CostModel& model);

  PlacementDecision decide(const std::string& workload, size_t size_units,
                           const std::vector<Target>& available_targets,
                           const std::function<double(Target)>& queue_ms = {},
                           const std::function<double(Target)>& load = {},
                           const std::function<double(Target)>& overrun_ms = {},
                           const std::function<double(Target)>& send_ms = {},
                           const std::function<double(Target)>& return_ms = {}) const;

 private:
  const Config& cfg_;
  const CostModel& model_;
};

class Hysteresis {
 public:
  explicit Hysteresis(const Config& cfg) : cfg_(cfg) {}
  Target apply(const std::string& workload, const PlacementDecision& d);
  void reset() { states_.clear(); }

 private:
  struct State {
    bool has_current = false;
    Target current = Target::Fallback;
    Target challenger = Target::Fallback;
    int streak = 0;
  };
  const Config& cfg_;
  std::map<std::string, State> states_;
};

}
}

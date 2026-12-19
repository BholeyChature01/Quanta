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
  // GPU above gpu_load_cap, or the target's running task is > safety_margin_ms past its
  // prediction: used only if nothing else meets the deadline.
  bool overloaded = false;
};

struct PlacementDecision {
  Target chosen = Target::Fallback;
  double predicted_ms = 0.0;
  double deadline_ms = 0.0;
  std::vector<TargetEstimate> candidates;
};

/// Picks the available target with lowest predicted T_d (network + queue wait + scaled compute)
/// that satisfies T_d + safety_margin_ms <= frame_deadline_ms (§5). An overloaded target (GPU
/// load above gpu_load_cap, or running task overrun > safety_margin_ms) only receives work that
/// cannot meet its deadline anywhere else.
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

/// Filters scheduler decisions per workload stream: stay on the current target unless a
/// challenger wins by >= hysteresis_gain for hysteresis_frames consecutive decisions.
/// Switches immediately when the current target is gone, overloaded, or predicted to miss the
/// deadline.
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

}  // namespace sched
}  // namespace quanta

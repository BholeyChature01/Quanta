#include "quanta/scheduler/scheduler.hpp"

#include <limits>

namespace quanta {
namespace sched {

Scheduler::Scheduler(const Config& cfg, const CostModel& model) : cfg_(cfg), model_(model) {}

PlacementDecision Scheduler::decide(const std::string& workload, size_t size_units,
                                    const std::vector<Target>& available_targets,
                                    const std::function<double(Target)>& queue_ms,
                                    const std::function<double(Target)>& load,
                                    const std::function<double(Target)>& overrun_ms,
                                    const std::function<double(Target)>& send_ms,
                                    const std::function<double(Target)>& return_ms) const {
  PlacementDecision decision;
  decision.deadline_ms = cfg_.frame_deadline_ms;

  // Best target not overloaded, and best overloaded one (used only if the first does not exist).
  double best_ms = std::numeric_limits<double>::infinity();
  Target best_target = Target::Fallback;
  double capped_ms = std::numeric_limits<double>::infinity();
  Target capped_target = Target::Fallback;

  for (Target t : available_targets) {
    if (!model_.has_fit(workload, t)) {
      continue;
    }
    TargetEstimate est;
    est.target = t;
    est.t_send_ms = send_ms ? send_ms(t) : 0.0;  // 0 when the task runs where its data is
    est.t_queue_ms = queue_ms ? queue_ms(t) : 0.0;
    est.t_return_ms = return_ms ? return_ms(t) : 0.0;
    est.t_compute_ms = model_.predict_latency_ms(workload, t, size_units, 0.0, 0.0, 0.0);
    est.t_total_ms = est.t_send_ms + est.t_queue_ms + est.t_compute_ms + est.t_return_ms;
    est.meets_deadline = (est.t_total_ms + cfg_.safety_margin_ms <= cfg_.frame_deadline_ms);
    // Load < 0 = unknown. The overrun reacts within one task; load sampling lags ~100 ms.
    est.overloaded = (t == Target::Gpu && load && load(t) > cfg_.gpu_load_cap) ||
                     (overrun_ms && overrun_ms(t) > cfg_.safety_margin_ms);

    decision.candidates.push_back(est);

    if (!est.meets_deadline) continue;
    if (!est.overloaded && est.t_total_ms < best_ms) {
      best_ms = est.t_total_ms;
      best_target = t;
    } else if (est.overloaded && est.t_total_ms < capped_ms) {
      capped_ms = est.t_total_ms;
      capped_target = t;
    }
  }
  if (best_target == Target::Fallback) {
    best_target = capped_target;
    best_ms = capped_ms;
  }

  decision.chosen = best_target;
  decision.predicted_ms = (best_target == Target::Fallback) ? 0.0 : best_ms;
  return decision;
}

Target Hysteresis::apply(const std::string& workload, const PlacementDecision& d) {
  State& s = states_[workload];
  auto switch_to = [&s](Target t) {
    s.has_current = true;
    s.current = t;
    s.streak = 0;
    return t;
  };
  if (d.chosen == Target::Fallback) return switch_to(Target::Fallback);

  const TargetEstimate* cur = nullptr;
  const TargetEstimate* chosen = nullptr;
  for (const auto& c : d.candidates) {
    if (c.target == s.current) cur = &c;
    if (c.target == d.chosen) chosen = &c;
  }
  if (!s.has_current || s.current == Target::Fallback || !cur || !cur->meets_deadline ||
      cur->overloaded || !chosen)
    return switch_to(d.chosen);
  if (d.chosen == s.current) {
    s.streak = 0;
    return s.current;
  }

  const bool wins = chosen->t_total_ms <= (1.0 - cfg_.hysteresis_gain) * cur->t_total_ms;
  if (!wins) {
    s.streak = 0;
  } else if (s.streak > 0 && s.challenger == d.chosen) {
    ++s.streak;
  } else {
    s.challenger = d.chosen;
    s.streak = 1;
  }
  if (s.streak >= cfg_.hysteresis_frames) return switch_to(d.chosen);
  return s.current;
}

}  // namespace sched
}  // namespace quanta

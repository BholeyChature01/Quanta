#pragma once

#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "quanta/workload.hpp"

namespace quanta {
namespace sched {

/// Fitted linear cost parameters for a (workload, target) pair (§5):
/// compute_ms(n) = alpha_ms + beta_ms_per_unit * n
struct LinearFit {
  double alpha_ms = 0.0;
  double beta_ms_per_unit = 0.0;
  double r_squared = 0.0;
  double median_rel_error_pct = 0.0;
  size_t sample_count = 0;

  double predict_ms(size_t n) const {
    const double val = alpha_ms + beta_ms_per_unit * static_cast<double>(n);
    return val > 0.0 ? val : 0.0;
  }
};

/// Fits alpha and beta minimising absolute relative error (IRLS seeded by 1/median^2) over
/// (size, median_ms) pairs; alpha is clamped >= 0 (beta refitted through the origin).
LinearFit fit_alpha_beta(const std::vector<double>& sizes, const std::vector<double>& medians_ms);

/// Stores fitted models for all (workload, target) pairs and persists to/from JSON.
class CostModel {
 public:
  void set_fit(const std::string& workload, Target target, const LinearFit& fit);
  bool has_fit(const std::string& workload, Target target) const;
  const LinearFit* get_fit(const std::string& workload, Target target) const;

  /// Online slowdown factor: EMA of log(measured / fitted time), 1.0 until observed.
  double scale(const std::string& workload, Target target) const;
  /// Folds one measured run into the scale; ratio clamped to [0.01, 100]. Thread-safe.
  void observe(const std::string& workload, Target target, size_t n, double measured_ms,
               double ema_alpha);

  /// Predicts T_d(k, n) = T_send + T_queue + scale * (alpha + beta * n) + T_return.
  double predict_latency_ms(const std::string& workload, Target target, size_t n,
                            double t_send_ms = 0.0, double t_queue_ms = 0.0,
                            double t_return_ms = 0.0) const;

  bool save_json(const std::string& path) const;
  bool load_json(const std::string& path);

  const std::map<std::pair<std::string, Target>, LinearFit>& entries() const { return fits_; }

 private:
  // fits_ is written only before executors start; scales_ is shared with executor threads.
  std::map<std::pair<std::string, Target>, LinearFit> fits_;
  std::map<std::pair<std::string, Target>, double> scales_;
  mutable std::mutex scales_mu_;
};

}  // namespace sched
}  // namespace quanta

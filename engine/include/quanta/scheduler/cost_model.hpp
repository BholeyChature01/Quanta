#pragma once

#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "quanta/workload.hpp"

namespace quanta {
namespace sched {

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

LinearFit fit_alpha_beta(const std::vector<double>& sizes, const std::vector<double>& medians_ms);

class CostModel {
 public:
  void set_fit(const std::string& workload, Target target, const LinearFit& fit);
  bool has_fit(const std::string& workload, Target target) const;
  const LinearFit* get_fit(const std::string& workload, Target target) const;

  double scale(const std::string& workload, Target target) const;
  void observe(const std::string& workload, Target target, size_t n, double measured_ms,
               double ema_alpha);

  double predict_latency_ms(const std::string& workload, Target target, size_t n,
                            double t_send_ms = 0.0, double t_queue_ms = 0.0,
                            double t_return_ms = 0.0) const;

  bool save_json(const std::string& path) const;
  bool load_json(const std::string& path);

  const std::map<std::pair<std::string, Target>, LinearFit>& entries() const { return fits_; }

 private:
  std::map<std::pair<std::string, Target>, LinearFit> fits_;
  std::map<std::pair<std::string, Target>, double> scales_;
  mutable std::mutex scales_mu_;
};

}
}

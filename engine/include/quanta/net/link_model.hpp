#pragma once

#include <cstddef>
#include <deque>

#include "quanta/config.hpp"

namespace quanta {

struct NetFault {
  double delay_ms = 0.0;
  double jitter_ms = 0.0;
  double drop = 0.0;
  bool cut = false;
};

class LinkModel {
 public:
  explicit LinkModel(const Config& cfg) : cfg_(cfg) {}
  void add_rtt_ms(double ms);
  bool has_rtt() const { return !rtt_.empty(); }
  double last_rtt_ms() const { return rtt_.empty() ? -1.0 : rtt_.back(); }
  size_t rtt_samples() const { return rtt_.size(); }
  double rtt_percentile_ms(double p) const;
  void add_transfer(size_t bytes, double transfer_ms);
  double bandwidth_bytes_per_ms() const { return bw_; }
  bool bandwidth_measured() const { return bw_measured_; }
  double t_send_ms(size_t bytes) const;
  double t_return_ms(size_t bytes) const { return t_send_ms(bytes); }
  void reset();

  static constexpr double kDefaultBytesPerMs = 5000.0;

 private:
  const Config& cfg_;
  std::deque<double> rtt_;
  double bw_ = kDefaultBytesPerMs;
  bool bw_measured_ = false;
};

}

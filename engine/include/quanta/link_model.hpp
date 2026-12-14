#pragma once

#include <cstddef>
#include <deque>

#include "quanta/config.hpp"

namespace quanta {

/// Link fault injector settings (dashboard `net` command): applied to everything the engine sends
/// to the robot; `cut` also drops everything it receives.
struct NetFault {
  double delay_ms = 0.0;   // added one-way delay
  double jitter_ms = 0.0;  // + uniform [0, jitter]; order is kept (TCP never reorders)
  double drop = 0.0;       // probability a message is lost
  bool cut = false;        // link down both ways
};

/// Measured link state for the network terms of the cost model (CLAUDE.md §5):
/// T_send(bytes) = bytes / bandwidth + RTT_p / 2, with RTT_p the `rtt_percentile` of the last
/// `rtt_window` ping samples. Not thread-safe: owned by the robot service thread.
class LinkModel {
 public:
  explicit LinkModel(const Config& cfg) : cfg_(cfg) {}
  void add_rtt_ms(double ms);
  bool has_rtt() const { return !rtt_.empty(); }
  /// Newest sample (-1 when empty): the RTT closest in time to a just-finished transfer.
  double last_rtt_ms() const { return rtt_.empty() ? -1.0 : rtt_.back(); }
  size_t rtt_samples() const { return rtt_.size(); }
  /// Nearest-rank percentile of the window; -1 when empty.
  double rtt_percentile_ms(double p) const;
  /// One measured transfer (bytes over transfer_ms); EMA with ema_alpha, first sample replaces
  /// the default.
  void add_transfer(size_t bytes, double transfer_ms);
  double bandwidth_bytes_per_ms() const { return bw_; }
  bool bandwidth_measured() const { return bw_measured_; }
  /// +infinity until an RTT sample exists (the laptop is not usable before the link is measured).
  double t_send_ms(size_t bytes) const;
  double t_return_ms(size_t bytes) const { return t_send_ms(bytes); }
  void reset();

  /// Until measured: 5 MB/s (~40 Mbit/s, a modest Wi-Fi link).
  static constexpr double kDefaultBytesPerMs = 5000.0;

 private:
  const Config& cfg_;
  std::deque<double> rtt_;
  double bw_ = kDefaultBytesPerMs;
  bool bw_measured_ = false;
};

}  // namespace quanta

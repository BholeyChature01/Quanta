#include "quanta/net/link_model.hpp"

#include <algorithm>
#include <limits>
#include <vector>

#include "quanta/telemetry/telemetry.hpp"

namespace quanta {

void LinkModel::add_rtt_ms(double ms) {
  rtt_.push_back(ms);
  const size_t cap = cfg_.rtt_window > 0 ? static_cast<size_t>(cfg_.rtt_window) : 1;
  while (rtt_.size() > cap) rtt_.pop_front();
}

double LinkModel::rtt_percentile_ms(double p) const {
  if (rtt_.empty()) return -1.0;
  return percentile(std::vector<double>(rtt_.begin(), rtt_.end()), p);
}

void LinkModel::add_transfer(size_t bytes, double transfer_ms) {
  if (bytes == 0 || !(transfer_ms > 0.0)) return;
  // Clamp to 0.1 MB/s .. 10 GB/s: one odd sample must not make the link look free or dead.
  const double sample = std::clamp(static_cast<double>(bytes) / transfer_ms, 100.0, 1e7);
  bw_ = bw_measured_ ? (1.0 - cfg_.ema_alpha) * bw_ + cfg_.ema_alpha * sample : sample;
  bw_measured_ = true;
}

double LinkModel::t_send_ms(size_t bytes) const {
  if (rtt_.empty()) return std::numeric_limits<double>::infinity();
  return static_cast<double>(bytes) / bw_ + rtt_percentile_ms(cfg_.rtt_percentile) / 2.0;
}

void LinkModel::reset() {
  rtt_.clear();
  bw_ = kDefaultBytesPerMs;
  bw_measured_ = false;
}

}  // namespace quanta

#pragma once

#include <algorithm>
#include <thread>

namespace quanta {

/// Tunable configuration parameters for QUANTA (§5 of CLAUDE.md).
struct Config {
  double frame_deadline_ms = 100.0;
  double safety_margin_ms = 10.0;
  double ema_alpha = 0.2;
  int rtt_window = 100;
  int rtt_percentile = 95;
  double hysteresis_gain = 0.15;
  int hysteresis_frames = 5;
  double watchdog_ms = 200.0;
  double gpu_load_cap = 0.85;
  int reserved_cpu_cores = 2;
  double max_kernel_ms = 50.0;
  int max_frame_kb = 50;
  int send_queue_depth = 1;
  int telemetry_hz = 15;

  /// Returns the number of OpenMP threads to use, reserving `reserved_cpu_cores`.
  int effective_omp_threads() const {
    const int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw <= 0) return 1;
    return std::max(1, hw - reserved_cpu_cores);
  }
};

}  // namespace quanta

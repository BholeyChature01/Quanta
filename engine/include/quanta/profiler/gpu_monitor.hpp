#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace quanta {

/// Read-only GPU state from NVML for the dashboard. Fields are < 0 when unknown.
struct GpuStats {
  double load = -1.0;          // fraction of time a kernel was running, not efficiency (§6.7)
  double temp_c = -1.0;
  double sm_clock_mhz = -1.0;
  double mem_used_mb = -1.0;
  double mem_total_mb = -1.0;
  std::vector<std::string> throttle;  // active clock-slowdown reasons, e.g. "hw_thermal"
  bool known = false;                 // NVML opened and the device was found
};

/// Samples GPU utilisation through NVML on a background thread (feeds gpu_load_cap, §5).
/// NVML reports the fraction of time a kernel was running, not how efficiently (§6.7).
/// Without CUDA, a GPU or the NVML library, load() stays < 0 (unknown) and nothing is capped.
class GpuLoadMonitor {
 public:
  explicit GpuLoadMonitor(std::chrono::milliseconds period = std::chrono::milliseconds(100));
  ~GpuLoadMonitor();
  GpuLoadMonitor(const GpuLoadMonitor&) = delete;
  GpuLoadMonitor& operator=(const GpuLoadMonitor&) = delete;

  /// Latest GPU utilisation in [0, 1], or < 0 if unknown.
  double load() const { return load_.load(); }
  /// Latest full sample (copied under a lock).
  GpuStats stats() const;

 private:
  void run();

  std::atomic<double> load_{-1.0};
  std::chrono::milliseconds period_;
  mutable std::mutex mu_;
  GpuStats stats_;
  std::condition_variable cv_;
  bool stop_ = false;
  std::thread thread_;
};

}  // namespace quanta

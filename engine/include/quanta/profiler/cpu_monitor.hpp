#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace quanta {

/// Samples whole-machine CPU utilisation on a background thread (dashboard hw_stats).
/// Windows: GetSystemTimes; Linux: /proc/stat. utilisation() is < 0 until the first interval
/// completes or if the platform gives no data.
class CpuMonitor {
 public:
  explicit CpuMonitor(std::chrono::milliseconds period = std::chrono::milliseconds(100));
  ~CpuMonitor();
  CpuMonitor(const CpuMonitor&) = delete;
  CpuMonitor& operator=(const CpuMonitor&) = delete;

  /// Busy fraction of all logical cores over the last period, in [0, 1], or < 0 if unknown.
  double utilisation() const { return util_.load(); }

 private:
  void run();

  std::atomic<double> util_{-1.0};
  std::chrono::milliseconds period_;
  std::mutex mu_;
  std::condition_variable cv_;
  bool stop_ = false;
  std::thread thread_;
};

}  // namespace quanta

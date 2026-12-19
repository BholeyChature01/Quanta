#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace quanta {

struct GpuStats {
  double load = -1.0;
  double temp_c = -1.0;
  double sm_clock_mhz = -1.0;
  double mem_used_mb = -1.0;
  double mem_total_mb = -1.0;
  std::vector<std::string> throttle;
  bool known = false;
};

class GpuLoadMonitor {
 public:
  explicit GpuLoadMonitor(std::chrono::milliseconds period = std::chrono::milliseconds(100));
  ~GpuLoadMonitor();
  GpuLoadMonitor(const GpuLoadMonitor&) = delete;
  GpuLoadMonitor& operator=(const GpuLoadMonitor&) = delete;

  double load() const { return load_.load(); }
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

}

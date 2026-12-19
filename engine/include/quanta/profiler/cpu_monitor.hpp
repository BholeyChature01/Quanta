#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace quanta {

class CpuMonitor {
 public:
  explicit CpuMonitor(std::chrono::milliseconds period = std::chrono::milliseconds(100));
  ~CpuMonitor();
  CpuMonitor(const CpuMonitor&) = delete;
  CpuMonitor& operator=(const CpuMonitor&) = delete;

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

}

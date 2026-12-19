#include "quanta/profiler/cpu_monitor.hpp"

#include <cstdint>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fstream>
#include <string>
#endif

namespace quanta {
namespace {

// Cumulative idle and total CPU time since boot, in platform units.
bool read_times(uint64_t& idle, uint64_t& total) {
#ifdef _WIN32
  FILETIME i, k, u;  // kernel time includes idle time
  if (!GetSystemTimes(&i, &k, &u)) return false;
  auto v = [](const FILETIME& f) {
    return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
  };
  idle = v(i);
  total = v(k) + v(u);
  return true;
#else
  std::ifstream f("/proc/stat");
  std::string cpu;
  uint64_t user = 0, nice = 0, sys = 0, idl = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
  if (!(f >> cpu >> user >> nice >> sys >> idl >> iowait >> irq >> softirq >> steal) ||
      cpu != "cpu")
    return false;
  idle = idl + iowait;
  total = user + nice + sys + idl + iowait + irq + softirq + steal;
  return true;
#endif
}

}  // namespace

CpuMonitor::CpuMonitor(std::chrono::milliseconds period) : period_(period) {
  thread_ = std::thread([this] { run(); });
}

CpuMonitor::~CpuMonitor() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void CpuMonitor::run() {
  uint64_t idle0 = 0, total0 = 0;
  if (!read_times(idle0, total0)) return;  // stays unknown
  std::unique_lock<std::mutex> lock(mu_);
  while (!cv_.wait_for(lock, period_, [this] { return stop_; })) {
    uint64_t idle1 = 0, total1 = 0;
    if (!read_times(idle1, total1)) continue;
    const uint64_t dt = total1 - total0, di = idle1 - idle0;
    if (dt > 0) util_ = 1.0 - static_cast<double>(di) / static_cast<double>(dt);
    idle0 = idle1;
    total0 = total1;
  }
}

}  // namespace quanta

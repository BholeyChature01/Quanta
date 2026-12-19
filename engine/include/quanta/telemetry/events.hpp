#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/demo/session.hpp"
#include "quanta/net/robot_brain.hpp"
#include "quanta/profiler/gpu_monitor.hpp"
#include "quanta/telemetry/telemetry.hpp"

namespace quanta {

constexpr int kEventProtocolVersion = 3;  // 2: robot link; 3: policy command + robot_stats.policy

/// Writes engine -> Node events as JSON lines (protocol/PROTOCOL.md). Thread-safe: each event is
/// formatted, then written and flushed under a mutex as one line. Executors never call it.
class EventEmitter {
 public:
  EventEmitter(std::ostream& out, const Config& cfg);

  /// robot_port 0 = robot link disabled.
  void hello(const std::vector<WorkloadInfo>& workloads, bool has_gpu,
             const std::string& gpu_name, int robot_port = 0);
  void state(bool running, const std::string& policy, bool hog, double elapsed_s);
  /// hw_stats always; placement, task_stats and model too when `s` is not null.
  void tick(const DemoSession* s, const std::vector<GroupStats>& groups, double window_ms,
            const GpuStats& gpu, double cpu_util);
  void mode_changed(const std::string& what, bool on, const std::string& reason);
  void demo_summary(const std::string& policy, const DemoSummary& sum);
  void error(const std::string& message);
  /// Robot link: connection, robot mode, placement decision (all T_d terms per target).
  void robot_stats(const RobotSnapshot& s);
  /// RTT, bandwidth, fault injector state.
  void net_stats(const RobotSnapshot& s);
  /// Robot connected / refused / disconnected.
  void robot_log(const std::string& message);

 private:
  double t_ms() const;
  void write(const std::string& line);

  std::ostream& out_;
  const Config& cfg_;
  const std::chrono::steady_clock::time_point t0_;
  std::mutex mu_;
};

/// Calls `tick` every 1/hz s on its own thread (sleep_until-paced) until destroyed. On
/// destruction prints the thread's CPU time and its share of process CPU time to stderr
/// (telemetry overhead, §6.8).
class TelemetryThread {
 public:
  TelemetryThread(int hz, std::function<void()> tick);
  ~TelemetryThread();
  TelemetryThread(const TelemetryThread&) = delete;
  TelemetryThread& operator=(const TelemetryThread&) = delete;

 private:
  void run();

  const int hz_;
  std::function<void()> tick_;
  std::mutex mu_;
  std::condition_variable cv_;
  bool stop_ = false;
  double thread_cpu_ms_ = -1.0;
  std::thread thread_;
};

/// CPU time used by the whole process so far in ms (< 0 if unavailable).
double process_cpu_ms();

}  // namespace quanta

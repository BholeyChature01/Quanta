#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <istream>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>

#include "quanta/config.hpp"
#include "quanta/demo/session.hpp"
#include "quanta/profiler/gpu_monitor.hpp"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/telemetry/events.hpp"
#include "quanta/telemetry/json_line.hpp"
#include "quanta/telemetry/telemetry.hpp"

namespace quanta {

class LiveController {
 public:
  LiveController(const Config& cfg, sched::CostModel& model, bool has_gpu,
                 GpuLoadMonitor& gpu_monitor, EventEmitter& emitter, double fps = 30.0);
  ~LiveController();
  LiveController(const LiveController&) = delete;
  LiveController& operator=(const LiveController&) = delete;

  void handle(const Command& c);
  void tick(const GpuStats& gpu, double cpu_util);
  bool running() const;

 private:
  void stop_locked(const std::string& reason);
  void emit_state_locked();
  void frame_loop(std::shared_ptr<DemoSession> session, double seconds);

  const Config& cfg_;
  sched::CostModel& model_;
  const bool has_gpu_;
  GpuLoadMonitor& gpu_monitor_;
  EventEmitter& emitter_;
  const double fps_;

  mutable std::mutex mu_;
  std::shared_ptr<DemoSession> session_;
  TelemetryAggregator telemetry_;
  std::thread frames_;
  std::chrono::steady_clock::time_point started_, last_tick_;
  int ticks_ = 0;

  std::mutex frame_mu_;
  std::condition_variable frame_cv_;
  bool stop_frames_ = false;
  std::atomic<bool> timed_out_{false};
};

struct LiveOptions {
  int robot_port = 0;
  std::string robot_host = "0.0.0.0";
  std::string robot_token;
};

int run_live(const Config& cfg, const std::string& fits_path, std::istream& in,
             std::ostream& out, const LiveOptions& opt = LiveOptions());

}

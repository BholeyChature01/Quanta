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

/// Runs at most one demo session on command (dashboard Controls). Commands and telemetry ticks
/// come from different threads; frames are stepped on a thread of its own at `fps`.
/// Invalid requests (start while running, hog without GPU, ...) emit an `error` event.
class LiveController {
 public:
  LiveController(const Config& cfg, sched::CostModel& model, bool has_gpu,
                 GpuLoadMonitor& gpu_monitor, EventEmitter& emitter, double fps = 30.0);
  ~LiveController();  // stops a running demo (reason "quit")
  LiveController(const LiveController&) = delete;
  LiveController& operator=(const LiveController&) = delete;

  /// start | stop | hog. (quit is handled by run_live.)
  void handle(const Command& c);
  /// One telemetry tick: hw_stats always, demo events while running, `state` once a second.
  /// Also finishes a demo whose `seconds` ran out.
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

  mutable std::mutex mu_;  // session_, frame thread lifecycle, tick bookkeeping
  std::shared_ptr<DemoSession> session_;
  TelemetryAggregator telemetry_;
  std::thread frames_;
  std::chrono::steady_clock::time_point started_, last_tick_;
  int ticks_ = 0;

  std::mutex frame_mu_;  // wakes the frame thread early on stop
  std::condition_variable frame_cv_;
  bool stop_frames_ = false;
  std::atomic<bool> timed_out_{false};
};

struct LiveOptions {
  int robot_port = 0;  // 0 = no robot link
  std::string robot_host = "0.0.0.0";  // robots are on the LAN
  std::string robot_token;  // "" = any robot may connect
};

/// `quanta-engine live`: emits `hello`, then reads one JSON command per line from `in` until
/// `quit` or EOF, streaming events to `out` at telemetry_hz. With a robot port, also accepts one
/// robot (robot_stats / net_stats events, `net` command). Returns a process exit code.
int run_live(const Config& cfg, const std::string& fits_path, std::istream& in,
             std::ostream& out, const LiveOptions& opt = LiveOptions());

}  // namespace quanta

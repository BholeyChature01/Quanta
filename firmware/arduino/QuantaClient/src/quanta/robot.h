// QUANTA robot library: add to your robot program, give it camera frames and three callbacks.
// The safety layer (CLAUDE.md §8) lives here and never depends on the network or the engine:
//  - obstacle() is polled on every update(); true stops the motors in any mode;
//  - a command is applied only if seq_of_frame > last applied and now < t_capture(seq) + valid_for,
//    with t_capture taken from this robot's own record of the frame;
//  - no valid command within watchdog_ms: Offload -> Local (fallback); fallback silent for
//    watchdog_ms: Local -> SafeStop (motors off); recovery one step at a time after
//    hysteresis_frames good frames;
//  - any error in a callback: motors stop first, then the error is logged.
// Everything runs on the caller's thread. Call update() at least every 20 ms.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>

#include "quanta/follow.h"
#include "quanta/protocol.h"
#include "quanta/transport.h"

namespace quanta {

enum class Mode : uint8_t { Offload = 0, Local = 1, SafeStop = 2 };
const char* mode_name(Mode m);

struct RobotConfig {
  std::string name = "robot";
  std::string token;            // must match the engine's --robot-token, if it has one
  uint16_t watchdog_ms = 200;   // CLAUDE.md §5 watchdog_ms
  uint16_t hysteresis_frames = 5;
  uint16_t probe_every = 5;     // frames between laptop probes while not offloading
  uint16_t local_refresh_ms = 1000;  // while offloading, re-time the onboard model this often
  proto::ColorTarget target;    // what the built-in follower looks for
  proto::FollowParams follow;   // follower gains; max_linear/max_angular also clamp every command
};

struct RobotStats {
  uint32_t frames = 0, frames_sent = 0, probes_sent = 0, frames_in_flight_skipped = 0;
  uint32_t commands_applied = 0, dropped_old_seq = 0, dropped_expired = 0;
  uint32_t dropped_unknown_seq = 0, dropped_not_offloading = 0;
  uint32_t decode_errors = 0, errors = 0, obstacle_stops = 0;
};

class Robot {
 public:
  using NowUs = std::function<uint64_t()>;  // monotonic microseconds
  using DriveFn = std::function<void(float linear_mps, float angular_radps)>;
  using StopFn = std::function<void()>;
  using ObstacleFn = std::function<bool()>;
  using FallbackFn = std::function<DriveCommand(const uint8_t* rgb, int w, int h)>;
  using LogFn = std::function<void(const char*)>;
  /// Observation only: a command was applied (seq of its frame, computed on the laptop or on
  /// board, capture -> apply latency by this robot's clock). Runs after the safety checks.
  using ApplyFn = std::function<void(uint32_t seq, bool from_engine, float latency_ms)>;

  Robot(const RobotConfig& cfg, Transport& transport, NowUs now_us);

  void onDrive(DriveFn f) { drive_fn_ = f; }
  void onStop(StopFn f) { stop_fn_ = f; }
  void obstacle(ObstacleFn f) { obstacle_fn_ = f; }
  /// Optional: your own onboard model. Default: built-in colour follower.
  void fallback(FallbackFn f) { fallback_fn_ = f; }
  void onLog(LogFn f) { log_fn_ = f; }
  /// Optional: measure what the robot applies (evaluation, logging).
  void onApply(ApplyFn f) { apply_fn_ = f; }

  void begin();
  /// One RGB888 camera frame (w*h*3 bytes). Sends it to the laptop or runs the fallback.
  void process(const uint8_t* rgb, int w, int h);
  /// Safety checks, network messages, watchdog. Call at least every 20 ms.
  void update();

  Mode mode() const { return mode_; }
  uint8_t placement() const { return placement_; }
  bool linkUp() const { return link_up_; }
  bool motorsOn() const { return motors_on_; }
  bool obstacleActive() const { return obstacle_active_; }
  float localMs() const { return local_ms_; }
  float lastOffloadMs() const { return last_offload_ms_; }
  /// Sequence number of the newest frame given to process() (0 before the first).
  uint32_t lastFrameSeq() const { return seq_; }
  const RobotStats& stats() const { return stats_; }
  const RobotConfig& config() const { return cfg_; }

 private:
  enum class Source { Engine, Local };
  struct Capture {
    uint32_t seq = 0;
    uint64_t t_us = 0;
  };

  uint64_t now() { return now_fn_(); }
  bool link_alive(uint64_t now) const;
  void set_mode(Mode m, const char* why, uint64_t now);
  void check_obstacle();
  void handle(const std::vector<uint8_t>& msg, uint64_t now);
  void on_command(const proto::CommandMsg& c, uint64_t now);
  bool try_apply(uint32_t seq, bool valid, float lin, float ang, uint16_t valid_for_ms, Source src,
                 uint64_t now);
  bool lookup(uint32_t seq, uint64_t& t_us) const;
  void remember(uint32_t seq, uint64_t t_us);
  DriveCommand run_fallback(const uint8_t* rgb, int w, int h, bool& ok);
  void send(const std::vector<uint8_t>& m);
  proto::RobotStatus status() const;
  void drive(float lin, float ang);
  void stop_motors();
  void fault(const char* what);
  void log(const char* fmt, ...);

  RobotConfig cfg_;
  Transport& tr_;
  NowUs now_fn_;
  DriveFn drive_fn_;
  StopFn stop_fn_;
  ObstacleFn obstacle_fn_;
  FallbackFn fallback_fn_;
  LogFn log_fn_;
  ApplyFn apply_fn_;

  Mode mode_ = Mode::SafeStop;
  uint8_t placement_ = proto::kTargetRobot;
  bool was_connected_ = false, link_up_ = false;
  bool motors_on_ = false, obstacle_active_ = false;
  uint64_t mode_since_us_ = 0, placement_since_us_ = 0, last_engine_msg_us_ = 0;
  uint64_t last_engine_cmd_us_ = 0, last_local_cmd_us_ = 0, valid_until_us_ = 0;
  uint32_t seq_ = 0, last_applied_seq_ = 0;
  uint32_t inflight_seq_ = 0, probe_seq_ = 0;
  uint64_t inflight_us_ = 0, probe_us_ = 0;
  uint16_t good_probes_ = 0, good_local_ = 0;
  float local_ms_ = -1.0f, last_offload_ms_ = -1.0f;
  uint64_t local_timed_us_ = 0;  // last onboard run (for local_refresh_ms)
  uint32_t last_offload_seq_ = 0;
  static constexpr int kCaptures = 32;
  Capture captures_[kCaptures];
  RobotStats stats_;
};

}  // namespace quanta

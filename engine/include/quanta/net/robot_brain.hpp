#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/net/link_model.hpp"
#include "quanta/protocol.h"
#include "quanta/scheduler/scheduler.hpp"
#include "quanta/workload.hpp"

namespace quanta {

/// Who places the robot's task. Quanta = cost model + hysteresis; Local / Offload are the Phase 4
/// baselines (always the robot / always the cheapest laptop target, even past the deadline).
/// The robot's own safety layer is the same under every policy.
enum class RobotPolicy : uint8_t { Quanta, Local, Offload };
const char* robot_policy_name(RobotPolicy p);
bool parse_robot_policy(const std::string& s, RobotPolicy& out);

/// Everything the dashboard shows about the robot link (robot_stats + net_stats events).
struct RobotSnapshot {
  bool enabled = false, connected = false;
  int port = 0;
  std::string name, peer;
  bool has_status = false;
  proto::RobotStatus status;  // latest robot-reported mode, obstacle, local_ms, ...
  uint8_t placement = proto::kTargetRobot;  // what the engine told the robot
  bool has_decision = false;
  sched::PlacementDecision decision;  // latest decision (all T_d terms per target)
  Target scheduler_pick = Target::Fallback;
  uint64_t frames = 0, probes = 0, sensors = 0, commands = 0, bad_frames = 0;
  uint64_t refused = 0, decode_errors = 0, dropped_in = 0, dropped_out = 0;
  uint64_t frames_replaced = 0, pings = 0, pongs = 0;
  double proc_ms_p50 = -1.0, proc_ms_max = -1.0;  // receipt -> command, recent frames
  double rtt_p50_ms = -1.0, rtt_p95_ms = -1.0;
  size_t rtt_samples = 0;
  double bandwidth_mb_s = -1.0;
  bool bandwidth_measured = false;
  NetFault fault;
  RobotPolicy policy = RobotPolicy::Quanta;
};

/// Engine side of one robot: places its task (robot / laptop CPU / laptop GPU) with the §5 cost
/// model including network terms, runs `follow` on the laptop for frames it receives and answers
/// with COMMANDs. No sockets: input = decoded messages, output = encoded messages to send.
/// Single-threaded (the robot service thread owns it).
class RobotBrain {
 public:
  RobotBrain(const Config& cfg, const sched::CostModel& fits, bool has_gpu,
             std::function<double()> gpu_load, int omp_threads);

  /// Stores the robot's settings and starts a fresh placement. Token checks are the caller's.
  proto::HelloReply hello(const proto::HelloMsg& h);
  std::vector<std::vector<uint8_t>> on_frame(const proto::Decoded& frame, uint64_t recv_us);
  std::vector<std::vector<uint8_t>> on_sensor(const proto::RobotStatus& s, uint64_t recv_us);
  void on_rtt(double ms) { link_.add_rtt_ms(ms); }
  void reset();
  /// Thread-safe (stdin thread sets it, the service thread reads it). Applies from the next frame.
  void set_policy(RobotPolicy p) { policy_ = p; }
  RobotPolicy policy() const { return policy_.load(); }
  LinkModel& link() { return link_; }
  void fill(RobotSnapshot& s) const;
  /// True if fits.json has the follow task for at least one laptop target.
  bool has_laptop_fits() const;

 private:
  void absorb_status(const proto::RobotStatus& s);
  void decide(std::vector<std::vector<uint8_t>>& out);

  struct Processed {
    size_t bytes = 0;
    double proc_ms = 0.0;
  };

  const Config& cfg_;
  const bool has_gpu_;
  std::function<double()> gpu_load_;
  const int omp_threads_;
  sched::CostModel model_;  // follow fits copied from fits.json + the robot's reported time
  sched::Scheduler scheduler_;
  sched::Hysteresis hysteresis_;
  LinkModel link_;
  std::unique_ptr<Workload> follow_;

  proto::HelloMsg robot_;
  bool has_status_ = false;
  proto::RobotStatus status_;
  float local_ms_ = -1.0f;
  size_t frame_px_ = 128 * 96;
  bool placement_sent_ = false;
  uint8_t placement_ = proto::kTargetRobot;
  bool has_decision_ = false;
  sched::PlacementDecision decision_;
  std::map<uint32_t, Processed> processed_;  // recent frames, for the bandwidth estimate
  std::vector<double> proc_ms_;              // recent processing times (ring)
  size_t proc_next_ = 0;
  uint32_t cmd_seq_ = 0;
  uint64_t frames_ = 0, probes_ = 0, sensors_ = 0, commands_ = 0, bad_frames_ = 0;
  std::atomic<RobotPolicy> policy_{RobotPolicy::Quanta};
  RobotPolicy applied_policy_ = RobotPolicy::Quanta;
};

}  // namespace quanta

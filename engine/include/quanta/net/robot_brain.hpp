#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/net/link_model.hpp"
#include "quanta/protocol.h"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/scheduler/scheduler.hpp"
#include "quanta/workload.hpp"

namespace quanta {

enum class RobotPolicy : uint8_t { Quanta, Local, Offload };
const char* robot_policy_name(RobotPolicy p);
bool parse_robot_policy(const std::string& s, RobotPolicy& out);

struct RobotSnapshot {
  bool enabled = false, connected = false;
  int port = 0;
  std::string name, peer;
  bool has_status = false;
  proto::RobotStatus status;
  uint8_t placement = proto::kTargetRobot;
  bool has_decision = false;
  sched::PlacementDecision decision;
  Target scheduler_pick = Target::Fallback;
  uint64_t frames = 0, probes = 0, sensors = 0, commands = 0, bad_frames = 0;
  uint64_t refused = 0, decode_errors = 0, dropped_in = 0, dropped_out = 0;
  uint64_t frames_replaced = 0, pings = 0, pongs = 0;
  double proc_ms_p50 = -1.0, proc_ms_max = -1.0;
  double rtt_p50_ms = -1.0, rtt_p95_ms = -1.0;
  size_t rtt_samples = 0;
  double bandwidth_mb_s = -1.0;
  bool bandwidth_measured = false;
  NetFault fault;
  RobotPolicy policy = RobotPolicy::Quanta;
};

class RobotBrain {
 public:
  RobotBrain(const Config& cfg, const sched::CostModel& fits, bool has_gpu,
             std::function<double()> gpu_load, int omp_threads);

  proto::HelloReply hello(const proto::HelloMsg& h);
  std::vector<std::vector<uint8_t>> on_frame(const proto::Decoded& frame, uint64_t recv_us);
  std::vector<std::vector<uint8_t>> on_sensor(const proto::RobotStatus& s, uint64_t recv_us);
  void on_rtt(double ms) { link_.add_rtt_ms(ms); }
  void reset();
  void set_policy(RobotPolicy p) { policy_ = p; }
  RobotPolicy policy() const { return policy_.load(); }
  LinkModel& link() { return link_; }
  void fill(RobotSnapshot& s) const;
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
  sched::CostModel model_;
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
  std::map<uint32_t, Processed> processed_;
  std::vector<double> proc_ms_;
  size_t proc_next_ = 0;
  uint32_t cmd_seq_ = 0;
  uint64_t frames_ = 0, probes_ = 0, sensors_ = 0, commands_ = 0, bad_frames_ = 0;
  std::atomic<RobotPolicy> policy_{RobotPolicy::Quanta};
  RobotPolicy applied_policy_ = RobotPolicy::Quanta;
};

}

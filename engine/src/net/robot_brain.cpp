#include "quanta/net/robot_brain.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "quanta/follow.h"
#include "quanta/telemetry/telemetry.hpp"

namespace quanta {

namespace {

constexpr const char* kTask = "follow";
constexpr size_t kCommandBytes = proto::kHeaderSize + 16;

}  // namespace

const char* robot_policy_name(RobotPolicy p) {
  return p == RobotPolicy::Local ? "local" : p == RobotPolicy::Offload ? "offload" : "quanta";
}

bool parse_robot_policy(const std::string& s, RobotPolicy& out) {
  if (s == "quanta") out = RobotPolicy::Quanta;
  else if (s == "local") out = RobotPolicy::Local;
  else if (s == "offload") out = RobotPolicy::Offload;
  else return false;
  return true;
}

namespace {

uint8_t wire_target(Target t) {
  return t == Target::Gpu ? proto::kTargetGpu
                          : (t == Target::Cpu ? proto::kTargetCpu : proto::kTargetRobot);
}

uint64_t now_us() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

}  // namespace

RobotBrain::RobotBrain(const Config& cfg, const sched::CostModel& fits, bool has_gpu,
                       std::function<double()> gpu_load, int omp_threads)
    : cfg_(cfg),
      has_gpu_(has_gpu),
      gpu_load_(std::move(gpu_load)),
      omp_threads_(std::max(1, omp_threads)),
      scheduler_(cfg, model_),
      hysteresis_(cfg),
      link_(cfg),
      follow_(make_follow_workload()) {
  for (Target t : {Target::Cpu, Target::Gpu})
    if (const sched::LinearFit* f = fits.get_fit(kTask, t)) model_.set_fit(kTask, t, *f);
}

bool RobotBrain::has_laptop_fits() const {
  return model_.has_fit(kTask, Target::Cpu) || model_.has_fit(kTask, Target::Gpu);
}

void RobotBrain::reset() {
  hysteresis_.reset();
  link_.reset();
  has_status_ = false;
  local_ms_ = -1.0f;
  placement_sent_ = false;
  placement_ = proto::kTargetRobot;
  has_decision_ = false;
  processed_.clear();
}

proto::HelloReply RobotBrain::hello(const proto::HelloMsg& h) {
  reset();
  robot_ = h;
  if (h.local_ms >= 0.0f) local_ms_ = h.local_ms;
  proto::HelloReply r;
  r.accepted = true;
  r.deadline_ms = static_cast<float>(cfg_.frame_deadline_ms);
  return r;
}

void RobotBrain::absorb_status(const proto::RobotStatus& s) {
  status_ = s;
  has_status_ = true;
  if (s.local_ms >= 0.0f) local_ms_ = s.local_ms;
  // Bandwidth: the robot measured capture -> command for a frame we processed. Subtract the
  // newest RTT, not the window percentile: after a latency step the window is still mostly old
  // samples and the whole step would be counted as transfer time.
  auto it = processed_.find(s.last_offload_seq);
  if (it != processed_.end() && s.last_offload_ms > 0.0f && link_.has_rtt()) {
    const double transfer =
        s.last_offload_ms - it->second.proc_ms - link_.last_rtt_ms();
    link_.add_transfer(it->second.bytes, std::max(transfer, 0.05));
    processed_.erase(processed_.begin(), std::next(it));
  }
}

void RobotBrain::decide(std::vector<std::vector<uint8_t>>& out) {
  std::vector<Target> targets;
  if (local_ms_ >= 0.0f) {
    model_.set_fit(kTask, Target::Robot,
                   sched::LinearFit{static_cast<double>(local_ms_), 0.0, 1.0, 0.0, 1});
    targets.push_back(Target::Robot);
  }
  targets.push_back(Target::Cpu);
  if (has_gpu_) targets.push_back(Target::Gpu);
  const size_t frame_bytes = proto::kHeaderSize + proto::kFrameFixedSize + frame_px_ * 3;
  auto send = [&](Target t) { return t == Target::Robot ? 0.0 : link_.t_send_ms(frame_bytes); };
  auto ret = [&](Target t) { return t == Target::Robot ? 0.0 : link_.t_return_ms(kCommandBytes); };
  auto load = [&](Target t) { return t == Target::Gpu && gpu_load_ ? gpu_load_() : -1.0; };
  decision_ = scheduler_.decide(kTask, frame_px_, targets, {}, load, {}, send, ret);
  has_decision_ = true;
  const RobotPolicy pol = policy_.load();
  if (pol != applied_policy_) {
    hysteresis_.reset();  // a baseline's placement must not count as QUANTA's history
    applied_policy_ = pol;
  }
  Target chosen = Target::Robot;
  if (pol == RobotPolicy::Quanta) {
    chosen = hysteresis_.apply(kTask, decision_);
    if (chosen == Target::Fallback) chosen = Target::Robot;  // nothing meets the deadline
  } else if (pol == RobotPolicy::Offload) {
    chosen = Target::Cpu;  // cheapest laptop target, deadline or not
    double best = INFINITY;
    for (const auto& c : decision_.candidates)
      if (c.target != Target::Robot && c.t_total_ms < best) {
        best = c.t_total_ms;
        chosen = c.target;
      }
  }
  const uint8_t p = wire_target(chosen);
  if (placement_sent_ && p == placement_) return;
  placement_ = p;
  placement_sent_ = true;
  proto::PlacementMsg m;
  m.target = p;
  for (const auto& c : decision_.candidates) {
    const float v = std::isfinite(c.t_total_ms) ? static_cast<float>(c.t_total_ms) : -1.0f;
    if (c.target == Target::Robot) m.t_robot_ms = v;
    if (c.target == Target::Cpu) m.t_cpu_ms = v;
    if (c.target == Target::Gpu) m.t_gpu_ms = v;
  }
  out.push_back(proto::encode_placement(m, 0));
}

std::vector<std::vector<uint8_t>> RobotBrain::on_sensor(const proto::RobotStatus& s,
                                                        uint64_t /*recv_us*/) {
  std::vector<std::vector<uint8_t>> out;
  ++sensors_;
  absorb_status(s);
  decide(out);
  return out;
}

std::vector<std::vector<uint8_t>> RobotBrain::on_frame(const proto::Decoded& d, uint64_t recv_us) {
  std::vector<std::vector<uint8_t>> out;
  const proto::FrameMsg& f = d.frame;
  if (f.format != proto::PixelFormat::Rgb888) {  // shortcut: JPEG frames not decoded yet
    ++bad_frames_;
    return out;
  }
  ++frames_;
  if (f.probe) ++probes_;
  absorb_status(f.status);
  frame_px_ = static_cast<size_t>(f.width) * f.height;
  decide(out);

  // Run on the placement target, or on the best laptop target for probes / robot placement.
  Target exec = placement_ == proto::kTargetGpu ? Target::Gpu : Target::Cpu;
  if (placement_ == proto::kTargetRobot) {
    double best = INFINITY;
    for (const auto& c : decision_.candidates)
      if (c.target != Target::Robot && c.t_total_ms < best) {
        best = c.t_total_ms;
        exec = c.target;
      }
  }
  WorkloadInput in;
  in.width = f.width;
  in.height = f.height;
  in.image.assign(d.pixels, d.pixels + d.pixels_size);
  in.color = robot_.target;
  WorkloadOutput res;
  WorkloadResult r = exec == Target::Gpu ? follow_->run_gpu(in, res)
                                         : follow_->run_cpu(in, res, omp_threads_);
  if (exec == Target::Gpu && !r.gpu_available) {
    exec = Target::Cpu;
    r = follow_->run_cpu(in, res, omp_threads_);
  }
  model_.observe(kTask, exec, frame_px_, r.total_ms, cfg_.ema_alpha);

  Blob b;
  b.count = static_cast<uint32_t>(res.blob_count);
  b.sum_x = res.blob_sum_x;
  b.sum_y = res.blob_sum_y;
  const DriveCommand dc = follow_command(b, f.width, f.height, robot_.follow);
  proto::CommandMsg c;
  c.seq_of_frame = d.header.seq;
  c.valid = dc.valid;
  c.linear = dc.linear;
  c.angular = dc.angular;
  c.valid_for_ms = robot_.watchdog_ms;
  c.probe = f.probe;
  c.computed_on = wire_target(exec);
  out.push_back(proto::encode_command(c, ++cmd_seq_, d.header.t_capture));
  ++commands_;

  const double proc = recv_us ? static_cast<double>(now_us() - recv_us) / 1000.0 : r.total_ms;
  processed_[d.header.seq] = Processed{d.pixels_size + proto::kHeaderSize, proc};
  while (processed_.size() > 64) processed_.erase(processed_.begin());
  if (proc_ms_.size() < 64)
    proc_ms_.push_back(proc);
  else
    proc_ms_[proc_next_++ % 64] = proc;
  return out;
}

void RobotBrain::fill(RobotSnapshot& s) const {
  s.name = robot_.name;
  s.policy = policy_.load();
  s.has_status = has_status_;
  s.status = status_;
  if (local_ms_ >= 0.0f) s.status.local_ms = local_ms_;
  s.placement = placement_;
  s.has_decision = has_decision_;
  s.decision = decision_;
  s.scheduler_pick = decision_.chosen;
  s.frames = frames_;
  s.probes = probes_;
  s.sensors = sensors_;
  s.commands = commands_;
  s.bad_frames = bad_frames_;
  s.proc_ms_p50 = proc_ms_.empty() ? -1.0 : percentile(proc_ms_, 50.0);
  s.proc_ms_max = proc_ms_.empty() ? -1.0 : *std::max_element(proc_ms_.begin(), proc_ms_.end());
  s.rtt_p50_ms = link_.rtt_percentile_ms(50.0);
  s.rtt_p95_ms = link_.rtt_percentile_ms(cfg_.rtt_percentile);
  s.rtt_samples = link_.rtt_samples();
  s.bandwidth_mb_s = link_.bandwidth_bytes_per_ms() / 1000.0;
  s.bandwidth_measured = link_.bandwidth_measured();
}

}  // namespace quanta

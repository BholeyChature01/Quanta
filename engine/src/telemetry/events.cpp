#include "quanta/telemetry/events.hpp"

#include <iostream>

#include "quanta/telemetry/json_line.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <ctime>
#endif

#ifndef QUANTA_GIT_COMMIT
#define QUANTA_GIT_COMMIT "unknown"
#endif

namespace quanta {
namespace {

// Unknown values (< 0 by convention in the monitors) become null.
void num_or_null(JsonWriter& w, const char* key, double v) {
  w.key(key);
  if (v < 0.0) w.null();
  else w.value(v);
}

JsonWriter start(const char* type, double t_ms) {
  JsonWriter w;
  w.begin_object().key("type").value(type).key("t_ms").value(t_ms);
  return w;
}

double thread_cpu_ms_now() {
#ifdef _WIN32
  FILETIME c, e, k, u;
  if (!GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u)) return -1.0;
  auto v = [](const FILETIME& f) {
    return static_cast<double>((static_cast<unsigned long long>(f.dwHighDateTime) << 32) |
                               f.dwLowDateTime);
  };
  return (v(k) + v(u)) / 1e4;  // 100 ns units
#else
  timespec ts{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return -1.0;
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
#endif
}

}  // namespace

double process_cpu_ms() {
#ifdef _WIN32
  FILETIME c, e, k, u;
  if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return -1.0;
  auto v = [](const FILETIME& f) {
    return static_cast<double>((static_cast<unsigned long long>(f.dwHighDateTime) << 32) |
                               f.dwLowDateTime);
  };
  return (v(k) + v(u)) / 1e4;
#else
  timespec ts{};
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return -1.0;
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
#endif
}

EventEmitter::EventEmitter(std::ostream& out, const Config& cfg)
    : out_(out), cfg_(cfg), t0_(std::chrono::steady_clock::now()) {}

double EventEmitter::t_ms() const {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0_)
      .count();
}

void EventEmitter::write(const std::string& line) {
  std::lock_guard<std::mutex> lock(mu_);
  out_ << line << '\n';
  out_.flush();
}

void EventEmitter::hello(const std::vector<WorkloadInfo>& workloads, bool has_gpu,
                         const std::string& gpu_name, int robot_port) {
  JsonWriter w = start("hello", t_ms());
  w.key("protocol").value(static_cast<int64_t>(kEventProtocolVersion));
  w.key("robot_port").value(static_cast<int64_t>(robot_port));
  w.key("commit").value(QUANTA_GIT_COMMIT);
  w.key("has_gpu").value(has_gpu);
  w.key("gpu_name");
  if (has_gpu) w.value(gpu_name);
  else w.null();
  w.key("omp_threads").value(static_cast<int64_t>(cfg_.effective_omp_threads()));
  w.key("config").begin_object();
  w.key("frame_deadline_ms").value(cfg_.frame_deadline_ms);
  w.key("safety_margin_ms").value(cfg_.safety_margin_ms);
  w.key("ema_alpha").value(cfg_.ema_alpha);
  w.key("rtt_window").value(static_cast<int64_t>(cfg_.rtt_window));
  w.key("rtt_percentile").value(static_cast<int64_t>(cfg_.rtt_percentile));
  w.key("hysteresis_gain").value(cfg_.hysteresis_gain);
  w.key("hysteresis_frames").value(static_cast<int64_t>(cfg_.hysteresis_frames));
  w.key("watchdog_ms").value(cfg_.watchdog_ms);
  w.key("gpu_load_cap").value(cfg_.gpu_load_cap);
  w.key("reserved_cpu_cores").value(static_cast<int64_t>(cfg_.reserved_cpu_cores));
  w.key("max_kernel_ms").value(cfg_.max_kernel_ms);
  w.key("max_frame_kb").value(static_cast<int64_t>(cfg_.max_frame_kb));
  w.key("send_queue_depth").value(static_cast<int64_t>(cfg_.send_queue_depth));
  w.key("telemetry_hz").value(static_cast<int64_t>(cfg_.telemetry_hz));
  w.end_object();
  w.key("workloads").begin_array();
  for (const WorkloadInfo& wl : workloads) {
    w.begin_object().key("name").value(wl.name).key("unit").value(wl.unit);
    num_or_null(w, "size", wl.size > 0 ? static_cast<double>(wl.size) : -1.0);  // 0 = not built yet
    w.end_object();
  }
  w.end_array().end_object();
  write(w.str());
}

void EventEmitter::state(bool running, const std::string& policy, bool hog, double elapsed_s) {
  JsonWriter w = start("state", t_ms());
  w.key("running").value(running).key("policy");
  if (running) w.value(policy);
  else w.null();
  w.key("hog").value(hog).key("elapsed_s").value(elapsed_s).end_object();
  write(w.str());
}

void EventEmitter::tick(const DemoSession* s, const std::vector<GroupStats>& groups,
                        double window_ms, const GpuStats& gpu, double cpu_util) {
  const double now = t_ms();
  {
    JsonWriter w = start("hw_stats", now);
    num_or_null(w, "cpu_util", cpu_util);
    num_or_null(w, "gpu_util", gpu.load);
    num_or_null(w, "gpu_temp_c", gpu.temp_c);
    num_or_null(w, "gpu_sm_clock_mhz", gpu.sm_clock_mhz);
    num_or_null(w, "gpu_mem_used_mb", gpu.mem_used_mb);
    num_or_null(w, "gpu_mem_total_mb", gpu.mem_total_mb);
    w.key("gpu_throttle");
    if (gpu.known) {
      w.begin_array();
      for (const std::string& r : gpu.throttle) w.value(r);
      w.end_array();
    } else {
      w.null();
    }
    w.end_object();
    write(w.str());
  }
  if (!s) return;
  {
    JsonWriter w = start("placement", now);
    w.key("deadline_ms").value(cfg_.frame_deadline_ms);
    w.key("margin_ms").value(cfg_.safety_margin_ms);
    w.key("workloads").begin_array();
    for (const PlacementSnapshot& p : s->latest_placements()) {
      w.begin_object();
      w.key("workload").value(p.workload);
      w.key("size").value(static_cast<int64_t>(p.size));
      w.key("scheduler_pick").value(target_to_string(p.scheduler_pick));
      w.key("chosen").value(target_to_string(p.chosen));
      w.key("candidates").begin_array();
      for (const sched::TargetEstimate& c : p.decision.candidates)
        w.begin_object()
            .key("target").value(target_to_string(c.target))
            .key("t_send_ms").value(c.t_send_ms)
            .key("t_queue_ms").value(c.t_queue_ms)
            .key("t_compute_ms").value(c.t_compute_ms)
            .key("t_return_ms").value(c.t_return_ms)
            .key("t_total_ms").value(c.t_total_ms)
            .key("meets_deadline").value(c.meets_deadline)
            .key("overloaded").value(c.overloaded)
            .end_object();
      w.end_array().end_object();
    }
    w.end_array().end_object();
    write(w.str());
  }
  {
    JsonWriter w = start("task_stats", now);
    w.key("window_ms").value(window_ms);
    w.key("groups").begin_array();
    for (const GroupStats& g : groups)
      w.begin_object()
          .key("workload").value(g.workload)
          .key("target").value(target_to_string(g.target))
          .key("count").value(g.count)
          .key("misses").value(g.misses)
          .key("fallbacks").value(g.fallbacks)
          .key("errors").value(g.errors)
          .key("probes").value(g.probes)
          .key("p50_ms").value(g.p50_ms)
          .key("p95_ms").value(g.p95_ms)
          .key("max_ms").value(g.max_ms)
          .key("predicted_mean_ms").value(g.predicted_mean_ms)
          .end_object();
    w.end_array();
    w.key("targets").begin_array();
    for (Target t : s->targets())
      w.begin_object()
          .key("target").value(target_to_string(t))
          .key("queued_ms").value(s->queued_ms(t))
          .end_object();
    w.end_array().end_object();
    write(w.str());
  }
  {
    JsonWriter w = start("model", now);
    w.key("entries").begin_array();
    for (const auto& kv : s->model().entries())
      w.begin_object()
          .key("workload").value(kv.first.first)
          .key("target").value(target_to_string(kv.first.second))
          .key("alpha_ms").value(kv.second.alpha_ms)
          .key("beta_ms").value(kv.second.beta_ms_per_unit)
          .key("scale").value(s->model().scale(kv.first.first, kv.first.second))
          .end_object();
    w.end_array().end_object();
    write(w.str());
  }
}

void EventEmitter::mode_changed(const std::string& what, bool on, const std::string& reason) {
  JsonWriter w = start("mode_changed", t_ms());
  w.key("what").value(what).key("on").value(on).key("reason").value(reason).end_object();
  write(w.str());
}

void EventEmitter::demo_summary(const std::string& policy, const DemoSummary& s) {
  JsonWriter w = start("demo_summary", t_ms());
  w.key("policy").value(policy);
  w.key("tasks").value(s.tasks).key("misses").value(s.misses);
  w.key("fallbacks").value(s.fallbacks).key("errors").value(s.errors);
  w.key("latency_p50_ms").value(s.latency_p50_ms);
  w.key("latency_p95_ms").value(s.latency_p95_ms);
  w.key("latency_p99_ms").value(s.latency_p99_ms);
  w.key("decision_us_p50").value(s.decision_us_p50);
  w.key("decision_us_p99").value(s.decision_us_p99);
  w.key("hog_max_kernel_ms").value(s.hog_max_kernel_ms);
  w.end_object();
  write(w.str());
}

void EventEmitter::error(const std::string& message) {
  JsonWriter w = start("error", t_ms());
  w.key("message").value(message).end_object();
  write(w.str());
}

TelemetryThread::TelemetryThread(int hz, std::function<void()> tick)
    : hz_(hz > 0 ? hz : 15), tick_(std::move(tick)) {
  thread_ = std::thread([this] { run(); });
}

TelemetryThread::~TelemetryThread() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  const double proc = process_cpu_ms();
  if (thread_cpu_ms_ >= 0.0 && proc > 0.0)
    std::cerr << "[TELEMETRY] thread cpu " << thread_cpu_ms_ << " ms of process " << proc
              << " ms (" << 100.0 * thread_cpu_ms_ / proc << "%)\n";
}

void TelemetryThread::run() {
  const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
      std::chrono::duration<double>(1.0 / hz_));
  auto next = std::chrono::steady_clock::now() + period;
  std::unique_lock<std::mutex> lock(mu_);
  while (!cv_.wait_until(lock, next, [this] { return stop_; })) {
    lock.unlock();
    tick_();
    lock.lock();
    next += period;
    const auto now = std::chrono::steady_clock::now();
    if (next < now) next = now + period;  // fell behind: skip, never burst
  }
  thread_cpu_ms_ = thread_cpu_ms_now();
}

namespace {
const char* wire_target_name(uint8_t t) {
  return t == proto::kTargetRobot ? "robot" : (t == proto::kTargetGpu ? "gpu" : "cpu");
}
const char* wire_mode_name(uint8_t m) {
  return m == proto::kModeOffload ? "Offload" : (m == proto::kModeLocal ? "Local" : "SafeStop");
}
void str_or_null(JsonWriter& w, const char* key, const std::string& v) {
  w.key(key);
  if (v.empty()) w.null();
  else w.value(v);
}
}  // namespace

void EventEmitter::robot_stats(const RobotSnapshot& s) {
  JsonWriter w = start("robot_stats", t_ms());
  w.key("enabled").value(s.enabled);
  w.key("port").value(static_cast<int64_t>(s.port));
  w.key("connected").value(s.connected);
  w.key("policy").value(robot_policy_name(s.policy));
  str_or_null(w, "name", s.connected ? s.name : "");
  str_or_null(w, "peer", s.connected ? s.peer : "");
  const bool st = s.connected && s.has_status;
  w.key("mode");
  if (st) w.value(wire_mode_name(s.status.mode));
  else w.null();
  w.key("obstacle");
  if (st) w.value(s.status.obstacle != 0);
  else w.null();
  w.key("robot_placement");  // what the robot follows now
  if (st) w.value(wire_target_name(s.status.placement));
  else w.null();
  w.key("placement");  // what the engine decided
  if (s.connected) w.value(wire_target_name(s.placement));
  else w.null();
  num_or_null(w, "local_ms", s.connected ? s.status.local_ms : -1.0);
  num_or_null(w, "last_offload_ms", st ? s.status.last_offload_ms : -1.0);
  w.key("frames").value(static_cast<int64_t>(s.frames));
  w.key("probes").value(static_cast<int64_t>(s.probes));
  w.key("sensors").value(static_cast<int64_t>(s.sensors));
  w.key("commands").value(static_cast<int64_t>(s.commands));
  w.key("bad_frames").value(static_cast<int64_t>(s.bad_frames));
  w.key("frames_replaced").value(static_cast<int64_t>(s.frames_replaced));
  w.key("refused").value(static_cast<int64_t>(s.refused));
  w.key("decode_errors").value(static_cast<int64_t>(s.decode_errors));
  num_or_null(w, "proc_ms_p50", s.proc_ms_p50);
  num_or_null(w, "proc_ms_max", s.proc_ms_max);
  w.key("decision");
  if (s.connected && s.has_decision) {
    w.begin_object();
    w.key("deadline_ms").value(s.decision.deadline_ms);
    w.key("scheduler_pick").value(target_to_string(s.scheduler_pick));
    w.key("candidates").begin_array();
    for (const sched::TargetEstimate& c : s.decision.candidates)
      w.begin_object()
          .key("target").value(target_to_string(c.target))
          .key("t_send_ms").value(c.t_send_ms)
          .key("t_queue_ms").value(c.t_queue_ms)
          .key("t_compute_ms").value(c.t_compute_ms)
          .key("t_return_ms").value(c.t_return_ms)
          .key("t_total_ms").value(c.t_total_ms)
          .key("meets_deadline").value(c.meets_deadline)
          .key("overloaded").value(c.overloaded)
          .end_object();
    w.end_array().end_object();
  } else {
    w.null();
  }
  w.end_object();
  write(w.str());
}

void EventEmitter::net_stats(const RobotSnapshot& s) {
  JsonWriter w = start("net_stats", t_ms());
  w.key("connected").value(s.connected);
  num_or_null(w, "rtt_p50_ms", s.rtt_p50_ms);
  num_or_null(w, "rtt_p95_ms", s.rtt_p95_ms);
  w.key("rtt_samples").value(static_cast<int64_t>(s.rtt_samples));
  num_or_null(w, "bandwidth_mb_s", s.bandwidth_mb_s);
  w.key("bandwidth_measured").value(s.bandwidth_measured);
  w.key("pings").value(static_cast<int64_t>(s.pings));
  w.key("pongs").value(static_cast<int64_t>(s.pongs));
  w.key("dropped_in").value(static_cast<int64_t>(s.dropped_in));
  w.key("dropped_out").value(static_cast<int64_t>(s.dropped_out));
  w.key("fault").begin_object();
  w.key("delay_ms").value(s.fault.delay_ms);
  w.key("jitter_ms").value(s.fault.jitter_ms);
  w.key("drop").value(s.fault.drop);
  w.key("cut").value(s.fault.cut);
  w.end_object();
  w.end_object();
  write(w.str());
}

void EventEmitter::robot_log(const std::string& message) {
  JsonWriter w = start("robot_log", t_ms());
  w.key("message").value(message);
  w.end_object();
  write(w.str());
}

}  // namespace quanta

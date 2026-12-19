#include "quanta/live/live.hpp"

#include <utility>

#include "quanta/profiler/cpu_monitor.hpp"
#include "quanta/net/robot_server.hpp"
#include "quanta/workload.hpp"

namespace quanta {

LiveController::LiveController(const Config& cfg, sched::CostModel& model, bool has_gpu,
                               GpuLoadMonitor& gpu_monitor, EventEmitter& emitter, double fps)
    : cfg_(cfg),
      model_(model),
      has_gpu_(has_gpu),
      gpu_monitor_(gpu_monitor),
      emitter_(emitter),
      fps_(fps > 0.0 ? fps : 30.0),
      last_tick_(std::chrono::steady_clock::now()) {}

LiveController::~LiveController() {
  std::lock_guard<std::mutex> lock(mu_);
  if (session_) stop_locked("quit");
}

bool LiveController::running() const {
  std::lock_guard<std::mutex> lock(mu_);
  return session_ != nullptr;
}

void LiveController::emit_state_locked() {
  const double elapsed =
      session_ ? std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count()
               : 0.0;
  emitter_.state(session_ != nullptr, session_ ? session_->policy() : "",
                 session_ && session_->hog(), elapsed);
}

void LiveController::frame_loop(std::shared_ptr<DemoSession> session, double seconds) {
  const auto t0 = std::chrono::steady_clock::now();
  const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
      std::chrono::duration<double>(1.0 / fps_));
  std::unique_lock<std::mutex> lock(frame_mu_);
  for (int64_t frame = 0;; ++frame) {
    if (frame_cv_.wait_until(lock, t0 + period * frame, [this] { return stop_frames_; })) return;
    if (seconds > 0.0 &&
        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() >= seconds) {
      timed_out_ = true;  // the next tick finishes the demo (cannot join this thread from here)
      return;
    }
    lock.unlock();
    session->step(frame);
    lock.lock();
  }
}

void LiveController::stop_locked(const std::string& reason) {
  {
    std::lock_guard<std::mutex> f(frame_mu_);
    stop_frames_ = true;
  }
  frame_cv_.notify_all();
  if (frames_.joinable()) frames_.join();
  const bool hog_was_on = session_->hog();
  session_->finish();
  if (hog_was_on) emitter_.mode_changed("hog", false, "demo stopped");
  emitter_.mode_changed("demo", false, reason);
  emitter_.demo_summary(session_->policy(), session_->summary());
  session_.reset();
  telemetry_.swap();  // drop samples of the finished demo
  emit_state_locked();
}

void LiveController::handle(const Command& c) {
  std::lock_guard<std::mutex> lock(mu_);
  if (c.cmd == "start") {
    if (session_) return emitter_.error("demo already running");
    if (c.policy == "gpu" && !has_gpu_) return emitter_.error("policy gpu needs a CUDA GPU");
    telemetry_.swap();
    session_ = std::make_shared<DemoSession>(cfg_, model_, c.policy, has_gpu_, gpu_monitor_,
                                             &telemetry_);
    stop_frames_ = false;
    timed_out_ = false;
    started_ = std::chrono::steady_clock::now();
    frames_ = std::thread([this, s = session_, sec = c.seconds] { frame_loop(s, sec); });
    emitter_.mode_changed("demo", true, "command");
    emit_state_locked();
  } else if (c.cmd == "stop") {
    if (!session_) return emitter_.error("no demo running");
    stop_locked("command");
  } else if (c.cmd == "hog") {
    if (!has_gpu_) return emitter_.error("GPU hog needs a CUDA GPU");
    if (!session_) return emitter_.error("start a demo first");
    if (session_->hog() == c.on) return;
    if (!session_->set_hog(c.on)) return emitter_.error("GPU hog failed to start");
    emitter_.mode_changed("hog", c.on, "command");
    emit_state_locked();
  } else {
    emitter_.error("unsupported command '" + c.cmd + "'");
  }
}

void LiveController::tick(const GpuStats& gpu, double cpu_util) {
  std::shared_ptr<DemoSession> session;
  std::vector<TaskSample> window;
  double window_ms = 0.0;
  bool state_due = false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (session_ && timed_out_) stop_locked("time");
    const auto now = std::chrono::steady_clock::now();
    window_ms = std::chrono::duration<double, std::milli>(now - last_tick_).count();
    last_tick_ = now;
    session = session_;
    if (session) window = telemetry_.swap();
    state_due = ++ticks_ % (cfg_.telemetry_hz > 0 ? cfg_.telemetry_hz : 15) == 0;
  }
  // Formatting and writing happen outside mu_: a slow stdout reader must not block commands.
  emitter_.tick(session.get(), summarise(window), window_ms, gpu, cpu_util);
  if (state_due) {
    std::lock_guard<std::mutex> lock(mu_);
    emit_state_locked();
  }
}

int run_live(const Config& cfg, const std::string& fits_path, std::istream& in,
             std::ostream& out, const LiveOptions& opt) {
  EventEmitter emitter(out, cfg);
  sched::CostModel model;
  if (!model.load_json(fits_path)) {
    emitter.error("cannot load fits from " + fits_path);
    return 1;
  }
  const bool has_gpu = cuda_is_available();
  if (has_gpu) init_cuda_context();
  GpuLoadMonitor gpu_monitor;
  std::unique_ptr<RobotServer> robots;
  if (opt.robot_port > 0) {
    robots = std::make_unique<RobotServer>(
        cfg, model, has_gpu, [&gpu_monitor] { return gpu_monitor.load(); }, opt.robot_port,
        opt.robot_host, opt.robot_token, [&emitter](const std::string& m) { emitter.robot_log(m); });
  }
  std::string robot_err;
  if (robots && !robots->start(robot_err)) robots.reset();
  emitter.hello(DemoSession::stream_names(), has_gpu, has_gpu ? get_gpu_name() : "",
                robots ? opt.robot_port : 0);
  if (!robot_err.empty()) emitter.error("robot link off: " + robot_err);

  CpuMonitor cpu_monitor;
  LiveController ctl(cfg, model, has_gpu, gpu_monitor, emitter);
  emitter.state(false, "", false, 0.0);
  {
    TelemetryThread telemetry(cfg.telemetry_hz, [&] {
      ctl.tick(gpu_monitor.stats(), cpu_monitor.utilisation());
      if (robots) {
        const RobotSnapshot snap = robots->snapshot();
        emitter.robot_stats(snap);
        emitter.net_stats(snap);
      }
    });
    std::string line;
    while (std::getline(in, line)) {  // EOF = Node went away: shut down
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.find_first_not_of(" \t") == std::string::npos) continue;
      Command c;
      std::string err;
      if (!parse_command(line, c, err)) {
        emitter.error("bad command: " + err);
        continue;
      }
      if (c.cmd == "quit") break;
      if (c.cmd == "net") {
        if (!robots) {
          emitter.error("robot link is off (live --robot-port)");
          continue;
        }
        robots->set_fault(NetFault{c.delay_ms, c.jitter_ms, c.drop, c.cut});
        emitter.mode_changed("net", c.cut || c.delay_ms > 0 || c.jitter_ms > 0 || c.drop > 0,
                             "command");
        continue;
      }
      if (c.cmd == "policy") {
        RobotPolicy p;
        if (!robots) {
          emitter.error("robot link is off (live --robot-port)");
        } else if (parse_robot_policy(c.robot_policy, p)) {
          robots->set_policy(p);
          emitter.mode_changed("policy", p != RobotPolicy::Quanta, c.robot_policy);
        }
        continue;
      }
      ctl.handle(c);
    }
  }  // telemetry stopped before the controller shuts the demo down
  if (robots) robots->stop();
  return 0;  // ~LiveController stops a running demo and emits its summary
}

}  // namespace quanta

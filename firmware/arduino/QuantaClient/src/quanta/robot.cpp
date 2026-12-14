#include "quanta/robot.h"

#include <stdarg.h>
#include <stdio.h>

// Arduino AVR and some embedded toolchains build without exceptions.
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || defined(_CPPUNWIND)
#define QUANTA_TRY try
#define QUANTA_CATCH catch (...)
#else
#define QUANTA_TRY if (true)
#define QUANTA_CATCH else
#endif

namespace quanta {

const char* mode_name(Mode m) {
  switch (m) {
    case Mode::Offload:
      return "Offload";
    case Mode::Local:
      return "Local";
    case Mode::SafeStop:
      return "SafeStop";
  }
  return "?";
}

namespace {
float clampf(float v, float lim) { return v > lim ? lim : (v < -lim ? -lim : v); }
}  // namespace

Robot::Robot(const RobotConfig& cfg, Transport& transport, NowUs now_us)
    : cfg_(cfg), tr_(transport), now_fn_(now_us) {}

void Robot::begin() {
  const uint64_t t = now();
  mode_ = Mode::SafeStop;
  mode_since_us_ = t;
  stop_motors();  // known state: motors off until a valid command arrives
  log("QUANTA robot '%s' started in SafeStop (watchdog %u ms)", cfg_.name.c_str(),
      static_cast<unsigned>(cfg_.watchdog_ms));
}

bool Robot::link_alive(uint64_t t) const {
  return link_up_ && t - last_engine_msg_us_ <= cfg_.watchdog_ms * 1000ull;
}

void Robot::set_mode(Mode m, const char* why, uint64_t t) {
  // Rule 5: only Offload <-> Local <-> SafeStop.
  const int from = static_cast<int>(mode_), to = static_cast<int>(m);
  if (m == mode_ || from - to > 1 || to - from > 1) return;
  log("mode %s -> %s (%s)", mode_name(mode_), mode_name(m), why);
  if (mode_ == Mode::Offload) good_probes_ = 0;  // left Offload because the laptop path failed
  mode_ = m;
  mode_since_us_ = t;
  if (m == Mode::SafeStop) stop_motors();
}

void Robot::check_obstacle() {
  bool hit = true;  // a failing sensor counts as an obstacle
  QUANTA_TRY { hit = obstacle_fn_ ? obstacle_fn_() : false; }
  QUANTA_CATCH { fault("obstacle callback threw; treating as obstacle"); }
  if (hit) {
    if (!obstacle_active_ || motors_on_) {
      stop_motors();
      ++stats_.obstacle_stops;
    }
    if (!obstacle_active_) log("obstacle: motors stopped");
  }
  obstacle_active_ = hit;
}

void Robot::update() {
  check_obstacle();  // rule 1 + 6: first, and independent of everything below
  QUANTA_TRY { tr_.poll(); }
  QUANTA_CATCH { fault("transport poll threw"); }
  const uint64_t t = now();
  const uint64_t wd = cfg_.watchdog_ms * 1000ull;

  bool c = false;
  QUANTA_TRY { c = tr_.connected(); }
  QUANTA_CATCH { fault("transport connected() threw"); }
  if (c && !was_connected_) {
    proto::HelloMsg h;
    h.name = cfg_.name;
    h.token = cfg_.token;
    h.watchdog_ms = cfg_.watchdog_ms;
    h.target = cfg_.target;
    h.follow = cfg_.follow;
    h.local_ms = local_ms_;
    send(proto::encode_hello(h, 0, t));
    log("connected, HELLO sent");
  }
  if (!c && was_connected_) {
    log("link down");
    link_up_ = false;
    inflight_seq_ = probe_seq_ = 0;
  }
  was_connected_ = c;

  std::vector<uint8_t> msg;
  for (int i = 0; i < 64; ++i) {  // bounded: a flood cannot starve the safety checks
    bool got = false;
    QUANTA_TRY { got = tr_.receive(msg); }
    QUANTA_CATCH { fault("transport receive threw"); }
    if (!got) break;
    handle(msg, t);
  }

  if (motors_on_ && t >= valid_until_us_) stop_motors();  // applied command expired (rule 2)
  if (inflight_seq_ && t - inflight_us_ > wd) inflight_seq_ = 0;
  if (probe_seq_ && t - probe_us_ > wd) {
    probe_seq_ = 0;
    good_probes_ = 0;
  }

  const bool alive = link_alive(t);
  const bool laptop_drives = placement_ != proto::kTargetRobot;
  switch (mode_) {
    case Mode::Offload: {
      uint64_t last = laptop_drives ? last_engine_cmd_us_ : last_local_cmd_us_;
      if (last < mode_since_us_) last = mode_since_us_;
      // A placement change starts the new source's watchdog (it had no chance to command yet).
      // Motors still stop on command expiry, so flipping placement cannot keep a robot moving.
      if (last < placement_since_us_) last = placement_since_us_;
      if (!alive)
        set_mode(Mode::Local, "link lost", t);
      else if (t - last > wd)
        set_mode(Mode::Local, laptop_drives ? "no laptop command within watchdog"
                                            : "no onboard command within watchdog", t);
      break;
    }
    case Mode::Local: {
      uint64_t last = last_local_cmd_us_ > mode_since_us_ ? last_local_cmd_us_ : mode_since_us_;
      const bool local_ok = good_local_ >= cfg_.hysteresis_frames;
      if (alive && good_probes_ >= cfg_.hysteresis_frames && (laptop_drives || local_ok))
        set_mode(Mode::Offload, "laptop path healthy", t);
      else if (t - last > wd)
        set_mode(Mode::SafeStop, "fallback produced no command within watchdog", t);
      break;
    }
    case Mode::SafeStop: {
      if (motors_on_) stop_motors();
      const bool local_ok = good_local_ >= cfg_.hysteresis_frames;
      const bool laptop_ok = alive && laptop_drives && good_probes_ >= cfg_.hysteresis_frames;
      if (local_ok || laptop_ok)
        set_mode(Mode::Local, local_ok ? "fallback producing commands" : "laptop path healthy", t);
      break;
    }
  }
}

void Robot::process(const uint8_t* rgb, int w, int h) {
  update();
  if (!rgb || w <= 0 || h <= 0 || w > 65535 || h > 65535) {
    fault("process(): bad frame");
    return;
  }
  const uint64_t t = now();
  const uint32_t seq = ++seq_;
  remember(seq, t);
  ++stats_.frames;
  const size_t bytes = static_cast<size_t>(w) * h * 3;
  const bool periodic = cfg_.probe_every && seq % cfg_.probe_every == 0;

  proto::FrameMsg f;
  f.width = static_cast<uint16_t>(w);
  f.height = static_cast<uint16_t>(h);

  if (mode_ == Mode::Offload && placement_ != proto::kTargetRobot) {
    if (inflight_seq_ == 0) {
      f.status = status();
      inflight_seq_ = seq;
      inflight_us_ = t;
      ++stats_.frames_sent;
      send(proto::encode_frame(f, rgb, bytes, seq, t));
    } else {
      ++stats_.frames_in_flight_skipped;  // latest frame wins; this one is dropped
    }
    // Keep local_ms fresh for the engine's cost model; not applied. Rarely: the run blocks this
    // thread, so the in-flight frame's command waits behind it.
    if (t - local_timed_us_ >= static_cast<uint64_t>(cfg_.local_refresh_ms) * 1000u) {
      bool ok = false;
      run_fallback(rgb, w, h, ok);
    }
    return;
  }

  // Probe first, so its latency measures the link and not the onboard model's run time.
  bool probed = false;
  if (link_up_ && periodic && probe_seq_ == 0) {
    f.status = status();
    f.probe = true;
    probe_seq_ = seq;
    probe_us_ = t;
    ++stats_.probes_sent;
    send(proto::encode_frame(f, rgb, bytes, seq, t));
    probed = true;
  }
  bool ok = false;
  const DriveCommand cmd = run_fallback(rgb, w, h, ok);
  good_local_ = (ok && cmd.valid) ? static_cast<uint16_t>(good_local_ + 1) : 0;
  if (mode_ != Mode::SafeStop && ok) {
    if (cmd.valid) {
      if (try_apply(seq, true, cmd.linear, cmd.angular, cfg_.watchdog_ms, Source::Local, now()))
        last_local_cmd_us_ = now();
    } else if (motors_on_) {
      stop_motors();  // target lost: do not keep driving on the previous command
    }
  }
  if (link_up_ && !probed) send(proto::encode_sensor(status(), seq, t));
}

DriveCommand Robot::run_fallback(const uint8_t* rgb, int w, int h, bool& ok) {
  DriveCommand c;
  ok = false;
  const uint64_t t0 = now();
  QUANTA_TRY {
    c = fallback_fn_ ? fallback_fn_(rgb, w, h)
                     : follow_command(detect_color(rgb, w, h, cfg_.target), w, h, cfg_.follow);
    ok = true;
  }
  QUANTA_CATCH {
    fault("fallback threw");
    return DriveCommand();
  }
  local_timed_us_ = t0;
  const float ms = static_cast<float>(now() - t0) / 1000.0f;
  local_ms_ = local_ms_ < 0.0f ? ms : 0.8f * local_ms_ + 0.2f * ms;
  return c;
}

void Robot::handle(const std::vector<uint8_t>& msg, uint64_t t) {
  proto::Decoded d;
  if (!proto::decode(msg.data(), msg.size(), d)) {
    ++stats_.decode_errors;
    return;
  }
  const proto::MsgType type = d.header.type;
  if (type == proto::MsgType::Hello && d.is_reply) {
    link_up_ = d.reply.accepted;
    last_engine_msg_us_ = t;
    if (link_up_)
      log("engine accepted robot (deadline %.0f ms)", static_cast<double>(d.reply.deadline_ms));
    else
      log("engine refused robot: %s", d.reply.message.c_str());
    return;
  }
  if (type == proto::MsgType::Bye) {
    log("engine said BYE: %s", d.bye_reason.c_str());
    link_up_ = false;
    return;
  }
  if (!link_up_) return;  // nothing else counts before the engine accepted us
  last_engine_msg_us_ = t;
  switch (type) {
    case proto::MsgType::Ping:  // liveness counted above; reply unless the transport already did
      if (!tr_.answers_pings())
        send(proto::encode_simple(proto::MsgType::Pong, d.header.seq, d.header.t_capture));
      break;
    case proto::MsgType::Placement:
      if (d.placement.target != placement_)
        log("placement -> %s", d.placement.target == proto::kTargetRobot
                                   ? "robot"
                                   : (d.placement.target == proto::kTargetGpu ? "gpu" : "cpu"));
      if (d.placement.target != placement_) placement_since_us_ = t;
      placement_ = d.placement.target;
      break;
    case proto::MsgType::Command:
      on_command(d.command, t);
      break;
    default:
      break;  // FRAME/SENSOR/PONG/HELLO from the engine are not expected; ignore
  }
}

void Robot::on_command(const proto::CommandMsg& c, uint64_t t) {
  uint64_t t_cap = 0;
  if (!lookup(c.seq_of_frame, t_cap)) {
    ++stats_.dropped_unknown_seq;
    return;
  }
  // Latency from the transport's arrival time (excludes time this loop was busy elsewhere).
  // Validity below still uses `t`, the time the command would be applied.
  uint64_t arrived = 0;
  QUANTA_TRY { arrived = tr_.last_receive_us(); }
  QUANTA_CATCH { arrived = 0; }
  if (arrived == 0 || arrived > t || arrived < t_cap) arrived = t;
  const float latency_ms = static_cast<float>(arrived - t_cap) / 1000.0f;
  if (c.seq_of_frame == probe_seq_) {  // probe reply: measure the laptop path, never apply
    probe_seq_ = 0;
    last_offload_ms_ = latency_ms;
    last_offload_seq_ = c.seq_of_frame;
    if (t < t_cap + c.valid_for_ms * 1000ull)
      ++good_probes_;
    else
      good_probes_ = 0;
    return;
  }
  if (c.probe) return;  // reply to a probe we already timed out
  if (c.seq_of_frame == inflight_seq_) {
    inflight_seq_ = 0;
    last_offload_ms_ = latency_ms;
    last_offload_seq_ = c.seq_of_frame;
  }
  if (mode_ != Mode::Offload || placement_ == proto::kTargetRobot) {
    ++stats_.dropped_not_offloading;
    return;
  }
  try_apply(c.seq_of_frame, c.valid, c.linear, c.angular, c.valid_for_ms, Source::Engine, t);
}

bool Robot::try_apply(uint32_t seq, bool valid, float lin, float ang, uint16_t valid_for_ms,
                      Source src, uint64_t t) {
  // Rule 2: newer than anything applied, and still valid by this robot's own clock.
  if (seq <= last_applied_seq_) {
    ++stats_.dropped_old_seq;
    return false;
  }
  uint64_t t_cap = 0;
  if (!lookup(seq, t_cap)) {
    ++stats_.dropped_unknown_seq;
    return false;
  }
  const uint64_t until = t_cap + valid_for_ms * 1000ull;
  if (t >= until) {
    ++stats_.dropped_expired;
    return false;
  }
  last_applied_seq_ = seq;
  ++stats_.commands_applied;
  if (src == Source::Engine) last_engine_cmd_us_ = t;
  if (!valid || obstacle_active_) {  // no target, or rule 6
    if (motors_on_) stop_motors();
  } else {
    valid_until_us_ = until;
    drive(clampf(lin, cfg_.follow.max_linear), clampf(ang, cfg_.follow.max_angular));
  }
  if (apply_fn_) {  // after the motors are set: a throwing observer ends in a fault (rule 4)
    QUANTA_TRY { apply_fn_(seq, src == Source::Engine, static_cast<float>(t - t_cap) / 1000.0f); }
    QUANTA_CATCH { fault("apply callback threw"); }
  }
  return true;
}

void Robot::drive(float lin, float ang) {
  QUANTA_TRY {
    if (drive_fn_) drive_fn_(lin, ang);
    motors_on_ = true;
  }
  QUANTA_CATCH { fault("drive callback threw"); }
}

void Robot::stop_motors() {
  motors_on_ = false;
  QUANTA_TRY {
    if (stop_fn_) stop_fn_();
  }
  QUANTA_CATCH {
    ++stats_.errors;
    log("error: stop callback threw");
  }
}

void Robot::fault(const char* what) {
  stop_motors();  // rule 4: motors first
  ++stats_.errors;
  log("error: %s; motors stopped", what);
}

void Robot::send(const std::vector<uint8_t>& m) {
  QUANTA_TRY { tr_.send(m); }
  QUANTA_CATCH { fault("transport send threw"); }
}

proto::RobotStatus Robot::status() const {
  proto::RobotStatus s;
  s.mode = static_cast<uint8_t>(mode_);
  s.obstacle = obstacle_active_ ? 1 : 0;
  s.placement = placement_;
  s.local_ms = local_ms_;
  s.last_offload_ms = last_offload_ms_;
  s.last_offload_seq = last_offload_seq_;
  return s;
}

void Robot::remember(uint32_t seq, uint64_t t_us) {
  Capture& c = captures_[seq % kCaptures];
  c.seq = seq;
  c.t_us = t_us;
}

bool Robot::lookup(uint32_t seq, uint64_t& t_us) const {
  const Capture& c = captures_[seq % kCaptures];
  if (seq == 0 || c.seq != seq) return false;
  t_us = c.t_us;
  return true;
}

void Robot::log(const char* fmt, ...) {
  if (!log_fn_) return;
  char buf[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  log_fn_(buf);
}

}  // namespace quanta

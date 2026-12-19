// Phase 3 engine side: link model, robot brain (placement + follow), and the real WebSocket
// robot server with library robots connecting over localhost.
#include <chrono>
#include <cmath>
#include <thread>

#include "quanta/net/link_model.hpp"
#include "quanta/quanta.h"  // robot library + WsTransport (the robot side)
#include "quanta/net/robot_brain.hpp"
#include "quanta/net/robot_server.hpp"
#include "test_check.hpp"

using namespace quanta;

namespace {

std::vector<uint8_t> disc_frame(int w, int h, int cx, int cy, int r) {
  std::vector<uint8_t> img(static_cast<size_t>(w) * h * 3);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      uint8_t* p = &img[(static_cast<size_t>(y) * w + x) * 3];
      const bool in = (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
      p[0] = in ? 230 : 40;
      p[1] = in ? 25 : 120;
      p[2] = in ? 30 : 60;
    }
  return img;
}

void follow_fits(sched::CostModel& m) {
  m.set_fit("follow", Target::Cpu, sched::LinearFit{0.0009, 1.27e-7, 1.0, 0.0, 9});
}

std::vector<proto::Decoded> decode_all(const std::vector<std::vector<uint8_t>>& msgs,
                                       std::vector<std::vector<uint8_t>>& keep) {
  keep = msgs;  // Decoded points into these buffers
  std::vector<proto::Decoded> out;
  for (const auto& m : keep) {
    proto::Decoded d;
    EXPECT_TRUE(proto::decode(m.data(), m.size(), d));
    out.push_back(d);
  }
  return out;
}

proto::Decoded frame_msg(std::vector<uint8_t>& buf, const std::vector<uint8_t>& px, uint32_t seq,
                         bool probe = false) {
  proto::FrameMsg f;
  f.width = 128;
  f.height = 96;
  f.probe = probe;
  f.status.local_ms = 20.0f;
  buf = proto::encode_frame(f, px.data(), px.size(), seq, 1000 + seq);
  proto::Decoded d;
  EXPECT_TRUE(proto::decode(buf.data(), buf.size(), d));
  return d;
}

void test_link_model() {
  Config cfg;
  LinkModel link(cfg);
  EXPECT_TRUE(!link.has_rtt());
  EXPECT_TRUE(std::isinf(link.t_send_ms(1000)));  // laptop unusable until RTT is measured
  for (int i = 1; i <= 100; ++i) link.add_rtt_ms(i);
  EXPECT_NEAR(link.rtt_percentile_ms(95), 95.0, 1e-9);
  for (int i = 101; i <= 200; ++i) link.add_rtt_ms(i);  // window keeps the last rtt_window
  EXPECT_NEAR(link.rtt_percentile_ms(50), 150.0, 1e-9);
  EXPECT_NEAR(link.last_rtt_ms(), 200.0, 1e-9);
  link.add_transfer(36000, 3.6);  // first sample replaces the default
  EXPECT_NEAR(link.bandwidth_bytes_per_ms(), 10000.0, 1e-6);
  EXPECT_NEAR(link.t_send_ms(36000), 3.6 + 195.0 / 2.0, 1e-6);
  link.add_transfer(36000, 1.8);  // EMA (ema_alpha 0.2) of 10000 and 20000
  EXPECT_NEAR(link.bandwidth_bytes_per_ms(), 12000.0, 1e-6);
  link.reset();
  EXPECT_TRUE(!link.has_rtt());
}

// Baselines: the engine forces the placement; QUANTA's choice is ignored until policy quanta.
void test_robot_policy() {
  Config cfg;
  sched::CostModel fits;
  follow_fits(fits);
  RobotBrain brain(cfg, fits, /*has_gpu=*/false, {}, 1);
  proto::HelloMsg h;
  h.name = "bot";
  h.local_ms = 20.0f;
  brain.hello(h);
  std::vector<uint8_t> buf;
  const auto px = disc_frame(128, 96, 64, 48, 8);
  std::vector<std::vector<uint8_t>> keep;
  auto placement_of = [&](uint32_t seq) {
    int p = -1;
    for (const auto& d : decode_all(brain.on_frame(frame_msg(buf, px, seq), 0), keep))
      if (d.header.type == proto::MsgType::Placement) p = d.placement.target;
    return p;
  };
  for (int i = 0; i < 20; ++i) brain.on_rtt(1.0);  // fast link: QUANTA would pick the laptop

  brain.set_policy(RobotPolicy::Local);
  EXPECT_TRUE(placement_of(1) == proto::kTargetRobot);
  for (uint32_t s = 2; s < 10; ++s) placement_of(s);
  RobotSnapshot snap;
  brain.fill(snap);
  EXPECT_TRUE(snap.placement == proto::kTargetRobot && snap.policy == RobotPolicy::Local);

  // Offload: laptop at once (no hysteresis wait), and it stays there on a slow link.
  brain.set_policy(RobotPolicy::Offload);
  EXPECT_TRUE(placement_of(10) == proto::kTargetCpu);
  for (int i = 0; i < 100; ++i) brain.on_rtt(300.0);  // misses the deadline: QUANTA would leave
  for (uint32_t s = 11; s < 20; ++s) EXPECT_TRUE(placement_of(s) == -1);  // unchanged: cpu
  brain.fill(snap);
  EXPECT_TRUE(snap.placement == proto::kTargetCpu);

  // Back to QUANTA: the slow link sends it to the robot.
  brain.set_policy(RobotPolicy::Quanta);
  EXPECT_TRUE(placement_of(20) == proto::kTargetRobot);
  EXPECT_TRUE(std::string(robot_policy_name(RobotPolicy::Offload)) == "offload");
  RobotPolicy p;
  EXPECT_TRUE(parse_robot_policy("local", p) && p == RobotPolicy::Local);
  EXPECT_TRUE(!parse_robot_policy("gpu", p));
}

void test_robot_brain() {
  Config cfg;
  sched::CostModel fits;
  follow_fits(fits);
  RobotBrain brain(cfg, fits, /*has_gpu=*/false, {}, 1);
  proto::HelloMsg h;
  h.name = "bot";
  h.watchdog_ms = 200;
  h.local_ms = 20.0f;
  const proto::HelloReply r = brain.hello(h);
  EXPECT_TRUE(r.accepted);

  // No RTT yet: laptop not usable, robot runs it.
  std::vector<uint8_t> buf;
  const auto right = disc_frame(128, 96, 110, 48, 8);
  std::vector<std::vector<uint8_t>> keep;
  auto out = decode_all(brain.on_frame(frame_msg(buf, right, 1), 0), keep);
  bool cmd = false, placement_robot = false;
  for (const auto& d : out) {
    if (d.header.type == proto::MsgType::Command) {
      cmd = true;
      EXPECT_TRUE(d.command.seq_of_frame == 1 && d.command.valid);
      EXPECT_TRUE(d.command.valid_for_ms == 200 && d.command.computed_on == proto::kTargetCpu);
      EXPECT_TRUE(d.command.angular < 0.0f);  // disc on the right: turn right
    }
    if (d.header.type == proto::MsgType::Placement)
      placement_robot = d.placement.target == proto::kTargetRobot;
  }
  EXPECT_TRUE(cmd && placement_robot);

  // Fast link: laptop CPU wins (20 ms onboard vs ~8 ms incl. transfer), after hysteresis.
  for (int i = 0; i < 20; ++i) brain.on_rtt(1.0);
  int to_cpu_at = -1;
  for (uint32_t s = 2; s < 12 && to_cpu_at < 0; ++s) {
    out = decode_all(brain.on_frame(frame_msg(buf, right, s), 0), keep);
    for (const auto& d : out)
      if (d.header.type == proto::MsgType::Placement && d.placement.target == proto::kTargetCpu) {
        to_cpu_at = static_cast<int>(s);
        EXPECT_TRUE(d.placement.t_cpu_ms > 0.0f && d.placement.t_cpu_ms < d.placement.t_robot_ms);
      }
  }
  EXPECT_TRUE(to_cpu_at == 2 + cfg.hysteresis_frames - 1);
  RobotSnapshot snap;
  brain.fill(snap);
  EXPECT_TRUE(snap.placement == proto::kTargetCpu && snap.frames == 1 + (to_cpu_at - 1));

  // Link gets slow (RTT 300 ms): laptop misses the deadline -> robot at once (no hysteresis wait).
  for (int i = 0; i < 100; ++i) brain.on_rtt(300.0);
  out = decode_all(brain.on_sensor(proto::RobotStatus{}, 0), keep);
  bool back_to_robot = false;
  for (const auto& d : out)
    back_to_robot |= d.header.type == proto::MsgType::Placement &&
                     d.placement.target == proto::kTargetRobot;
  EXPECT_TRUE(back_to_robot);

  // Bandwidth comes from the robot's measured offload latency for a frame we processed.
  for (int i = 0; i < 100; ++i) brain.on_rtt(1.0);
  brain.on_frame(frame_msg(buf, right, 40), 0);
  proto::RobotStatus st;
  st.local_ms = 20.0f;
  st.last_offload_seq = 40;
  st.last_offload_ms = 4.0f;
  const double before = brain.link().bandwidth_bytes_per_ms();
  brain.on_sensor(st, 0);
  EXPECT_TRUE(brain.link().bandwidth_bytes_per_ms() != before);

  // RTT steps up (fault injector +100 ms): the window p50 still holds old 1 ms samples, but the
  // newest sample matches the frame's latency, so the step is not mistaken for a slow transfer.
  const double bw_fast = brain.link().bandwidth_bytes_per_ms();
  for (int i = 0; i < 10; ++i) brain.on_rtt(101.0);
  for (uint32_t s = 42; s < 47; ++s) {  // 5 frames: an EMA can't hide a wrong estimate
    brain.on_frame(frame_msg(buf, right, s), 0);
    st.last_offload_seq = s;
    st.last_offload_ms = 104.0f;
    brain.on_sensor(st, 0);
  }
  EXPECT_TRUE(brain.link().bandwidth_bytes_per_ms() > 0.5 * bw_fast);

  // Probe frames are answered with the probe flag set.
  out = decode_all(brain.on_frame(frame_msg(buf, right, 47, true), 0), keep);
  bool probe_reply = false;
  for (const auto& d : out)
    probe_reply |= d.header.type == proto::MsgType::Command && d.command.probe;
  EXPECT_TRUE(probe_reply);

  // Unsupported pixel format: no command, counted.
  proto::FrameMsg jf;
  jf.format = proto::PixelFormat::Jpeg;
  jf.width = 4;
  jf.height = 4;
  const uint8_t junk[3] = {1, 2, 3};
  buf = proto::encode_frame(jf, junk, 3, 50, 1);
  proto::Decoded jd;
  EXPECT_TRUE(proto::decode(buf.data(), buf.size(), jd));
  EXPECT_TRUE(brain.on_frame(jd, 0).empty());
  brain.fill(snap);
  EXPECT_TRUE(snap.bad_frames == 1);
}

// Drives a library robot (real WebSocket) for `ms` at 30 fps.
void run_robot(Robot& r, const std::vector<uint8_t>& img, int ms) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  auto next = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() < end) {
    if (std::chrono::steady_clock::now() >= next) {
      next += std::chrono::milliseconds(33);
      r.process(img.data(), 128, 96);
    } else {
      r.update();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
}

void test_robot_server() {
  Config cfg;
  sched::CostModel fits;
  follow_fits(fits);
  const auto img = disc_frame(128, 96, 64, 48, 8);
  {
    RobotServer server(cfg, fits, false, {}, 17879, "127.0.0.1", "tok");
    std::string err;
    EXPECT_TRUE(server.start(err));
    RobotConfig ca;
    ca.name = "a";
    ca.token = "tok";
    WsTransport ta("ws://127.0.0.1:17879/");
    Robot a(ca, ta, steady_now_us);
    // Onboard detector that takes 20 ms, like a small board: the laptop CPU should win.
    a.fallback([&](const uint8_t* px, int w, int h) {
      const auto t0 = std::chrono::steady_clock::now();
      const DriveCommand c = follow_command(detect_color(px, w, h, ca.target), w, h, ca.follow);
      while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(20)) {
      }
      return c;
    });
    a.begin();
    run_robot(a, img, 2500);
    EXPECT_TRUE(a.linkUp());
    EXPECT_TRUE(a.mode() == Mode::Offload);
    EXPECT_TRUE(a.placement() == proto::kTargetCpu);
    EXPECT_TRUE(a.stats().commands_applied > 10);
    RobotSnapshot s = server.snapshot();
    EXPECT_TRUE(s.connected && s.name == "a" && s.frames > 5 && s.rtt_samples > 3);
    EXPECT_TRUE(s.rtt_p95_ms >= 0.0 && s.rtt_p95_ms < 20.0);  // §6.6 on localhost

    // second_robot_refused
    RobotConfig cb = ca;
    cb.name = "b";
    WsTransport tb("ws://127.0.0.1:17879/");
    Robot b(cb, tb, steady_now_us);
    std::string b_log;
    b.onLog([&](const char* m) { b_log += m; b_log += "\n"; });
    b.begin();
    run_robot(b, img, 600);
    EXPECT_TRUE(!b.linkUp());
    EXPECT_TRUE(b_log.find("another robot is connected") != std::string::npos);
    EXPECT_TRUE(server.snapshot().refused >= 1);
    EXPECT_TRUE(server.snapshot().name == "a");

    // Cut the link: robot falls back to Local within the watchdog (+ one frame).
    server.set_fault(NetFault{0, 0, 0, true});
    run_robot(a, img, 400);
    EXPECT_TRUE(a.mode() == Mode::Local);
    server.set_fault(NetFault{});
    run_robot(a, img, 2500);
    EXPECT_TRUE(a.mode() == Mode::Offload);
    server.stop();
  }
  // token mismatch refused
  {
    RobotServer server(cfg, fits, false, {}, 17880, "127.0.0.1", "right");
    std::string err;
    EXPECT_TRUE(server.start(err));
    RobotConfig c;
    c.token = "wrong";
    WsTransport t("ws://127.0.0.1:17880/");
    Robot r(c, t, steady_now_us);
    std::string log;
    r.onLog([&](const char* m) { log += m; });
    r.begin();
    run_robot(r, img, 600);
    EXPECT_TRUE(!r.linkUp() && log.find("token") != std::string::npos);
    server.stop();
  }
}

}  // namespace

void run_robot_service_tests() {
  test_link_model();
  test_robot_brain();
  test_robot_policy();
  test_robot_server();
}

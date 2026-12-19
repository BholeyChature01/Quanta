#include <deque>
#include <string>
#include <vector>

#include "check.hpp"
#include "images.hpp"
#include "quanta/robot.h"

using namespace quanta;

namespace {

struct FakeTransport : Transport {
  bool up = false;
  bool pongs_itself = false;
  std::deque<std::vector<uint8_t>> inbox;
  std::vector<proto::Decoded> sent;
  std::vector<std::vector<uint8_t>> raw;
  bool connected() override { return up; }
  bool answers_pings() const override { return pongs_itself; }
  bool send(const std::vector<uint8_t>& m) override {
    if (!up) return false;
    raw.push_back(m);
    proto::Decoded d;
    if (proto::decode(m.data(), m.size(), d)) sent.push_back(d);
    return true;
  }
  bool receive(std::vector<uint8_t>& m) override {
    if (inbox.empty()) return false;
    m = std::move(inbox.front());
    inbox.pop_front();
    return true;
  }
};

struct Rig {
  uint64_t now = 1000000;
  FakeTransport tr;
  RobotConfig cfg;
  std::vector<std::string> events;
  bool obstacle = false;
  bool drive_throws = false;
  float last_lin = 0, last_ang = 0;
  Robot robot;
  bool engine_answers = true;
  bool engine_valid = true;
  size_t answered = 0;

  Rig() : robot(cfg, tr, [this] { return now; }) {
    robot.onDrive([this](float l, float a) {
      if (drive_throws) throw 1;
      events.push_back("drive");
      last_lin = l;
      last_ang = a;
    });
    robot.onStop([this] { events.push_back("stop"); });
    robot.obstacle([this] { return obstacle; });
    robot.onLog([this](const char* s) { events.push_back(std::string("log:") + s); });
    robot.begin();
  }
  void connect(uint8_t placement = proto::kTargetCpu) {
    tr.up = true;
    robot.update();
    proto::HelloReply r;
    tr.inbox.push_back(proto::encode_hello_reply(r));
    proto::PlacementMsg p;
    p.target = placement;
    tr.inbox.push_back(proto::encode_placement(p, 1));
    robot.update();
  }
  void answer_frames() {
    for (; answered < tr.sent.size(); ++answered) {
      const proto::Decoded& d = tr.sent[answered];
      if (!engine_answers || d.header.type != proto::MsgType::Frame) continue;
      proto::CommandMsg c;
      c.seq_of_frame = d.header.seq;
      c.linear = 0.2f;
      c.angular = 0.1f;
      c.valid_for_ms = 200;
      c.valid = engine_valid;
      c.probe = d.frame.probe;
      tr.inbox.push_back(proto::encode_command(c, 1, d.header.t_capture));
    }
  }
  void frames(int n, bool ball) {
    const auto img = image_with_disc(128, 96, 64, 48, ball ? 8 : 0);
    for (int i = 0; i < n; ++i) {
      now += 33000;
      robot.process(img.data(), 128, 96);
      answer_frames();
      now += 1000;
      robot.update();
    }
  }
  int count(const std::string& e) const {
    int n = 0;
    for (const auto& x : events) n += x == e;
    return n;
  }
  bool logged(const std::string& part) const {
    for (const auto& x : events)
      if (x.rfind("log:", 0) == 0 && x.find(part) != std::string::npos) return true;
    return false;
  }
  void to_offload() {
    connect();
    frames(40, true);
  }
};

}

void test_robot() {
  {
    Rig r;
    CHECK(r.robot.mode() == Mode::SafeStop);
    CHECK(!r.robot.motorsOn());
  }
  {
    Rig r;
    r.to_offload();
    CHECK(r.robot.mode() == Mode::Offload);
    CHECK(r.robot.motorsOn());
    CHECK_NEAR(r.last_lin, 0.2f, 1e-6f);
    CHECK(r.logged("SafeStop -> Local") && r.logged("Local -> Offload"));
    r.engine_answers = false;
    const size_t before = r.tr.sent.size();
    r.now += 33000;
    const auto img = image_with_disc(128, 96, 64, 48, 8);
    r.robot.process(img.data(), 128, 96);
    r.now += 33000;
    r.robot.process(img.data(), 128, 96);
    int frames_sent = 0;
    for (size_t i = before; i < r.tr.sent.size(); ++i)
      frames_sent += r.tr.sent[i].header.type == proto::MsgType::Frame && !r.tr.sent[i].frame.probe;
    CHECK(frames_sent == 1);
    CHECK(r.robot.stats().frames_in_flight_skipped >= 1);
  }
  {
    Rig r;
    std::vector<std::pair<bool, float>> applied;
    r.robot.onApply([&](uint32_t, bool eng, float ms) { applied.emplace_back(eng, ms); });
    r.frames(8, true);
    CHECK(!applied.empty() && !applied.back().first);
    CHECK(applied.back().second >= 0.0f && applied.back().second < 1.0f);
    applied.clear();
    r.to_offload();
    CHECK(!applied.empty() && applied.back().first);
    CHECK_NEAR(applied.back().second, 1.0f, 1e-3f);
    r.robot.onApply([](uint32_t, bool, float) { throw 1; });
    r.frames(1, true);
    CHECK(!r.robot.motorsOn());
    CHECK(r.logged("apply callback threw"));
  }
  {
    Rig r;
    r.frames(6, true);
    CHECK(r.robot.mode() == Mode::Local);
    CHECK(r.robot.motorsOn());
    r.obstacle = true;
    r.robot.update();
    CHECK(!r.robot.motorsOn());
    CHECK(r.events.back() == "stop" || r.logged("obstacle"));
    r.obstacle = false;
    r.frames(10, false);
    CHECK(r.robot.mode() == Mode::SafeStop);
    CHECK(r.tr.raw.empty());
  }
  {
    Rig r;
    r.to_offload();
    r.engine_answers = false;
    const auto img = image_with_disc(128, 96, 64, 48, 8);
    r.now += 33000;
    r.robot.process(img.data(), 128, 96);
    const proto::Decoded f = r.tr.sent.back();
    CHECK(f.header.type == proto::MsgType::Frame);
    const uint32_t seq = f.header.seq;
    proto::CommandMsg c;
    c.valid = true;
    c.linear = 0.3f;
    c.valid_for_ms = 200;
    c.seq_of_frame = seq - 2;
    const uint32_t old_drops = r.robot.stats().dropped_old_seq;
    r.tr.inbox.push_back(proto::encode_command(c, 2, 0));
    r.robot.update();
    CHECK(r.robot.stats().dropped_old_seq == old_drops + 1);
    r.now += 250000;
    c.seq_of_frame = seq;
    r.tr.inbox.push_back(proto::encode_command(c, 3, r.now));
    const uint32_t exp = r.robot.stats().dropped_expired;
    r.robot.update();
    CHECK(r.robot.stats().dropped_expired == exp + 1);
    CHECK(r.last_lin != 0.3f);
  }
  {
    Rig r;
    r.to_offload();
    r.engine_answers = false;
    r.frames(7, true);
    CHECK(r.robot.mode() == Mode::Local);
    CHECK(r.logged("Offload -> Local"));
    r.frames(8, false);
    CHECK(r.robot.mode() == Mode::SafeStop);
    CHECK(!r.robot.motorsOn());
  }
  {
    Rig r;
    r.drive_throws = true;
    r.frames(6, true);
    size_t log_at = r.events.size();
    for (size_t i = 0; i < r.events.size() && log_at == r.events.size(); ++i)
      if (r.events[i].find("error") != std::string::npos) log_at = i;
    CHECK(log_at > 0 && log_at < r.events.size() && r.events[log_at - 1] == "stop");
    CHECK(r.robot.stats().errors >= 1);
    CHECK(!r.robot.motorsOn());
  }
  {
    Rig r;
    r.to_offload();
    std::vector<Mode> seen;
    r.engine_answers = false;
    for (int i = 0; i < 30; ++i) {
      r.frames(1, false);
      if (seen.empty() || seen.back() != r.robot.mode()) seen.push_back(r.robot.mode());
    }
    CHECK(seen.size() == 3 && seen[0] == Mode::Offload && seen[1] == Mode::Local &&
          seen[2] == Mode::SafeStop);
    CHECK(!r.logged("Offload -> SafeStop"));
    r.frames(4, true);
    CHECK(r.robot.mode() == Mode::SafeStop);
    r.frames(1, true);
    CHECK(r.robot.mode() == Mode::Local);
    r.engine_answers = true;
    r.frames(10, true);
    CHECK(r.robot.mode() == Mode::Local);
    r.frames(20, true);
    CHECK(r.robot.mode() == Mode::Offload);
  }
  {
    Rig r;
    r.to_offload();
    r.obstacle = true;
    r.frames(3, true);
    CHECK(!r.robot.motorsOn());
    CHECK(r.robot.mode() == Mode::Offload);
    r.obstacle = false;
    r.frames(1, true);
    CHECK(r.robot.motorsOn());
    Rig l;
    l.frames(6, true);
    CHECK(l.robot.mode() == Mode::Local && l.robot.motorsOn());
    l.obstacle = true;
    l.frames(1, true);
    CHECK(!l.robot.motorsOn());
  }
  {
    Rig r;
    r.to_offload();
    CHECK(r.robot.motorsOn());
    r.now += 201000;
    r.robot.update();
    CHECK(!r.robot.motorsOn());
  }
  {
    Rig r;
    r.to_offload();
    r.engine_answers = false;
    const auto img = image_with_disc(128, 96, 64, 48, 8);
    r.now += 33000;
    r.robot.process(img.data(), 128, 96);
    proto::CommandMsg c;
    c.seq_of_frame = r.tr.sent.back().header.seq;
    c.valid = true;
    c.linear = 50.0f;
    c.angular = -90.0f;
    c.valid_for_ms = 200;
    r.tr.inbox.push_back(proto::encode_command(c, 4, 0));
    r.robot.update();
    CHECK_NEAR(r.last_lin, r.cfg.follow.max_linear, 1e-6f);
    CHECK_NEAR(r.last_ang, -r.cfg.follow.max_angular, 1e-6f);
  }
  {
    Rig r;
    r.connect(proto::kTargetRobot);
    r.frames(30, true);
    CHECK(r.robot.mode() == Mode::Offload);
    CHECK(r.robot.placement() == proto::kTargetRobot);
    int sensors = 0, probes = 0, frames = 0;
    for (const auto& d : r.tr.sent) {
      sensors += d.header.type == proto::MsgType::Sensor;
      if (d.header.type == proto::MsgType::Frame) (d.frame.probe ? probes : frames)++;
    }
    CHECK(sensors > 15 && probes >= 5 && frames == 0);
    CHECK(r.robot.localMs() >= 0.0f);
  }
  {
    Rig r;
    r.to_offload();
    proto::PlacementMsg p;
    p.target = proto::kTargetRobot;
    r.tr.inbox.push_back(proto::encode_placement(p, 2));
    r.frames(10, true);
    CHECK(r.robot.mode() == Mode::Offload && r.robot.placement() == proto::kTargetRobot);
    CHECK(!r.logged("Offload -> Local"));
    p.target = proto::kTargetCpu;
    r.tr.inbox.push_back(proto::encode_placement(p, 3));
    r.frames(10, true);
    CHECK(r.robot.mode() == Mode::Offload && r.robot.placement() == proto::kTargetCpu);
    CHECK(!r.logged("Offload -> Local"));
  }
  {
    Rig r;
    r.connect();
    r.tr.inbox.push_back(proto::encode_simple(proto::MsgType::Ping, 77, 123456));
    r.robot.update();
    const proto::Decoded& d = r.tr.sent.back();
    CHECK(d.header.type == proto::MsgType::Pong && d.header.seq == 77 && d.header.t_capture == 123456);
  }
  {
    Rig r;
    r.tr.pongs_itself = true;
    r.to_offload();
    proto::PlacementMsg p;
    p.target = proto::kTargetRobot;
    r.tr.inbox.push_back(proto::encode_placement(p, 2));
    r.engine_answers = false;
    const auto img = image_with_disc(128, 96, 64, 48, 8);
    uint32_t ping = 0;
    for (int ms = 0; ms < 3000; ms += 25) {
      r.now += 25000;
      if (ms % 100 == 0) r.tr.inbox.push_back(proto::encode_simple(proto::MsgType::Ping, ++ping, r.now));
      if (ms % 50 == 0) r.robot.process(img.data(), 128, 96);
      else r.robot.update();
    }
    CHECK(r.robot.mode() == Mode::Offload && r.robot.placement() == proto::kTargetRobot);
    CHECK(!r.logged("link lost"));
    int pongs = 0;
    for (const auto& d : r.tr.sent) pongs += d.header.type == proto::MsgType::Pong;
    CHECK(pongs == 0);
  }
  {
    Rig r;
    r.tr.up = true;
    r.robot.update();
    proto::HelloReply no;
    no.accepted = false;
    no.message = "token mismatch";
    r.tr.inbox.push_back(proto::encode_hello_reply(no));
    r.frames(40, true);
    CHECK(r.robot.mode() == Mode::Local && !r.robot.linkUp());
    CHECK(r.logged("token mismatch"));
  }
  {
    Rig r;
    int runs = 0;
    r.robot.fallback([&](const uint8_t* rgb, int w, int h) {
      ++runs;
      return follow_command(detect_color(rgb, w, h, r.cfg.target), w, h, r.cfg.follow);
    });
    r.to_offload();
    CHECK(r.robot.mode() == Mode::Offload);
    runs = 0;
    r.frames(60, true);
    CHECK(r.robot.mode() == Mode::Offload);
    CHECK(runs >= 1 && runs <= 3);
    CHECK(r.robot.localMs() >= 0.0f);
  }
  {
    Rig r;
    r.connect();
    r.tr.inbox.push_back(std::vector<uint8_t>{1, 2, 3});
    r.robot.update();
    CHECK(r.robot.stats().decode_errors == 1);
  }
}

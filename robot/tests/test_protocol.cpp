#include <cstring>
#include <random>
#include <vector>

#include "check.hpp"
#include "quanta/protocol.h"

using namespace quanta::proto;

void test_protocol() {
  // Header layout is fixed by protocol/PROTOCOL.md: 24 bytes, little-endian, magic QNTA.
  RobotStatus st;
  st.mode = 1;
  st.obstacle = 1;
  st.placement = 2;
  st.local_ms = 12.5f;
  st.last_offload_ms = 33.25f;
  st.last_offload_seq = 77;

  {
    HelloMsg h;
    h.name = "bot1";
    h.token = "secret";
    h.watchdog_ms = 200;
    h.target = {250, 10, 20, 60};
    h.follow.max_linear = 0.4f;
    h.follow.min_area_px = 30;
    h.local_ms = 9.0f;
    const auto b = encode_hello(h, 5, 1234567890123ull);
    CHECK(b.size() >= kHeaderSize);
    CHECK(b[0] == 'Q' && b[1] == 'N' && b[2] == 'T' && b[3] == 'A');
    CHECK(b[4] == 1 && b[5] == 0);                       // version 1, LE
    CHECK(b[6] == static_cast<uint8_t>(MsgType::Hello));  // type LE
    Decoded d;
    CHECK(decode(b.data(), b.size(), d));
    CHECK(d.header.type == MsgType::Hello && d.header.seq == 5);
    CHECK(d.header.t_capture == 1234567890123ull);
    CHECK(d.hello.name == "bot1" && d.hello.token == "secret" && d.hello.watchdog_ms == 200);
    CHECK(d.hello.target.r == 250 && d.hello.target.tol == 60);
    CHECK_NEAR(d.hello.follow.max_linear, 0.4f, 1e-6f);
    CHECK(d.hello.follow.min_area_px == 30);
    CHECK_NEAR(d.hello.local_ms, 9.0f, 1e-6f);
  }
  {
    HelloReply r;
    r.accepted = false;
    r.deadline_ms = 100.0f;
    r.message = "token mismatch";
    Decoded d;
    const auto b = encode_hello_reply(r);
    CHECK(decode(b.data(), b.size(), d) && d.header.type == MsgType::Hello && d.is_reply);
    CHECK(!d.reply.accepted && d.reply.message == "token mismatch");
  }
  {
    std::vector<uint8_t> px(128 * 96 * 3, 7);
    FrameMsg f;
    f.status = st;
    f.probe = true;
    f.format = PixelFormat::Rgb888;
    f.width = 128;
    f.height = 96;
    const auto b = encode_frame(f, px.data(), px.size(), 42, 999);
    CHECK(b.size() == kHeaderSize + kFrameFixedSize + px.size());
    Decoded d;
    CHECK(decode(b.data(), b.size(), d));
    CHECK(d.header.type == MsgType::Frame && d.header.seq == 42 && d.header.t_capture == 999);
    CHECK(d.frame.probe && d.frame.width == 128 && d.frame.height == 96);
    CHECK(d.frame.status.last_offload_seq == 77 && d.frame.status.placement == 2);
    CHECK_NEAR(d.frame.status.last_offload_ms, 33.25f, 1e-6f);
    CHECK(d.pixels_size == px.size() && d.pixels[0] == 7);
    // RGB888 size must match width*height*3.
    auto bad = encode_frame(f, px.data(), px.size() - 3, 1, 1);
    CHECK(!decode(bad.data(), bad.size(), d));
  }
  {
    const auto b = encode_sensor(st, 43, 1000);
    Decoded d;
    CHECK(decode(b.data(), b.size(), d) && d.header.type == MsgType::Sensor);
    CHECK(d.sensor.mode == 1 && d.sensor.obstacle == 1);
  }
  {
    CommandMsg c;
    c.seq_of_frame = 42;
    c.linear = 0.3f;
    c.angular = -0.5f;
    c.valid_for_ms = 200;
    c.valid = true;
    c.probe = true;
    c.computed_on = 2;
    const auto b = encode_command(c, 9, 999);
    Decoded d;
    CHECK(decode(b.data(), b.size(), d) && d.header.type == MsgType::Command);
    CHECK(d.command.seq_of_frame == 42 && d.command.valid && d.command.probe);
    CHECK_NEAR(d.command.angular, -0.5f, 1e-6f);
    CHECK(d.command.valid_for_ms == 200 && d.command.computed_on == 2);
  }
  {
    PlacementMsg p;
    p.target = 0;
    p.t_robot_ms = 20.0f;
    p.t_cpu_ms = 8.0f;
    p.t_gpu_ms = -1.0f;
    const auto b = encode_placement(p, 3);
    Decoded d;
    CHECK(decode(b.data(), b.size(), d) && d.header.type == MsgType::Placement);
    CHECK(d.placement.target == 0);
    CHECK_NEAR(d.placement.t_cpu_ms, 8.0f, 1e-6f);
  }
  {
    const auto ping = encode_simple(MsgType::Ping, 11, 5555);
    Decoded d;
    CHECK(decode(ping.data(), ping.size(), d) && d.header.type == MsgType::Ping);
    const auto bye = encode_bye("second robot refused");
    CHECK(decode(bye.data(), bye.size(), d) && d.header.type == MsgType::Bye);
    CHECK(d.bye_reason == "second robot refused");
  }
  // Malformed input is rejected, never read out of bounds.
  {
    const auto b = encode_simple(MsgType::Ping, 1, 1);
    Decoded d;
    CHECK(!decode(b.data(), 10, d));                     // truncated header
    auto m = b;
    m[0] = 'X';
    CHECK(!decode(m.data(), m.size(), d));               // bad magic
    m = b;
    m[4] = 2;
    CHECK(!decode(m.data(), m.size(), d));               // unknown version
    m = b;
    m[20] = 5;
    CHECK(!decode(m.data(), m.size(), d));               // payload_len disagrees
    m = b;
    m[6] = 99;
    CHECK(!decode(m.data(), m.size(), d));               // unknown type
    const auto c = encode_command(CommandMsg{}, 1, 1);
    CHECK(!decode(c.data(), c.size() - 1, d));           // truncated payload
  }
  // codec_fuzz: random bytes and random corruptions of valid messages never crash.
  {
    std::mt19937 rng(42);
    std::vector<uint8_t> px(16 * 16 * 3, 1);
    FrameMsg f;
    f.width = 16;
    f.height = 16;
    const auto valid = encode_frame(f, px.data(), px.size(), 1, 1);
    int accepted = 0;
    for (int i = 0; i < 20000; ++i) {
      std::vector<uint8_t> m;
      if (i % 2) {
        m.resize(rng() % 64);
        for (auto& x : m) x = static_cast<uint8_t>(rng());
      } else {
        m = valid;
        for (int k = 0; k < 4; ++k) m[rng() % m.size()] = static_cast<uint8_t>(rng());
        m.resize(rng() % (m.size() + 1));
      }
      Decoded d;
      accepted += decode(m.data(), m.size(), d);
    }
    std::cout << "[INFO] codec_fuzz: " << accepted << " of 20000 corrupted inputs decoded\n";
  }
}

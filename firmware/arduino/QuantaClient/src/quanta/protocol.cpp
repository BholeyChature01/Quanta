#include "quanta/protocol.h"

#include <string.h>

namespace quanta {
namespace proto {
namespace {

// --- little-endian writer / bounds-checked reader ---
struct W {
  std::vector<uint8_t> b;
  void u8(uint8_t v) { b.push_back(v); }
  void u16(uint16_t v) {
    u8(static_cast<uint8_t>(v));
    u8(static_cast<uint8_t>(v >> 8));
  }
  void u32(uint32_t v) {
    for (int i = 0; i < 4; ++i) u8(static_cast<uint8_t>(v >> (8 * i)));
  }
  void u64(uint64_t v) {
    for (int i = 0; i < 8; ++i) u8(static_cast<uint8_t>(v >> (8 * i)));
  }
  void f32(float v) {
    uint32_t x;
    memcpy(&x, &v, 4);
    u32(x);
  }
  void str(const std::string& s, size_t max) {
    const size_t n = s.size() < max ? s.size() : max;
    u8(static_cast<uint8_t>(n));
    b.insert(b.end(), s.begin(), s.begin() + static_cast<long>(n));
  }
  void bytes(const uint8_t* p, size_t n) { b.insert(b.end(), p, p + n); }
};

struct R {
  const uint8_t* p;
  size_t n, i = 0;
  bool ok = true;
  bool need(size_t k) {
    if (!ok || n - i < k) ok = false;
    return ok;
  }
  uint8_t u8() { return need(1) ? p[i++] : 0; }
  uint16_t u16() {
    if (!need(2)) return 0;
    const uint16_t v = static_cast<uint16_t>(p[i] | (p[i + 1] << 8));
    i += 2;
    return v;
  }
  uint32_t u32() {
    if (!need(4)) return 0;
    uint32_t v = 0;
    for (int k = 0; k < 4; ++k) v |= static_cast<uint32_t>(p[i + k]) << (8 * k);
    i += 4;
    return v;
  }
  uint64_t u64() {
    if (!need(8)) return 0;
    uint64_t v = 0;
    for (int k = 0; k < 8; ++k) v |= static_cast<uint64_t>(p[i + k]) << (8 * k);
    i += 8;
    return v;
  }
  float f32() {
    const uint32_t x = u32();
    float v;
    memcpy(&v, &x, 4);
    return v;
  }
  std::string str(size_t max) {
    const size_t len = u8();
    if (len > max || !need(len)) {
      ok = false;
      return std::string();
    }
    std::string s(reinterpret_cast<const char*>(p + i), len);
    i += len;
    return s;
  }
};

W header(MsgType t, uint32_t seq, uint64_t t_us) {
  W w;
  w.b.reserve(kHeaderSize + 32);
  w.u8('Q');
  w.u8('N');
  w.u8('T');
  w.u8('A');
  w.u16(kVersion);
  w.u16(static_cast<uint16_t>(t));
  w.u32(seq);
  w.u64(t_us);
  w.u32(0);  // payload_len, patched by finish()
  return w;
}

std::vector<uint8_t> finish(W& w) {
  const uint32_t len = static_cast<uint32_t>(w.b.size() - kHeaderSize);
  for (int k = 0; k < 4; ++k) w.b[20 + k] = static_cast<uint8_t>(len >> (8 * k));
  return w.b;
}

void put_status(W& w, const RobotStatus& s) {
  w.u8(s.mode);
  w.u8(s.obstacle);
  w.u8(s.placement);
  w.u8(0);
  w.f32(s.local_ms);
  w.f32(s.last_offload_ms);
  w.u32(s.last_offload_seq);
}

RobotStatus get_status(R& r) {
  RobotStatus s;
  s.mode = r.u8();
  s.obstacle = r.u8();
  s.placement = r.u8();
  r.u8();
  s.local_ms = r.f32();
  s.last_offload_ms = r.f32();
  s.last_offload_seq = r.u32();
  if (s.mode > kModeSafeStop || s.placement > kTargetGpu) r.ok = false;
  return s;
}

}  // namespace

std::vector<uint8_t> encode_hello(const HelloMsg& m, uint32_t seq, uint64_t t_us) {
  W w = header(MsgType::Hello, seq, t_us);
  w.u8(0);  // 0 = robot hello, 1 = engine reply
  w.str(m.name, 32);
  w.str(m.token, 64);
  w.u16(m.watchdog_ms);
  w.u8(m.task);
  w.u8(m.target.r);
  w.u8(m.target.g);
  w.u8(m.target.b);
  w.u8(m.target.tol);
  w.f32(m.follow.max_linear);
  w.f32(m.follow.max_angular);
  w.f32(m.follow.target_area_frac);
  w.u32(m.follow.min_area_px);
  w.f32(m.local_ms);
  return finish(w);
}

std::vector<uint8_t> encode_hello_reply(const HelloReply& m) {
  W w = header(MsgType::Hello, 0, 0);
  w.u8(1);
  w.u8(m.accepted ? 1 : 0);
  w.f32(m.deadline_ms);
  w.str(m.message, 255);
  return finish(w);
}

std::vector<uint8_t> encode_frame(const FrameMsg& m, const uint8_t* pixels, size_t size,
                                  uint32_t seq, uint64_t t_capture_us) {
  W w = header(MsgType::Frame, seq, t_capture_us);
  w.b.reserve(kHeaderSize + kFrameFixedSize + size);
  put_status(w, m.status);
  w.u8(m.probe ? 1 : 0);
  w.u8(static_cast<uint8_t>(m.format));
  w.u16(m.width);
  w.u16(m.height);
  w.u16(0);
  w.bytes(pixels, size);
  return finish(w);
}

std::vector<uint8_t> encode_sensor(const RobotStatus& s, uint32_t seq, uint64_t t_capture_us) {
  W w = header(MsgType::Sensor, seq, t_capture_us);
  put_status(w, s);
  return finish(w);
}

std::vector<uint8_t> encode_command(const CommandMsg& m, uint32_t seq, uint64_t t_capture_us) {
  W w = header(MsgType::Command, seq, t_capture_us);
  w.u32(m.seq_of_frame);
  w.f32(m.linear);
  w.f32(m.angular);
  w.u16(m.valid_for_ms);
  w.u8(static_cast<uint8_t>((m.valid ? 1 : 0) | (m.probe ? 2 : 0)));
  w.u8(m.computed_on);
  return finish(w);
}

std::vector<uint8_t> encode_placement(const PlacementMsg& m, uint32_t seq) {
  W w = header(MsgType::Placement, seq, 0);
  w.u8(m.target);
  w.u8(0);
  w.u8(0);
  w.u8(0);
  w.f32(m.t_robot_ms);
  w.f32(m.t_cpu_ms);
  w.f32(m.t_gpu_ms);
  return finish(w);
}

std::vector<uint8_t> encode_bye(const std::string& reason) {
  W w = header(MsgType::Bye, 0, 0);
  w.str(reason, 255);
  return finish(w);
}

std::vector<uint8_t> encode_simple(MsgType type, uint32_t seq, uint64_t t_us) {
  W w = header(type, seq, t_us);
  return finish(w);
}

bool decode(const uint8_t* data, size_t size, Decoded& out) {
  out = Decoded();
  if (!data || size < kHeaderSize) return false;
  R r{data, size};
  if (r.u8() != 'Q' || r.u8() != 'N' || r.u8() != 'T' || r.u8() != 'A') return false;
  if (r.u16() != kVersion) return false;
  const uint16_t type = r.u16();
  if (type < 1 || type > 8) return false;
  Header& h = out.header;
  h.type = static_cast<MsgType>(type);
  h.seq = r.u32();
  h.t_capture = r.u64();
  h.payload_len = r.u32();
  if (h.payload_len > kMaxPayload || h.payload_len != size - kHeaderSize) return false;

  switch (h.type) {
    case MsgType::Hello: {
      const uint8_t kind = r.u8();
      if (kind == 0) {
        HelloMsg& m = out.hello;
        m.name = r.str(32);
        m.token = r.str(64);
        m.watchdog_ms = r.u16();
        m.task = r.u8();
        m.target.r = r.u8();
        m.target.g = r.u8();
        m.target.b = r.u8();
        m.target.tol = r.u8();
        m.follow.max_linear = r.f32();
        m.follow.max_angular = r.f32();
        m.follow.target_area_frac = r.f32();
        m.follow.min_area_px = r.u32();
        m.local_ms = r.f32();
      } else if (kind == 1) {
        out.is_reply = true;
        out.reply.accepted = r.u8() != 0;
        out.reply.deadline_ms = r.f32();
        out.reply.message = r.str(255);
      } else {
        return false;
      }
      break;
    }
    case MsgType::Frame: {
      FrameMsg& f = out.frame;
      f.status = get_status(r);
      f.probe = r.u8() != 0;
      const uint8_t fmt = r.u8();
      f.width = r.u16();
      f.height = r.u16();
      r.u16();
      if (!r.ok) return false;
      if (fmt != static_cast<uint8_t>(PixelFormat::Rgb888) &&
          fmt != static_cast<uint8_t>(PixelFormat::Jpeg))
        return false;
      f.format = static_cast<PixelFormat>(fmt);
      out.pixels = data + r.i;
      out.pixels_size = size - r.i;
      r.i = size;
      if (f.width == 0 || f.height == 0) return false;
      if (f.format == PixelFormat::Rgb888 &&
          out.pixels_size != static_cast<size_t>(f.width) * f.height * 3)
        return false;
      if (f.format == PixelFormat::Jpeg && out.pixels_size == 0) return false;
      break;
    }
    case MsgType::Sensor:
      out.sensor = get_status(r);
      break;
    case MsgType::Command: {
      CommandMsg& c = out.command;
      c.seq_of_frame = r.u32();
      c.linear = r.f32();
      c.angular = r.f32();
      c.valid_for_ms = r.u16();
      const uint8_t flags = r.u8();
      c.valid = (flags & 1) != 0;
      c.probe = (flags & 2) != 0;
      c.computed_on = r.u8();
      if (c.computed_on > kTargetGpu || c.linear != c.linear || c.angular != c.angular)
        return false;  // NaN velocities are never valid
      break;
    }
    case MsgType::Placement: {
      PlacementMsg& p = out.placement;
      p.target = r.u8();
      r.u8();
      r.u8();
      r.u8();
      p.t_robot_ms = r.f32();
      p.t_cpu_ms = r.f32();
      p.t_gpu_ms = r.f32();
      if (p.target > kTargetGpu) return false;
      break;
    }
    case MsgType::Bye:
      out.bye_reason = r.str(255);
      break;
    case MsgType::Ping:
    case MsgType::Pong:
      break;
  }
  return r.ok && r.i == size;
}

}  // namespace proto
}  // namespace quanta

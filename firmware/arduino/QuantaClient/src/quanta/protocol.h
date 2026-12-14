// QUANTA robot link protocol, version 1 (protocol/PROTOCOL.md, CLAUDE.md §7).
// Portable: no OS, no exceptions. Shared by the robot library, the Arduino library and the engine.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace quanta {
namespace proto {

constexpr uint16_t kVersion = 1;
constexpr size_t kHeaderSize = 24;
constexpr size_t kStatusSize = 16;
constexpr size_t kFrameFixedSize = kStatusSize + 8;  // status + probe, format, w, h, reserved
constexpr uint32_t kMaxPayload = 4u * 1024u * 1024u;

enum class MsgType : uint16_t {
  Hello = 1,
  Frame = 2,
  Sensor = 3,
  Command = 4,
  Ping = 5,
  Pong = 6,
  Placement = 7,
  Bye = 8,
};

enum class PixelFormat : uint8_t { Rgb888 = 1, Jpeg = 2 };

/// Robot modes (CLAUDE.md §8 rule 5).
enum ModeCode : uint8_t { kModeOffload = 0, kModeLocal = 1, kModeSafeStop = 2 };
/// Placement targets on the wire (same numbers as the engine's Target enum).
enum TargetCode : uint8_t { kTargetRobot = 0, kTargetCpu = 1, kTargetGpu = 2 };

struct Header {
  MsgType type = MsgType::Ping;
  uint32_t seq = 0;
  uint64_t t_capture = 0;  // robot µs for FRAME/SENSOR/PONG-of-robot; sender's clock otherwise
  uint32_t payload_len = 0;
};

/// Robot state carried on every FRAME and SENSOR.
struct RobotStatus {
  uint8_t mode = kModeOffload;
  uint8_t obstacle = 0;
  uint8_t placement = kTargetCpu;  // placement the robot is currently following
  float local_ms = -1.0f;          // EMA of the on-robot fallback compute time (-1 unknown)
  float last_offload_ms = -1.0f;   // capture -> command received, last offloaded frame (-1 none)
  uint32_t last_offload_seq = 0;   // frame that last_offload_ms belongs to
};

struct ColorTarget {
  uint8_t r = 220, g = 30, b = 30;  // colour to follow
  uint8_t tol = 60;                 // max per-channel distance
};

struct FollowParams {
  float max_linear = 0.5f;        // m/s
  float max_angular = 1.5f;       // rad/s
  float target_area_frac = 0.08f; // blob area (fraction of frame) at which the robot stops
  uint32_t min_area_px = 20;      // smaller blobs = no target
};

/// Robot -> engine HELLO.
struct HelloMsg {
  std::string name;   // <= 32 bytes
  std::string token;  // <= 64 bytes, "" = none
  uint16_t watchdog_ms = 200;
  uint8_t task = 1;   // 1 = follow
  ColorTarget target;
  FollowParams follow;
  float local_ms = -1.0f;
};

/// Engine -> robot HELLO (reply).
struct HelloReply {
  bool accepted = true;
  float deadline_ms = 100.0f;
  std::string message;  // reason when refused
};

struct FrameMsg {
  RobotStatus status;
  bool probe = false;  // sent to measure the laptop path; its command is not applied
  PixelFormat format = PixelFormat::Rgb888;
  uint16_t width = 0, height = 0;
};

struct CommandMsg {
  uint32_t seq_of_frame = 0;
  float linear = 0.0f, angular = 0.0f;
  uint16_t valid_for_ms = 0;
  bool valid = false;  // false = no command could be produced (e.g. no target in view)
  bool probe = false;  // reply to a probe frame
  uint8_t computed_on = kTargetCpu;
};

struct PlacementMsg {
  uint8_t target = kTargetCpu;
  float t_robot_ms = -1.0f, t_cpu_ms = -1.0f, t_gpu_ms = -1.0f;  // predicted T_d, -1 unknown
};

/// Result of decode(). Only the member matching header.type is filled. Pixel data points into
/// the decoded buffer (valid while that buffer lives).
struct Decoded {
  Header header;
  bool is_reply = false;  // HELLO from the engine
  HelloMsg hello;
  HelloReply reply;
  FrameMsg frame;
  const uint8_t* pixels = nullptr;
  size_t pixels_size = 0;
  RobotStatus sensor;
  CommandMsg command;
  PlacementMsg placement;
  std::string bye_reason;
};

std::vector<uint8_t> encode_hello(const HelloMsg& m, uint32_t seq, uint64_t t_us);
std::vector<uint8_t> encode_hello_reply(const HelloReply& m);
std::vector<uint8_t> encode_frame(const FrameMsg& m, const uint8_t* pixels, size_t size,
                                  uint32_t seq, uint64_t t_capture_us);
std::vector<uint8_t> encode_sensor(const RobotStatus& s, uint32_t seq, uint64_t t_capture_us);
std::vector<uint8_t> encode_command(const CommandMsg& m, uint32_t seq, uint64_t t_capture_us);
std::vector<uint8_t> encode_placement(const PlacementMsg& m, uint32_t seq);
std::vector<uint8_t> encode_bye(const std::string& reason);
/// PING / PONG (no payload).
std::vector<uint8_t> encode_simple(MsgType type, uint32_t seq, uint64_t t_us);

/// Validates and decodes one message. Returns false for anything malformed (never reads out of
/// bounds).
bool decode(const uint8_t* data, size_t size, Decoded& out);

}  // namespace proto
}  // namespace quanta

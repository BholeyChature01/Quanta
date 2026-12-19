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
constexpr size_t kFrameFixedSize = kStatusSize + 8;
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

enum ModeCode : uint8_t { kModeOffload = 0, kModeLocal = 1, kModeSafeStop = 2 };
enum TargetCode : uint8_t { kTargetRobot = 0, kTargetCpu = 1, kTargetGpu = 2 };

struct Header {
  MsgType type = MsgType::Ping;
  uint32_t seq = 0;
  uint64_t t_capture = 0;
  uint32_t payload_len = 0;
};

struct RobotStatus {
  uint8_t mode = kModeOffload;
  uint8_t obstacle = 0;
  uint8_t placement = kTargetCpu;
  float local_ms = -1.0f;
  float last_offload_ms = -1.0f;
  uint32_t last_offload_seq = 0;
};

struct ColorTarget {
  uint8_t r = 220, g = 30, b = 30;
  uint8_t tol = 60;
};

struct FollowParams {
  float max_linear = 0.5f;
  float max_angular = 1.5f;
  float target_area_frac = 0.08f;
  uint32_t min_area_px = 20;
};

struct HelloMsg {
  std::string name;
  std::string token;
  uint16_t watchdog_ms = 200;
  uint8_t task = 1;
  ColorTarget target;
  FollowParams follow;
  float local_ms = -1.0f;
};

struct HelloReply {
  bool accepted = true;
  float deadline_ms = 100.0f;
  std::string message;
};

struct FrameMsg {
  RobotStatus status;
  bool probe = false;
  PixelFormat format = PixelFormat::Rgb888;
  uint16_t width = 0, height = 0;
};

struct CommandMsg {
  uint32_t seq_of_frame = 0;
  float linear = 0.0f, angular = 0.0f;
  uint16_t valid_for_ms = 0;
  bool valid = false;
  bool probe = false;
  uint8_t computed_on = kTargetCpu;
};

struct PlacementMsg {
  uint8_t target = kTargetCpu;
  float t_robot_ms = -1.0f, t_cpu_ms = -1.0f, t_gpu_ms = -1.0f;
};

struct Decoded {
  Header header;
  bool is_reply = false;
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
std::vector<uint8_t> encode_simple(MsgType type, uint32_t seq, uint64_t t_us);

bool decode(const uint8_t* data, size_t size, Decoded& out);

}
}

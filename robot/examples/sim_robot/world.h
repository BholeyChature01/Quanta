#pragma once

#include <stdint.h>

#include <vector>

namespace quanta {
namespace sim {

struct Pose {
  double x = 0, y = 0, th = 0;
};
struct Point {
  double x = 0, y = 0;
};

class World {
 public:
  static constexpr int kW = 128, kH = 96;
  static constexpr double kHalf = 2.0;
  static constexpr double kRobotR = 0.12;
  static constexpr double kBallR = 0.10;
  static constexpr double kFovDeg = 60.0;
  static constexpr double kCamH = 0.15;

  Pose robot;
  Point ball{1.0, 0.0};
  bool ball_visible = true;

  void set_drive(float linear, float angular) {
    lin_ = linear;
    ang_ = angular;
  }
  void step_robot(double dt);
  void step_ball(double t);
  void render(std::vector<uint8_t>& rgb) const;
  double range_m() const;
  double ball_distance() const;
  double ball_bearing_deg() const;

 private:
  float lin_ = 0, ang_ = 0;
};

}
}

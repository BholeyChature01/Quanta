// Simulated world for testing QUANTA without hardware: a square arena, a differential-drive robot,
// a red ball moving on a figure-eight, a 128x96 pinhole camera and a forward range sensor.
#pragma once

#include <stdint.h>

#include <vector>

namespace quanta {
namespace sim {

struct Pose {
  double x = 0, y = 0, th = 0;  // metres, radians (th = 0 faces +x, positive = counter-clockwise)
};
struct Point {
  double x = 0, y = 0;
};

class World {
 public:
  static constexpr int kW = 128, kH = 96;       // camera resolution (RGB888, 36 KB per frame)
  static constexpr double kHalf = 2.0;           // arena spans [-2, 2] m on both axes
  static constexpr double kRobotR = 0.12;        // robot radius, m
  static constexpr double kBallR = 0.10;         // ball radius, m
  static constexpr double kFovDeg = 60.0;        // horizontal field of view
  static constexpr double kCamH = 0.15;          // camera height above the floor, m

  Pose robot;
  Point ball{1.0, 0.0};
  bool ball_visible = true;

  void set_drive(float linear, float angular) {
    lin_ = linear;
    ang_ = angular;
  }
  void step_robot(double dt);
  /// Ball on a slow figure-eight (period ~40 s) around the arena centre.
  void step_ball(double t);
  void render(std::vector<uint8_t>& rgb) const;
  /// Distance from the robot's front to the wall straight ahead.
  double range_m() const;
  double ball_distance() const;
  /// Ball bearing relative to the robot's heading, degrees in [-180, 180] (0 = dead ahead).
  double ball_bearing_deg() const;

 private:
  float lin_ = 0, ang_ = 0;
};

}  // namespace sim
}  // namespace quanta

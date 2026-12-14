#include "world.h"

#include <algorithm>
#include <cmath>

namespace quanta {
namespace sim {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

void World::step_robot(double dt) {
  robot.th += ang_ * dt;
  robot.x += lin_ * std::cos(robot.th) * dt;
  robot.y += lin_ * std::sin(robot.th) * dt;
  const double lim = kHalf - kRobotR;  // walls are solid
  robot.x = std::clamp(robot.x, -lim, lim);
  robot.y = std::clamp(robot.y, -lim, lim);
}

void World::step_ball(double t) {
  const double w = 2.0 * kPi / 40.0;
  ball.x = 1.2 * std::sin(w * t);
  ball.y = 0.8 * std::sin(2.0 * w * t);
}

double World::range_m() const {
  const double c = std::cos(robot.th), s = std::sin(robot.th);
  double best = 1e9;
  if (c > 1e-9) best = std::min(best, (kHalf - robot.x) / c);
  if (c < -1e-9) best = std::min(best, (-kHalf - robot.x) / c);
  if (s > 1e-9) best = std::min(best, (kHalf - robot.y) / s);
  if (s < -1e-9) best = std::min(best, (-kHalf - robot.y) / s);
  return best;
}

double World::ball_distance() const { return std::hypot(ball.x - robot.x, ball.y - robot.y); }

double World::ball_bearing_deg() const {
  const double d = std::atan2(ball.y - robot.y, ball.x - robot.x) - robot.th;
  return std::atan2(std::sin(d), std::cos(d)) * 180.0 / kPi;  // wrapped
}

void World::render(std::vector<uint8_t>& rgb) const {
  rgb.assign(static_cast<size_t>(kW) * kH * 3, 0);
  const double f = (kW / 2.0) / std::tan(kFovDeg * kPi / 360.0);  // focal length, px
  const double cx = (kW - 1) / 2.0, cy = (kH - 1) / 2.0;
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x) {
      uint8_t* p = &rgb[(static_cast<size_t>(y) * kW + x) * 3];
      const bool floor = y > cy;
      p[0] = static_cast<uint8_t>(floor ? 70 + y / 4 : 150);  // grey-green floor, pale walls
      p[1] = static_cast<uint8_t>(floor ? 110 + y / 3 : 160);
      p[2] = static_cast<uint8_t>(floor ? 60 : 170);
    }
  if (!ball_visible) return;
  const double dx = ball.x - robot.x, dy = ball.y - robot.y;
  const double c = std::cos(robot.th), s = std::sin(robot.th);
  const double fwd = c * dx + s * dy, left = -s * dx + c * dy;
  if (fwd < 0.05) return;  // behind the camera
  const double u = cx - f * left / fwd;                 // left of the robot = left in the image
  const double v = cy + f * (kCamH - kBallR) / fwd;     // ball centre is kBallR above the floor
  const double r = f * kBallR / fwd;
  const int x0 = std::max(0, static_cast<int>(u - r) - 1), x1 = std::min(kW - 1, static_cast<int>(u + r) + 1);
  const int y0 = std::max(0, static_cast<int>(v - r) - 1), y1 = std::min(kH - 1, static_cast<int>(v + r) + 1);
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x)
      if ((x - u) * (x - u) + (y - v) * (y - v) <= r * r) {
        uint8_t* p = &rgb[(static_cast<size_t>(y) * kW + x) * 3];
        p[0] = 225;
        p[1] = 30;
        p[2] = 35;
      }
}

}  // namespace sim
}  // namespace quanta

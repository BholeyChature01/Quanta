#include "check.hpp"
#include "quanta/follow.h"
#include "world.h"

using namespace quanta;

void test_world() {
  sim::World w;
  w.robot = {0.0, 0.0, 0.0};
  w.ball = {1.0, 0.0};
  std::vector<uint8_t> img;
  w.render(img);
  CHECK(img.size() == static_cast<size_t>(sim::World::kW) * sim::World::kH * 3);
  Blob b = detect_color(img.data(), sim::World::kW, sim::World::kH, proto::ColorTarget{});
  CHECK(b.count > 20);
  CHECK_NEAR(b.cx(), (sim::World::kW - 1) / 2.0f, 1.5f);
  // Ball to the left of the robot: appears left in the image, follower turns left.
  w.ball = {1.0, 0.3};
  w.render(img);
  b = detect_color(img.data(), sim::World::kW, sim::World::kH, proto::ColorTarget{});
  CHECK(b.count > 20 && b.cx() < 40.0f);
  CHECK(follow_command(b, sim::World::kW, sim::World::kH, proto::FollowParams{}).angular > 0.0f);
  // Ball behind: not visible.
  w.ball = {-1.0, 0.0};
  w.render(img);
  CHECK(detect_color(img.data(), sim::World::kW, sim::World::kH, proto::ColorTarget{}).count == 0);
  // Pose integration: 0.5 m/s for 1 s along +x.
  w.robot = {0.0, 0.0, 0.0};
  w.set_drive(0.5f, 0.0f);
  for (int i = 0; i < 100; ++i) w.step_robot(0.01);
  CHECK_NEAR(w.robot.x, 0.5, 1e-6);
  // Turning: 1 rad/s for 1 s.
  w.set_drive(0.0f, 1.0f);
  for (int i = 0; i < 100; ++i) w.step_robot(0.01);
  CHECK_NEAR(w.robot.th, 1.0, 1e-6);
  // Range sensor: facing the +x wall from 0.3 m away.
  w.robot = {sim::World::kHalf - 0.3, 0.0, 0.0};
  CHECK_NEAR(w.range_m(), 0.3, 1e-6);
  // Robot cannot drive through the wall.
  w.set_drive(0.5f, 0.0f);
  for (int i = 0; i < 200; ++i) w.step_robot(0.01);
  CHECK(w.robot.x <= sim::World::kHalf - sim::World::kRobotR + 1e-9);
  // Stop.
  w.set_drive(0.0f, 0.0f);
  const double x = w.robot.x;
  w.step_robot(0.1);
  CHECK(w.robot.x == x);
}

#include <vector>

#include "check.hpp"
#include "images.hpp"
#include "quanta/follow.h"

using namespace quanta;


void test_follow() {
  const int w = 128, h = 96;
  proto::ColorTarget red;  // default 220,30,30 tol 60
  proto::FollowParams fp;

  // Centre disc: centroid in the middle, no turn, drives forward (small blob).
  auto img = image_with_disc(w, h, 64, 48, 6);
  Blob b = detect_color(img.data(), w, h, red);
  CHECK(b.count > 100 && b.count < 130);
  CHECK_NEAR(b.cx(), 64.0f, 0.5f);
  CHECK_NEAR(b.cy(), 48.0f, 0.5f);
  DriveCommand c = follow_command(b, w, h, fp);
  CHECK(c.valid);
  CHECK_NEAR(c.angular, 0.0f, 0.05f);
  CHECK(c.linear > 0.3f && c.linear <= fp.max_linear);

  // Disc on the right: turn right (negative angular = clockwise).
  img = image_with_disc(w, h, 110, 48, 6);
  c = follow_command(detect_color(img.data(), w, h, red), w, h, fp);
  CHECK(c.valid && c.angular < -0.8f);
  // Disc on the left: turn left.
  img = image_with_disc(w, h, 15, 48, 6);
  c = follow_command(detect_color(img.data(), w, h, red), w, h, fp);
  CHECK(c.valid && c.angular > 0.8f);

  // Big disc (close): area >= target_area_frac -> stop moving forward.
  img = image_with_disc(w, h, 64, 48, 30);
  c = follow_command(detect_color(img.data(), w, h, red), w, h, fp);
  CHECK(c.valid && c.linear == 0.0f);

  // No disc: no command.
  img = image_with_disc(w, h, 64, 48, 0);
  b = detect_color(img.data(), w, h, red);
  CHECK(b.count <= 1);
  CHECK(!follow_command(b, w, h, fp).valid);

  // Rows split: detect over row ranges and merge equals whole-image detect (engine uses this).
  img = image_with_disc(w, h, 40, 30, 10);
  Blob whole = detect_color(img.data(), w, h, red);
  Blob top = detect_color_rows(img.data(), w, red, 0, 50);
  Blob bottom = detect_color_rows(img.data(), w, red, 50, h);
  top.merge(bottom);
  CHECK(top.count == whole.count && top.sum_x == whole.sum_x && top.sum_y == whole.sum_y);
}

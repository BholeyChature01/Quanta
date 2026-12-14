// Built-in "follow" task: find a coloured target in an RGB888 frame and steer towards it.
// The robot runs it single-threaded as its onboard fallback; the engine runs the same detector with
// OpenMP / CUDA (integer sums, so every implementation gives identical results).
#pragma once

#include <stdint.h>

#include "quanta/protocol.h"

namespace quanta {

struct Blob {
  uint32_t count = 0;  // matching pixels
  uint64_t sum_x = 0, sum_y = 0;
  float cx() const { return count ? static_cast<float>(sum_x) / count : 0.0f; }
  float cy() const { return count ? static_cast<float>(sum_y) / count : 0.0f; }
  void merge(const Blob& o) {
    count += o.count;
    sum_x += o.sum_x;
    sum_y += o.sum_y;
  }
};

struct DriveCommand {
  bool valid = false;  // false = no target in view
  float linear = 0.0f, angular = 0.0f;
};

inline bool color_match(const uint8_t* p, const proto::ColorTarget& t) {
  const int dr = p[0] - t.r, dg = p[1] - t.g, db = p[2] - t.b;
  return (dr < 0 ? -dr : dr) <= t.tol && (dg < 0 ? -dg : dg) <= t.tol &&
         (db < 0 ? -db : db) <= t.tol;
}

/// Rows [y0, y1) of a w-wide RGB888 image.
Blob detect_color_rows(const uint8_t* rgb, int w, const proto::ColorTarget& t, int y0, int y1);
inline Blob detect_color(const uint8_t* rgb, int w, int h, const proto::ColorTarget& t) {
  return detect_color_rows(rgb, w, t, 0, h);
}

/// Turn towards the blob (positive angular = counter-clockwise / left), slow down as it grows,
/// stop forward motion once it covers target_area_frac of the frame.
DriveCommand follow_command(const Blob& b, int w, int h, const proto::FollowParams& p);

}  // namespace quanta

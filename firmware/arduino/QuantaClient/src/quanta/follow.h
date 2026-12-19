#pragma once

#include <stdint.h>

#include "quanta/protocol.h"

namespace quanta {

struct Blob {
  uint32_t count = 0;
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
  bool valid = false;
  float linear = 0.0f, angular = 0.0f;
};

inline bool color_match(const uint8_t* p, const proto::ColorTarget& t) {
  const int dr = p[0] - t.r, dg = p[1] - t.g, db = p[2] - t.b;
  return (dr < 0 ? -dr : dr) <= t.tol && (dg < 0 ? -dg : dg) <= t.tol &&
         (db < 0 ? -db : db) <= t.tol;
}

Blob detect_color_rows(const uint8_t* rgb, int w, const proto::ColorTarget& t, int y0, int y1);
inline Blob detect_color(const uint8_t* rgb, int w, int h, const proto::ColorTarget& t) {
  return detect_color_rows(rgb, w, t, 0, h);
}

DriveCommand follow_command(const Blob& b, int w, int h, const proto::FollowParams& p);

}

#include "quanta/follow.h"

namespace quanta {

Blob detect_color_rows(const uint8_t* rgb, int w, const proto::ColorTarget& t, int y0, int y1) {
  Blob b;
  for (int y = y0; y < y1; ++y) {
    const uint8_t* row = rgb + static_cast<size_t>(y) * w * 3;
    uint32_t n = 0;
    uint64_t sx = 0;
    for (int x = 0; x < w; ++x) {
      if (color_match(row + x * 3, t)) {
        ++n;
        sx += static_cast<uint64_t>(x);
      }
    }
    b.count += n;
    b.sum_x += sx;
    b.sum_y += static_cast<uint64_t>(n) * static_cast<uint64_t>(y);
  }
  return b;
}

DriveCommand follow_command(const Blob& b, int w, int h, const proto::FollowParams& p) {
  DriveCommand c;
  if (w <= 0 || h <= 0 || b.count < p.min_area_px) return c;
  c.valid = true;
  float off = (b.cx() - 0.5f * (w - 1)) / (0.5f * w);  // -1 left .. +1 right
  if (off > 1.0f) off = 1.0f;
  if (off < -1.0f) off = -1.0f;
  c.angular = -off * p.max_angular;
  const float area = static_cast<float>(b.count) / (static_cast<float>(w) * h);
  float speed = p.target_area_frac > 0.0f ? 1.0f - area / p.target_area_frac : 0.0f;
  if (speed < 0.0f) speed = 0.0f;
  // Turn first, then drive: less forward speed while the target is far off-centre.
  const float centred = 1.0f - (off < 0 ? -off : off);
  c.linear = p.max_linear * speed * (0.3f + 0.7f * centred);
  return c;
}

}  // namespace quanta

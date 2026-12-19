#pragma once
#include <cstdint>
#include <vector>

inline std::vector<uint8_t> image_with_disc(int w, int h, int cx, int cy, int r) {
  std::vector<uint8_t> img(static_cast<size_t>(w) * h * 3);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      uint8_t* p = &img[(static_cast<size_t>(y) * w + x) * 3];
      const bool in = r > 0 && (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
      p[0] = in ? 230 : 40;
      p[1] = in ? 25 : 120;
      p[2] = in ? 30 : 60;
    }
  return img;
}

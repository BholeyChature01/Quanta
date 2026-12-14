// "follow" task on the laptop: colour-blob detection over an RGB888 frame from the robot.
// Same match rule as the robot library (quanta/follow.h), integer sums, so CPU, GPU and robot
// results are identical.
#include <omp.h>

#include <algorithm>
#include <chrono>
#include <cmath>

#include "quanta/follow.h"
#include "quanta/workload.hpp"

namespace quanta {

#if QUANTA_HAS_CUDA
WorkloadResult run_follow_cuda(const WorkloadInput& input, WorkloadOutput& output);
#endif

namespace {

class FollowWorkload final : public Workload {
 public:
  std::string name() const override { return "follow"; }
  std::string unit_name() const override { return "pixels"; }

  size_t size_units(const WorkloadInput& in) const override {
    return static_cast<size_t>(in.width) * static_cast<size_t>(in.height);
  }

  WorkloadInput make_input(size_t size_param) const override {
    // 4:3 frame of ~size_param pixels (12288 -> 128x96, the simulated robot's camera).
    int w = static_cast<int>(std::round(std::sqrt(static_cast<double>(size_param) * 4.0 / 3.0)));
    w = std::max(16, (w / 16) * 16);
    const int h = std::max(12, static_cast<int>(std::round(static_cast<double>(size_param) / w)));
    WorkloadInput in;
    in.width = w;
    in.height = h;
    in.image.resize(static_cast<size_t>(w) * h * 3);
    const int cx = w * 3 / 5, cy = h * 9 / 20, r = std::max(4, h / 6);
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        uint8_t* p = &in.image[(static_cast<size_t>(y) * w + x) * 3];
        const bool disc = (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
        const bool speck = (x * 31 + y * 17) % 997 == 0;  // scattered matches far from the disc
        if (disc || speck) {
          p[0] = static_cast<uint8_t>(225 + ((x ^ y) & 7));
          p[1] = static_cast<uint8_t>(20 + (x & 15));
          p[2] = static_cast<uint8_t>(25 + (y & 15));
        } else {  // red channel <= 127 never matches the default target (220 +- 60)
          p[0] = static_cast<uint8_t>((x * 3 + y * 5) & 0x7F);
          p[1] = static_cast<uint8_t>(100 + ((x ^ y) & 63));
          p[2] = static_cast<uint8_t>((x * y) & 0xFF);
        }
      }
    }
    return in;
  }

  std::vector<size_t> default_sweep() const override {
    return {12288, 19200, 32768, 65536, 131072, 262144, 524288, 1048576, 2097152};
  }

  WorkloadResult run_cpu(const WorkloadInput& in, WorkloadOutput& out, int num_threads) override {
    const int w = in.width, h = in.height;
    const uint8_t* src = in.image.data();
    const proto::ColorTarget t = in.color;
    const auto t0 = std::chrono::steady_clock::now();
    unsigned long long count = 0, sx = 0, sy = 0;
    omp_set_num_threads(std::max(1, num_threads));
#pragma omp parallel for schedule(static) reduction(+ : count, sx, sy)
    for (int y = 0; y < h; ++y) {
      const uint8_t* row = src + static_cast<size_t>(y) * w * 3;
      unsigned long long n = 0, rx = 0;
      for (int x = 0; x < w; ++x) {
        if (color_match(row + x * 3, t)) {
          ++n;
          rx += static_cast<unsigned long long>(x);
        }
      }
      count += n;
      sx += rx;
      sy += n * static_cast<unsigned long long>(y);
    }
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    out.blob_count = count;
    out.blob_sum_x = sx;
    out.blob_sum_y = sy;
    return WorkloadResult{0.0, ms, 0.0, ms, true};
  }

  WorkloadResult run_gpu(const WorkloadInput& in, WorkloadOutput& out) override {
#if QUANTA_HAS_CUDA
    return run_follow_cuda(in, out);
#else
    (void)in;
    (void)out;
    return WorkloadResult{0.0, 0.0, 0.0, 0.0, false};
#endif
  }

  bool outputs_match(const WorkloadOutput& a, const WorkloadOutput& b) const override {
    return a.blob_count == b.blob_count && a.blob_sum_x == b.blob_sum_x &&
           a.blob_sum_y == b.blob_sum_y;
  }
};

}  // namespace

std::unique_ptr<Workload> make_follow_workload() { return std::make_unique<FollowWorkload>(); }

}  // namespace quanta

#include "quanta/workload.hpp"

#include <omp.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

namespace quanta {

#if QUANTA_HAS_CUDA
WorkloadResult run_blur_cuda(const WorkloadInput& input, WorkloadOutput& output);
#endif

namespace {

constexpr int kGauss5x5[5][5] = {
    {1, 4, 6, 4, 1},
    {4, 16, 24, 16, 4},
    {6, 24, 36, 24, 6},
    {4, 16, 24, 16, 4},
    {1, 4, 6, 4, 1},
};

class BlurWorkload final : public Workload {
 public:
  std::string name() const override { return "blur"; }
  std::string unit_name() const override { return "pixels"; }

  size_t size_units(const WorkloadInput& input) const override {
    return static_cast<size_t>(input.width) * static_cast<size_t>(input.height);
  }

  WorkloadInput make_input(size_t size_param) const override {
    int w = 160;
    int h = 120;
    if (size_param <= 19200) {
      w = 160;
      h = 120;
    } else if (size_param >= 8294400) {
      w = 3840;
      h = 2160;
    } else {
      const double aspect = 4.0 / 3.0;
      w = static_cast<int>(std::round(std::sqrt(static_cast<double>(size_param) * aspect)));
      w = std::max(16, (w / 16) * 16);
      h = std::max(16, static_cast<int>(std::round(static_cast<double>(size_param) / w)));
    }
    WorkloadInput in;
    in.width = w;
    in.height = h;
    in.image.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        in.image[static_cast<size_t>(y) * w + x] =
            static_cast<uint8_t>((x * 7 + y * 13 + ((x ^ y) & 31)) & 0xFF);
      }
    }
    return in;
  }

  std::vector<size_t> default_sweep() const override {
    return {
        19200,
        32768,
        65536,
        131072,
        262144,
        524288,
        1048576,
        2097152,
        4194304,
        8294400,
    };
  }

  WorkloadResult run_cpu(const WorkloadInput& input, WorkloadOutput& output,
                         int num_threads) override {
    const int w = input.width;
    const int h = input.height;
    output.image.resize(static_cast<size_t>(w) * static_cast<size_t>(h));

    const uint8_t* src = input.image.data();
    uint8_t* dst = output.image.data();

    const auto t0 = std::chrono::steady_clock::now();

    omp_set_num_threads(std::max(1, num_threads));
#pragma omp parallel for schedule(static)
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        int sum = 0;
        for (int ky = -2; ky <= 2; ++ky) {
          const int sy = std::clamp(y + ky, 0, h - 1);
          const uint8_t* row = src + static_cast<size_t>(sy) * w;
          const int* krow = kGauss5x5[ky + 2];
          for (int kx = -2; kx <= 2; ++kx) {
            const int sx = std::clamp(x + kx, 0, w - 1);
            sum += static_cast<int>(row[sx]) * krow[kx + 2];
          }
        }
        dst[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>((sum + 128) >> 8);
      }
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return WorkloadResult{0.0, ms, 0.0, ms, true};
  }

  WorkloadResult run_gpu(const WorkloadInput& input, WorkloadOutput& output) override {
#if QUANTA_HAS_CUDA
    return run_blur_cuda(input, output);
#else
    (void)input;
    (void)output;
    return WorkloadResult{0.0, 0.0, 0.0, 0.0, false};
#endif
  }

  bool outputs_match(const WorkloadOutput& a, const WorkloadOutput& b) const override {
    if (a.image.size() != b.image.size()) return false;
    for (size_t i = 0; i < a.image.size(); ++i) {
      const int diff = std::abs(static_cast<int>(a.image[i]) - static_cast<int>(b.image[i]));
      if (diff > 1) return false;
    }
    return true;
  }
};

}

std::unique_ptr<Workload> make_blur_workload() { return std::make_unique<BlurWorkload>(); }

}

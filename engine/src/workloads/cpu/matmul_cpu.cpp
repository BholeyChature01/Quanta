#include "quanta/workload.hpp"

#include <omp.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

namespace quanta {

#if QUANTA_HAS_CUDA
WorkloadResult run_matmul_cuda(const WorkloadInput& input, WorkloadOutput& output);
#endif

namespace {

class MatmulWorkload final : public Workload {
 public:
  std::string name() const override { return "matmul"; }
  std::string unit_name() const override { return "elements"; }

  size_t size_units(const WorkloadInput& input) const override {
    return static_cast<size_t>(input.batch_count) * static_cast<size_t>(input.mat_m) *
           static_cast<size_t>(input.mat_n);
  }

  WorkloadInput make_input(size_t size_param) const override {
    constexpr int M = 16;
    constexpr int K = 16;
    constexpr int N = 16;
    constexpr size_t elems_per_mat = M * N;
    const int batches = std::max(1, static_cast<int>(size_param / elems_per_mat));

    WorkloadInput in;
    in.batch_count = batches;
    in.mat_m = M;
    in.mat_k = K;
    in.mat_n = N;
    in.mat_a.resize(static_cast<size_t>(batches) * M * K);
    in.mat_b.resize(static_cast<size_t>(batches) * K * N);

    for (size_t i = 0; i < in.mat_a.size(); ++i) {
      in.mat_a[i] = static_cast<float>((i % 17) - 8) * 0.05f;
    }
    for (size_t i = 0; i < in.mat_b.size(); ++i) {
      in.mat_b[i] = static_cast<float>((i % 13) - 6) * 0.05f;
    }
    return in;
  }

  std::vector<size_t> default_sweep() const override {
    // Powers of two from 1k to 16M elements (§6.5)
    return {
        1024,
        2048,
        4096,
        8192,
        16384,
        32768,
        65536,
        131072,
        262144,
        524288,
        1048576,
        2097152,
        4194304,
        8388608,
        16777216,
    };
  }

  WorkloadResult run_cpu(const WorkloadInput& input, WorkloadOutput& output,
                         int num_threads) override {
    const int B = input.batch_count;
    const int M = input.mat_m;
    const int K = input.mat_k;
    const int N = input.mat_n;
    output.mat_c.resize(static_cast<size_t>(B) * M * N);

    const float* A = input.mat_a.data();
    const float* Bmat = input.mat_b.data();
    float* C = output.mat_c.data();

    const auto t0 = std::chrono::steady_clock::now();

    omp_set_num_threads(std::max(1, num_threads));
#pragma omp parallel for schedule(static)
    for (int b = 0; b < B; ++b) {
      const float* a = A + static_cast<size_t>(b) * M * K;
      const float* bm = Bmat + static_cast<size_t>(b) * K * N;
      float* c = C + static_cast<size_t>(b) * M * N;

      std::fill(c, c + M * N, 0.0f);
      // ikj loop order for cache-friendly vectorization
      for (int i = 0; i < M; ++i) {
        float* c_row = c + i * N;
        for (int k = 0; k < K; ++k) {
          const float a_ik = a[i * K + k];
          const float* b_row = bm + k * N;
          for (int j = 0; j < N; ++j) {
            c_row[j] += a_ik * b_row[j];
          }
        }
      }
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return WorkloadResult{0.0, ms, 0.0, ms, true};
  }

  WorkloadResult run_gpu(const WorkloadInput& input, WorkloadOutput& output) override {
#if QUANTA_HAS_CUDA
    return run_matmul_cuda(input, output);
#else
    (void)input;
    (void)output;
    return WorkloadResult{0.0, 0.0, 0.0, 0.0, false};
#endif
  }

  bool outputs_match(const WorkloadOutput& a, const WorkloadOutput& b) const override {
    if (a.mat_c.size() != b.mat_c.size()) return false;
    for (size_t i = 0; i < a.mat_c.size(); ++i) {
      if (std::abs(a.mat_c[i] - b.mat_c[i]) > 1e-3f) return false;
    }
    return true;
  }
};

}  // namespace

std::unique_ptr<Workload> make_matmul_workload() { return std::make_unique<MatmulWorkload>(); }

}  // namespace quanta

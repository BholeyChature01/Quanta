#include "quanta/cuda_utils.hpp"
#include "quanta/workload.hpp"

#include <cuda_runtime.h>
#include <algorithm>
#include <chrono>
#include <cstring>

namespace quanta {

namespace {

constexpr int kTile = 16;

__global__ void batched_matmul_tiled_kernel(const float* __restrict__ A,
                                            const float* __restrict__ B,
                                            float* __restrict__ C,
                                            int M, int K, int N, int batch_count) {
  // Batches stride over gridDim.z, which is capped at 65535 (16M elements = 65536 batches).
  for (int b = blockIdx.z; b < batch_count; b += gridDim.z) {
    __shared__ float sA[kTile][kTile];
    __shared__ float sB[kTile][kTile];

    const int row = blockIdx.y * kTile + threadIdx.y;
    const int col = blockIdx.x * kTile + threadIdx.x;

    const float* Ab = A + static_cast<size_t>(b) * M * K;
    const float* Bb = B + static_cast<size_t>(b) * K * N;
    float* Cb = C + static_cast<size_t>(b) * M * N;

    float acc = 0.0f;
    const int num_tiles = (K + kTile - 1) / kTile;
    for (int t = 0; t < num_tiles; ++t) {
      const int k_a = t * kTile + threadIdx.x;
      const int k_b = t * kTile + threadIdx.y;
      sA[threadIdx.y][threadIdx.x] = (row < M && k_a < K) ? Ab[row * K + k_a] : 0.0f;
      sB[threadIdx.y][threadIdx.x] = (k_b < K && col < N) ? Bb[k_b * N + col] : 0.0f;
      __syncthreads();

#pragma unroll
      for (int i = 0; i < kTile; ++i) {
        acc += sA[threadIdx.y][i] * sB[i][threadIdx.x];
      }
      __syncthreads();
    }

    if (row < M && col < N) {
      Cb[row * N + col] = acc;
    }
  }
}

}  // namespace

// Per-thread buffers, stream and events reused across calls (see blur_cuda.cu). Grow-only.
struct MatmulScratch {
  cuda::CudaStream stream;
  cuda::CudaEvent ev_start, ev_h2d, ev_kern, ev_d2h;
  cuda::PinnedBuffer<float> h_a, h_b, h_c;
  cuda::DeviceBuffer<float> d_a, d_b, d_c;
};

WorkloadResult run_matmul_cuda(const WorkloadInput& input, WorkloadOutput& output) {
  const auto t0 = std::chrono::steady_clock::now();
  const int B = input.batch_count;
  const int M = input.mat_m;
  const int K = input.mat_k;
  const int N = input.mat_n;

  const size_t size_a = static_cast<size_t>(B) * M * K;
  const size_t size_b = static_cast<size_t>(B) * K * N;
  const size_t size_c = static_cast<size_t>(B) * M * N;
  output.mat_c.resize(size_c);

  thread_local MatmulScratch s;
  s.d_a.ensure(size_a);
  s.d_b.ensure(size_b);
  s.d_c.ensure(size_c);
  s.h_a.ensure(size_a);
  s.h_b.ensure(size_b);
  s.h_c.ensure(size_c);
  cudaStream_t st = s.stream.get();
  std::memcpy(s.h_a.get(), input.mat_a.data(), size_a * sizeof(float));
  std::memcpy(s.h_b.get(), input.mat_b.data(), size_b * sizeof(float));

  s.ev_start.record(st);
  QUANTA_CUDA_CHECK(cudaMemcpyAsync(s.d_a.get(), s.h_a.get(), size_a * sizeof(float),
                                    cudaMemcpyHostToDevice, st));
  QUANTA_CUDA_CHECK(cudaMemcpyAsync(s.d_b.get(), s.h_b.get(), size_b * sizeof(float),
                                    cudaMemcpyHostToDevice, st));
  s.ev_h2d.record(st);

  dim3 block(kTile, kTile);
  dim3 grid((N + kTile - 1) / kTile, (M + kTile - 1) / kTile, std::min(B, 65535));
  batched_matmul_tiled_kernel<<<grid, block, 0, st>>>(s.d_a.get(), s.d_b.get(), s.d_c.get(), M,
                                                       K, N, B);
  QUANTA_CUDA_CHECK(cudaGetLastError());
  s.ev_kern.record(st);

  QUANTA_CUDA_CHECK(cudaMemcpyAsync(s.h_c.get(), s.d_c.get(), size_c * sizeof(float),
                                    cudaMemcpyDeviceToHost, st));
  s.ev_d2h.record(st);
  s.ev_d2h.synchronize();

  std::memcpy(output.mat_c.data(), s.h_c.get(), size_c * sizeof(float));

  const double h2d_ms = cuda::CudaEvent::elapsed_ms(s.ev_start, s.ev_h2d);
  const double kernel_ms = cuda::CudaEvent::elapsed_ms(s.ev_h2d, s.ev_kern);
  const double d2h_ms = cuda::CudaEvent::elapsed_ms(s.ev_kern, s.ev_d2h);
  // total = synchronised wall time of the whole call (staging copies included): what a task costs.
  const double total_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return WorkloadResult{h2d_ms, kernel_ms, d2h_ms, total_ms, true};
}

}  // namespace quanta

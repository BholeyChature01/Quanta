#include "quanta/cuda_utils.hpp"
#include "quanta/workload.hpp"

#include <cuda_runtime.h>
#include <algorithm>
#include <chrono>
#include <cstring>

namespace quanta {

bool cuda_is_available() {
  int count = 0;
  cudaError_t err = cudaGetDeviceCount(&count);
  return err == cudaSuccess && count > 0;
}

std::string get_gpu_name() {
  int count = 0;
  if (cudaGetDeviceCount(&count) != cudaSuccess || count <= 0) {
    return "none";
  }
  cudaDeviceProp prop{};
  if (cudaGetDeviceProperties(&prop, 0) != cudaSuccess) {
    return "unknown";
  }
  return std::string(prop.name);
}

void init_cuda_context() {
  if (cuda_is_available()) {
    QUANTA_CUDA_CHECK(cudaSetDevice(0));
    QUANTA_CUDA_CHECK(cudaFree(nullptr));
  }
}

namespace {

constexpr int kTileW = 16;
constexpr int kTileH = 16;
constexpr int kHalo = 2;

__constant__ int c_gauss5x5[5][5] = {
    {1, 4, 6, 4, 1},
    {4, 16, 24, 16, 4},
    {6, 24, 36, 24, 6},
    {4, 16, 24, 16, 4},
    {1, 4, 6, 4, 1},
};

__global__ void blur_5x5_kernel(const uint8_t* __restrict__ src, uint8_t* __restrict__ dst,
                                int width, int height) {
  __shared__ uint8_t tile[kTileH + 2 * kHalo][kTileW + 2 * kHalo];

  const int tx = threadIdx.x;
  const int ty = threadIdx.y;
  const int gx = blockIdx.x * kTileW + tx;
  const int gy = blockIdx.y * kTileH + ty;

  // Cooperatively load tile + 2-pixel halo into shared memory
  for (int dy = ty; dy < kTileH + 2 * kHalo; dy += kTileH) {
    const int sy = min(max(static_cast<int>(blockIdx.y) * kTileH + dy - kHalo, 0), height - 1);
    for (int dx = tx; dx < kTileW + 2 * kHalo; dx += kTileW) {
      const int sx = min(max(static_cast<int>(blockIdx.x) * kTileW + dx - kHalo, 0), width - 1);
      tile[dy][dx] = src[sy * width + sx];
    }
  }
  __syncthreads();

  if (gx < width && gy < height) {
    int sum = 0;
    const int cx = tx + kHalo;
    const int cy = ty + kHalo;
#pragma unroll
    for (int ky = -2; ky <= 2; ++ky) {
#pragma unroll
      for (int kx = -2; kx <= 2; ++kx) {
        sum += static_cast<int>(tile[cy + ky][cx + kx]) * c_gauss5x5[ky + 2][kx + 2];
      }
    }
    dst[gy * width + gx] = static_cast<uint8_t>((sum + 128) >> 8);
  }
}

}  // namespace

// Per-thread buffers, stream and events reused across calls: allocating them per call cost ~10x
// the copy+kernel time for small frames. Grow-only.
struct BlurScratch {
  cuda::CudaStream stream;
  cuda::CudaEvent ev_start, ev_h2d, ev_kern, ev_d2h;
  cuda::PinnedBuffer<uint8_t> h_src, h_dst;
  cuda::DeviceBuffer<uint8_t> d_src, d_dst;
};

WorkloadResult run_blur_cuda(const WorkloadInput& input, WorkloadOutput& output) {
  const auto t0 = std::chrono::steady_clock::now();
  const int w = input.width;
  const int h = input.height;
  const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
  output.image.resize(n);

  thread_local BlurScratch s;
  s.h_src.ensure(n);
  s.h_dst.ensure(n);
  s.d_src.ensure(n);
  s.d_dst.ensure(n);
  std::memcpy(s.h_src.get(), input.image.data(), n);

  s.ev_start.record(s.stream.get());
  QUANTA_CUDA_CHECK(
      cudaMemcpyAsync(s.d_src.get(), s.h_src.get(), n, cudaMemcpyHostToDevice, s.stream.get()));
  s.ev_h2d.record(s.stream.get());

  dim3 block(kTileW, kTileH);
  dim3 grid((w + kTileW - 1) / kTileW, (h + kTileH - 1) / kTileH);
  blur_5x5_kernel<<<grid, block, 0, s.stream.get()>>>(s.d_src.get(), s.d_dst.get(), w, h);
  QUANTA_CUDA_CHECK(cudaGetLastError());
  s.ev_kern.record(s.stream.get());

  QUANTA_CUDA_CHECK(
      cudaMemcpyAsync(s.h_dst.get(), s.d_dst.get(), n, cudaMemcpyDeviceToHost, s.stream.get()));
  s.ev_d2h.record(s.stream.get());
  s.ev_d2h.synchronize();

  std::memcpy(output.image.data(), s.h_dst.get(), n);

  const double h2d_ms = cuda::CudaEvent::elapsed_ms(s.ev_start, s.ev_h2d);
  const double kernel_ms = cuda::CudaEvent::elapsed_ms(s.ev_h2d, s.ev_kern);
  const double d2h_ms = cuda::CudaEvent::elapsed_ms(s.ev_kern, s.ev_d2h);
  // total = synchronised wall time of the whole call (staging copies included): what a task costs.
  const double total_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return WorkloadResult{h2d_ms, kernel_ms, d2h_ms, total_ms, true};
}

}  // namespace quanta

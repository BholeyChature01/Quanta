// "follow" on the GPU: one pass over the RGB888 frame, warp-reduced integer sums.
#include <cuda_runtime.h>

#include <chrono>
#include <cstring>

#include "quanta/cuda_utils.hpp"
#include "quanta/workload.hpp"

namespace quanta {
namespace {

constexpr int kThreads = 256;

__device__ __forceinline__ unsigned long long warp_sum(unsigned long long v) {
  for (int off = 16; off > 0; off >>= 1) v += __shfl_down_sync(0xffffffffu, v, off);
  return v;
}

__global__ void follow_kernel(const uint8_t* __restrict__ rgb, int w, int h, int tr, int tg,
                              int tb, int tol, unsigned long long* __restrict__ out) {
  unsigned long long c = 0, sx = 0, sy = 0;
  const size_t n = static_cast<size_t>(w) * h;
  for (size_t i = blockIdx.x * static_cast<size_t>(blockDim.x) + threadIdx.x; i < n;
       i += static_cast<size_t>(gridDim.x) * blockDim.x) {
    const uint8_t* p = rgb + 3 * i;
    // Same rule as quanta::color_match (robot library).
    if (abs(p[0] - tr) <= tol && abs(p[1] - tg) <= tol && abs(p[2] - tb) <= tol) {
      const int y = static_cast<int>(i / w);
      ++c;
      sx += static_cast<unsigned long long>(i - static_cast<size_t>(y) * w);
      sy += static_cast<unsigned long long>(y);
    }
  }
  c = warp_sum(c);
  sx = warp_sum(sx);
  sy = warp_sum(sy);
  if ((threadIdx.x & 31) == 0 && c) {
    atomicAdd(&out[0], c);
    atomicAdd(&out[1], sx);
    atomicAdd(&out[2], sy);
  }
}

}  // namespace

struct FollowScratch {
  cuda::CudaStream stream;
  cuda::CudaEvent ev_start, ev_h2d, ev_kern, ev_d2h;
  cuda::PinnedBuffer<uint8_t> h_src;
  cuda::PinnedBuffer<unsigned long long> h_out;
  cuda::DeviceBuffer<uint8_t> d_src;
  cuda::DeviceBuffer<unsigned long long> d_out;
};

WorkloadResult run_follow_cuda(const WorkloadInput& input, WorkloadOutput& output) {
  const auto t0 = std::chrono::steady_clock::now();
  const int w = input.width, h = input.height;
  const size_t bytes = static_cast<size_t>(w) * h * 3;
  thread_local FollowScratch s;
  s.h_src.ensure(bytes);
  s.d_src.ensure(bytes);
  s.h_out.ensure(3);
  s.d_out.ensure(3);
  std::memcpy(s.h_src.get(), input.image.data(), bytes);

  s.ev_start.record(s.stream.get());
  QUANTA_CUDA_CHECK(cudaMemcpyAsync(s.d_src.get(), s.h_src.get(), bytes, cudaMemcpyHostToDevice,
                                    s.stream.get()));
  QUANTA_CUDA_CHECK(cudaMemsetAsync(s.d_out.get(), 0, 3 * sizeof(unsigned long long), s.stream.get()));
  s.ev_h2d.record(s.stream.get());
  const size_t n = static_cast<size_t>(w) * h;
  int blocks = static_cast<int>((n + kThreads - 1) / kThreads);
  if (blocks > 1024) blocks = 1024;
  if (blocks < 1) blocks = 1;
  const proto::ColorTarget& t = input.color;
  follow_kernel<<<blocks, kThreads, 0, s.stream.get()>>>(s.d_src.get(), w, h, t.r, t.g, t.b, t.tol,
                                                        s.d_out.get());
  QUANTA_CUDA_CHECK(cudaGetLastError());
  s.ev_kern.record(s.stream.get());
  QUANTA_CUDA_CHECK(cudaMemcpyAsync(s.h_out.get(), s.d_out.get(), 3 * sizeof(unsigned long long),
                                    cudaMemcpyDeviceToHost, s.stream.get()));
  s.ev_d2h.record(s.stream.get());
  s.ev_d2h.synchronize();
  output.blob_count = s.h_out.get()[0];
  output.blob_sum_x = s.h_out.get()[1];
  output.blob_sum_y = s.h_out.get()[2];

  const double total_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return WorkloadResult{cuda::CudaEvent::elapsed_ms(s.ev_start, s.ev_h2d),
                        cuda::CudaEvent::elapsed_ms(s.ev_h2d, s.ev_kern),
                        cuda::CudaEvent::elapsed_ms(s.ev_kern, s.ev_d2h), total_ms, true};
}

}  // namespace quanta

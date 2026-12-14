#include "quanta/cuda_utils.hpp"
#include "quanta/workload.hpp"

#include <cuda_runtime.h>
#include <thrust/device_ptr.h>
#include <thrust/reduce.h>
#include <thrust/sort.h>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <map>
#include <cstring>

namespace quanta {

namespace {

__global__ void compute_voxel_keys_kernel(const Point3f* __restrict__ pts,
                                          uint64_t* __restrict__ keys,
                                          float inv_leaf, size_t n) {
  const size_t i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  const Point3f p = pts[i];
  const int32_t ix = static_cast<int32_t>(floorf(p.x * inv_leaf));
  const int32_t iy = static_cast<int32_t>(floorf(p.y * inv_leaf));
  const int32_t iz = static_cast<int32_t>(floorf(p.z * inv_leaf));
  constexpr uint64_t kBias = 1ULL << 20;
  constexpr uint64_t kMask = (1ULL << 21) - 1ULL;
  const uint64_t ux = (static_cast<uint64_t>(static_cast<int64_t>(ix)) + kBias) & kMask;
  const uint64_t uy = (static_cast<uint64_t>(static_cast<int64_t>(iy)) + kBias) & kMask;
  const uint64_t uz = (static_cast<uint64_t>(static_cast<int64_t>(iz)) + kBias) & kMask;
  keys[i] = (ux << 42) | (uy << 21) | uz;
}

struct AccumPoint {
  float x, y, z;
  uint32_t count;
};

struct AccumAdd {
  __host__ __device__ AccumPoint operator()(const AccumPoint& a, const AccumPoint& b) const {
    return AccumPoint{a.x + b.x, a.y + b.y, a.z + b.z, a.count + b.count};
  }
};

__global__ void init_accum_kernel(const Point3f* __restrict__ pts,
                                  AccumPoint* __restrict__ acc, size_t n) {
  const size_t i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  acc[i] = AccumPoint{pts[i].x, pts[i].y, pts[i].z, 1u};
}

__global__ void finalize_centroids_kernel(const AccumPoint* __restrict__ acc,
                                          Point3f* __restrict__ out, size_t m) {
  const size_t i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= m) return;
  const float inv = 1.0f / static_cast<float>(acc[i].count);
  out[i] = Point3f{acc[i].x * inv, acc[i].y * inv, acc[i].z * inv};
}

}  // namespace

// Thrust temporary-storage allocator that keeps freed blocks for reuse (sort/reduce_by_key
// otherwise cudaMalloc/cudaFree scratch on every call).
class CachingAllocator {
 public:
  using value_type = char;
  CachingAllocator() = default;
  CachingAllocator(const CachingAllocator&) = delete;
  CachingAllocator& operator=(const CachingAllocator&) = delete;
  ~CachingAllocator() {
    for (auto& kv : free_) cudaFree(kv.second);
    for (auto& kv : used_) cudaFree(kv.first);
  }
  char* allocate(std::ptrdiff_t n) {
    const size_t bytes = static_cast<size_t>(n);
    char* p = nullptr;
    auto it = free_.lower_bound(bytes);
    size_t got = bytes;
    if (it != free_.end()) {
      got = it->first;
      p = it->second;
      free_.erase(it);
    } else {
      QUANTA_CUDA_CHECK(cudaMalloc(&p, bytes));
    }
    used_[p] = got;
    return p;
  }
  void deallocate(char* p, size_t) {
    auto it = used_.find(p);
    if (it == used_.end()) return;
    free_.emplace(it->second, p);
    used_.erase(it);
  }

 private:
  std::multimap<size_t, char*> free_;
  std::map<char*, size_t> used_;
};

// Per-thread buffers, stream, events and Thrust scratch reused across calls (see blur_cuda.cu).
struct VoxelScratch {
  cuda::CudaStream stream;
  cuda::CudaEvent ev_start, ev_h2d, ev_kern, ev_d2h;
  cuda::PinnedBuffer<Point3f> h_pts, h_out;
  cuda::DeviceBuffer<Point3f> d_pts, d_out_pts;
  cuda::DeviceBuffer<uint64_t> d_keys, d_out_keys;
  cuda::DeviceBuffer<AccumPoint> d_acc, d_out_acc;
  CachingAllocator thrust_alloc;
};

WorkloadResult run_voxel_cuda(const WorkloadInput& input, WorkloadOutput& output) {
  const auto t0 = std::chrono::steady_clock::now();
  const size_t n = input.points.size();
  output.points.clear();
  if (n == 0) {
    return WorkloadResult{0.0, 0.0, 0.0, 0.0, true};
  }

  thread_local VoxelScratch s;
  s.d_pts.ensure(n);
  s.d_out_pts.ensure(n);
  s.d_keys.ensure(n);
  s.d_out_keys.ensure(n);
  s.d_acc.ensure(n);
  s.d_out_acc.ensure(n);
  s.h_pts.ensure(n);
  s.h_out.ensure(n);
  cudaStream_t st = s.stream.get();
  std::memcpy(s.h_pts.get(), input.points.data(), n * sizeof(Point3f));

  s.ev_start.record(st);
  QUANTA_CUDA_CHECK(cudaMemcpyAsync(s.d_pts.get(), s.h_pts.get(), n * sizeof(Point3f),
                                    cudaMemcpyHostToDevice, st));
  s.ev_h2d.record(st);

  constexpr int kBlock = 256;
  const int grid = static_cast<int>((n + kBlock - 1) / kBlock);
  compute_voxel_keys_kernel<<<grid, kBlock, 0, st>>>(s.d_pts.get(), s.d_keys.get(),
                                                      1.0f / input.voxel_size, n);
  QUANTA_CUDA_CHECK(cudaGetLastError());
  init_accum_kernel<<<grid, kBlock, 0, st>>>(s.d_pts.get(), s.d_acc.get(), n);
  QUANTA_CUDA_CHECK(cudaGetLastError());

  auto policy = thrust::cuda::par(s.thrust_alloc).on(st);
  thrust::device_ptr<uint64_t> t_keys(s.d_keys.get());
  thrust::device_ptr<AccumPoint> t_acc(s.d_acc.get());
  thrust::sort_by_key(policy, t_keys, t_keys + n, t_acc);

  thrust::device_ptr<uint64_t> t_out_keys(s.d_out_keys.get());
  thrust::device_ptr<AccumPoint> t_out_acc(s.d_out_acc.get());
  auto end_pair = thrust::reduce_by_key(policy, t_keys, t_keys + n, t_acc, t_out_keys, t_out_acc,
                                        thrust::equal_to<uint64_t>(), AccumAdd{});
  const size_t m = static_cast<size_t>(end_pair.first - t_out_keys);

  if (m > 0) {
    const int grid_m = static_cast<int>((m + kBlock - 1) / kBlock);
    finalize_centroids_kernel<<<grid_m, kBlock, 0, st>>>(s.d_out_acc.get(), s.d_out_pts.get(),
                                                          m);
    QUANTA_CUDA_CHECK(cudaGetLastError());
  }
  s.ev_kern.record(st);

  if (m > 0) {
    QUANTA_CUDA_CHECK(cudaMemcpyAsync(s.h_out.get(), s.d_out_pts.get(), m * sizeof(Point3f),
                                      cudaMemcpyDeviceToHost, st));
  }
  s.ev_d2h.record(st);
  s.ev_d2h.synchronize();

  output.points.resize(m);
  if (m > 0) {
    std::memcpy(output.points.data(), s.h_out.get(), m * sizeof(Point3f));
  }

  const double h2d_ms = cuda::CudaEvent::elapsed_ms(s.ev_start, s.ev_h2d);
  const double kernel_ms = cuda::CudaEvent::elapsed_ms(s.ev_h2d, s.ev_kern);
  const double d2h_ms = cuda::CudaEvent::elapsed_ms(s.ev_kern, s.ev_d2h);
  // total = synchronised wall time of the whole call (staging copies included): what a task costs.
  const double total_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return WorkloadResult{h2d_ms, kernel_ms, d2h_ms, total_ms, true};
}

}  // namespace quanta

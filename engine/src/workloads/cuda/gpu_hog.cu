#include "quanta/cuda_utils.hpp"
#include "quanta/workloads/gpu_hog.hpp"
#include "quanta/workload.hpp"

#include <atomic>
#include <cstdio>
#include <exception>
#include <future>
#include <mutex>
#include <thread>

namespace quanta {
namespace {

__device__ __forceinline__ unsigned long long global_timer_ns() {
  unsigned long long t;
  asm volatile("mov.u64 %0, %%globaltimer;" : "=l"(t));
  return t;
}

// The first thread to run stamps the start time; every thread spins until kernel_ns after it,
// so blocks that start late exit early and the kernel stays ~kernel_ns long.
__global__ void spin_kernel(unsigned long long* start, unsigned long long kernel_ns) {
  atomicCAS(start, 0ULL, global_timer_ns());
  const unsigned long long t0 = *reinterpret_cast<volatile unsigned long long*>(start);
  while (global_timer_ns() - t0 < kernel_ns) {
  }
}

std::mutex g_mu;  // guards g_thread across start/stop
std::thread g_thread;
std::atomic<bool> g_run{false};
std::atomic<double> g_max_kernel_ms{0.0};

void hog_loop(double kernel_ms, std::promise<bool> ready) {
  bool signalled = false;
  try {
    cudaDeviceProp prop{};
    QUANTA_CUDA_CHECK(cudaGetDeviceProperties(&prop, 0));
    constexpr int kThreads = 256;
    // One full resident wave: every SM at its thread limit.
    const int blocks = prop.multiProcessorCount * (prop.maxThreadsPerMultiProcessor / kThreads);
    const auto kernel_ns = static_cast<unsigned long long>(kernel_ms * 1e6);
    cuda::CudaStream stream;
    cuda::DeviceBuffer<unsigned long long> start(1);
    cuda::CudaEvent ev0, ev1;
    while (g_run.load()) {
      QUANTA_CUDA_CHECK(
          cudaMemsetAsync(start.get(), 0, sizeof(unsigned long long), stream.get()));
      ev0.record(stream.get());
      spin_kernel<<<blocks, kThreads, 0, stream.get()>>>(start.get(), kernel_ns);
      QUANTA_CUDA_CHECK(cudaGetLastError());
      ev1.record(stream.get());
      if (!signalled) {  // first kernel is queued: contention is real from here on
        ready.set_value(true);
        signalled = true;
      }
      QUANTA_CUDA_CHECK(cudaStreamSynchronize(stream.get()));
      const double ms = cuda::CudaEvent::elapsed_ms(ev0, ev1);
      if (ms > g_max_kernel_ms.load()) g_max_kernel_ms = ms;  // only this thread writes
    }
  } catch (const std::exception& e) {
    std::fprintf(stderr, "[ERROR] gpu hog stopped: %s\n", e.what());
  }
  g_run = false;
  if (!signalled) ready.set_value(false);
}

}  // namespace

bool start_gpu_hog(double kernel_ms) {
  if (!(kernel_ms > 0.0 && kernel_ms <= 10.0) || !cuda_is_available()) return false;
  std::lock_guard<std::mutex> lock(g_mu);
  if (g_thread.joinable()) return false;
  g_run = true;
  g_max_kernel_ms = 0.0;
  std::promise<bool> ready;
  std::future<bool> started = ready.get_future();
  g_thread = std::thread(hog_loop, kernel_ms, std::move(ready));
  if (started.get()) return true;
  g_thread.join();  // setup failed; error already printed
  return false;
}

double gpu_hog_max_kernel_ms() { return g_max_kernel_ms.load(); }

void stop_gpu_hog() {
  std::lock_guard<std::mutex> lock(g_mu);
  g_run = false;
  if (g_thread.joinable()) g_thread.join();
}

}  // namespace quanta

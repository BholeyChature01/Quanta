#pragma once

#if QUANTA_HAS_CUDA

#include <cuda_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#define QUANTA_CUDA_CHECK(call)                                                      \
  do {                                                                               \
    cudaError_t err__ = (call);                                                      \
    if (err__ != cudaSuccess) {                                                      \
      std::string msg__ = std::string("CUDA error at ") + __FILE__ + ":" +           \
                          std::to_string(__LINE__) + ": " +                          \
                          cudaGetErrorString(err__);                                 \
      throw std::runtime_error(msg__);                                               \
    }                                                                                \
  } while (0)

namespace quanta {
namespace cuda {

/// RAII wrapper for device memory allocated with cudaMalloc.
template <typename T>
class DeviceBuffer {
 public:
  DeviceBuffer() = default;
  explicit DeviceBuffer(size_t count) { allocate(count); }
  ~DeviceBuffer() { reset(); }

  DeviceBuffer(const DeviceBuffer&) = delete;
  DeviceBuffer& operator=(const DeviceBuffer&) = delete;

  DeviceBuffer(DeviceBuffer&& other) noexcept : ptr_(other.ptr_), count_(other.count_) {
    other.ptr_ = nullptr;
    other.count_ = 0;
  }
  DeviceBuffer& operator=(DeviceBuffer&& other) noexcept {
    if (this != &other) {
      reset();
      ptr_ = other.ptr_;
      count_ = other.count_;
      other.ptr_ = nullptr;
      other.count_ = 0;
    }
    return *this;
  }

  void allocate(size_t count) {
    reset();
    if (count > 0) {
      QUANTA_CUDA_CHECK(cudaMalloc(&ptr_, count * sizeof(T)));
      count_ = count;
    }
  }

  /// Grow-only: reallocates only when `count` exceeds the current size (contents not kept).
  void ensure(size_t count) {
    if (count > count_) allocate(count);
  }

  void reset() noexcept {
    if (ptr_) {
      cudaFree(ptr_);
      ptr_ = nullptr;
      count_ = 0;
    }
  }

  T* get() noexcept { return ptr_; }
  const T* get() const noexcept { return ptr_; }
  size_t size() const noexcept { return count_; }
  size_t bytes() const noexcept { return count_ * sizeof(T); }

 private:
  T* ptr_ = nullptr;
  size_t count_ = 0;
};

/// RAII wrapper for pinned host memory allocated with cudaMallocHost (§6.1).
template <typename T>
class PinnedBuffer {
 public:
  PinnedBuffer() = default;
  explicit PinnedBuffer(size_t count) { allocate(count); }
  ~PinnedBuffer() { reset(); }

  PinnedBuffer(const PinnedBuffer&) = delete;
  PinnedBuffer& operator=(const PinnedBuffer&) = delete;

  PinnedBuffer(PinnedBuffer&& other) noexcept : ptr_(other.ptr_), count_(other.count_) {
    other.ptr_ = nullptr;
    other.count_ = 0;
  }
  PinnedBuffer& operator=(PinnedBuffer&& other) noexcept {
    if (this != &other) {
      reset();
      ptr_ = other.ptr_;
      count_ = other.count_;
      other.ptr_ = nullptr;
      other.count_ = 0;
    }
    return *this;
  }

  void allocate(size_t count) {
    reset();
    if (count > 0) {
      QUANTA_CUDA_CHECK(cudaMallocHost(&ptr_, count * sizeof(T)));
      count_ = count;
    }
  }

  /// Grow-only: reallocates only when `count` exceeds the current size (contents not kept).
  void ensure(size_t count) {
    if (count > count_) allocate(count);
  }

  void reset() noexcept {
    if (ptr_) {
      cudaFreeHost(ptr_);
      ptr_ = nullptr;
      count_ = 0;
    }
  }

  T* get() noexcept { return ptr_; }
  const T* get() const noexcept { return ptr_; }
  size_t size() const noexcept { return count_; }
  size_t bytes() const noexcept { return count_ * sizeof(T); }

 private:
  T* ptr_ = nullptr;
  size_t count_ = 0;
};

/// RAII wrapper for cudaStream_t.
class CudaStream {
 public:
  CudaStream() { QUANTA_CUDA_CHECK(cudaStreamCreate(&stream_)); }
  ~CudaStream() {
    if (stream_) cudaStreamDestroy(stream_);
  }
  CudaStream(const CudaStream&) = delete;
  CudaStream& operator=(const CudaStream&) = delete;
  cudaStream_t get() const noexcept { return stream_; }

 private:
  cudaStream_t stream_ = nullptr;
};

/// RAII wrapper for cudaEvent_t.
class CudaEvent {
 public:
  CudaEvent() { QUANTA_CUDA_CHECK(cudaEventCreate(&event_)); }
  ~CudaEvent() {
    if (event_) cudaEventDestroy(event_);
  }
  CudaEvent(const CudaEvent&) = delete;
  CudaEvent& operator=(const CudaEvent&) = delete;
  cudaEvent_t get() const noexcept { return event_; }

  void record(cudaStream_t stream = nullptr) {
    QUANTA_CUDA_CHECK(cudaEventRecord(event_, stream));
  }
  void synchronize() { QUANTA_CUDA_CHECK(cudaEventSynchronize(event_)); }

  static float elapsed_ms(const CudaEvent& start, const CudaEvent& stop) {
    float ms = 0.0f;
    QUANTA_CUDA_CHECK(cudaEventElapsedTime(&ms, start.get(), stop.get()));
    return ms;
  }

 private:
  cudaEvent_t event_ = nullptr;
};

}  // namespace cuda
}  // namespace quanta

#endif  // QUANTA_HAS_CUDA

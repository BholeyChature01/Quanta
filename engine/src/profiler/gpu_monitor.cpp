#include "quanta/profiler/gpu_monitor.hpp"

#include "quanta/workload.hpp"

#if QUANTA_HAS_CUDA
#include <cuda_runtime.h>
#include <nvml.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#endif

namespace quanta {

#if QUANTA_HAS_CUDA
namespace {

// NVML ships with the driver and is loaded at run time, not linked: an engine built with CUDA
// must still start (CPU-only) on a machine without the NVIDIA driver (§3).
class Nvml {
 public:
  ~Nvml() {
    if (initialised_) shutdown_();
#ifdef _WIN32
    if (lib_) FreeLibrary(static_cast<HMODULE>(lib_));
#else
    if (lib_) dlclose(lib_);
#endif
  }

  bool open() {
#ifdef _WIN32
    lib_ = LoadLibraryA("nvml.dll");
#else
    lib_ = dlopen("libnvidia-ml.so.1", RTLD_NOW);
#endif
    if (!lib_) return false;
    init_ = reinterpret_cast<decltype(init_)>(symbol("nvmlInit_v2"));
    shutdown_ = reinterpret_cast<decltype(shutdown_)>(symbol("nvmlShutdown"));
    by_pci_ = reinterpret_cast<decltype(by_pci_)>(symbol("nvmlDeviceGetHandleByPciBusId_v2"));
    util_ = reinterpret_cast<decltype(util_)>(symbol("nvmlDeviceGetUtilizationRates"));
    // Optional: a missing symbol only leaves that field unknown.
    temp_ = reinterpret_cast<TempFn>(symbol("nvmlDeviceGetTemperature"));
    clock_ = reinterpret_cast<ClockFn>(symbol("nvmlDeviceGetClockInfo"));
    mem_ = reinterpret_cast<MemFn>(symbol("nvmlDeviceGetMemoryInfo"));
    reasons_ = reinterpret_cast<ReasonsFn>(symbol("nvmlDeviceGetCurrentClocksEventReasons"));
    if (!reasons_)
      reasons_ = reinterpret_cast<ReasonsFn>(symbol("nvmlDeviceGetCurrentClocksThrottleReasons"));
    if (!init_ || !shutdown_ || !by_pci_ || !util_ || init_() != NVML_SUCCESS) return false;
    initialised_ = true;
    // CUDA and NVML can number devices differently; match CUDA device 0 by PCI bus id.
    char pci[32] = {};
    if (cudaDeviceGetPCIBusId(pci, sizeof(pci), 0) != cudaSuccess) return false;
    return by_pci_(pci, &device_) == NVML_SUCCESS;
  }

  /// Utilisation in [0, 1], or < 0 on error.
  double utilisation() const {
    nvmlUtilization_t u{};
    return util_(device_, &u) == NVML_SUCCESS ? u.gpu / 100.0 : -1.0;
  }

  /// Fills every readable field of `s` (load included); only reads, never sets anything (§6.7).
  void sample(GpuStats& s) const {
    s = GpuStats{};
    s.known = true;
    s.load = utilisation();
    unsigned int v = 0;
    if (temp_ && temp_(device_, NVML_TEMPERATURE_GPU, &v) == NVML_SUCCESS) s.temp_c = v;
    if (clock_ && clock_(device_, NVML_CLOCK_SM, &v) == NVML_SUCCESS) s.sm_clock_mhz = v;
    nvmlMemory_t m{};
    if (mem_ && mem_(device_, &m) == NVML_SUCCESS) {
      s.mem_used_mb = static_cast<double>(m.used) / (1024.0 * 1024.0);
      s.mem_total_mb = static_cast<double>(m.total) / (1024.0 * 1024.0);
    }
    unsigned long long r = 0;
    if (reasons_ && reasons_(device_, &r) == NVML_SUCCESS) {
      // Slowdown reasons only; idle / application-clock bits are normal operation.
      static const struct { unsigned long long bit; const char* name; } kReasons[] = {
          {0x4ULL, "sw_power_cap"}, {0x8ULL, "hw_slowdown"},    {0x20ULL, "sw_thermal"},
          {0x40ULL, "hw_thermal"},  {0x80ULL, "hw_power_brake"}};
      for (const auto& k : kReasons)
        if (r & k.bit) s.throttle.push_back(k.name);
    }
  }

 private:
  void* symbol(const char* name) const {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib_), name));
#else
    return dlsym(lib_, name);
#endif
  }

  void* lib_ = nullptr;
  bool initialised_ = false;
  nvmlDevice_t device_ = nullptr;
  decltype(&nvmlInit_v2) init_ = nullptr;
  decltype(&nvmlShutdown) shutdown_ = nullptr;
  decltype(&nvmlDeviceGetHandleByPciBusId_v2) by_pci_ = nullptr;
  decltype(&nvmlDeviceGetUtilizationRates) util_ = nullptr;
  // Own pointer types: nvmlDeviceGetTemperature is deprecated in CUDA 13 headers.
  using TempFn = nvmlReturn_t (*)(nvmlDevice_t, nvmlTemperatureSensors_t, unsigned int*);
  using ClockFn = nvmlReturn_t (*)(nvmlDevice_t, nvmlClockType_t, unsigned int*);
  using MemFn = nvmlReturn_t (*)(nvmlDevice_t, nvmlMemory_t*);
  using ReasonsFn = nvmlReturn_t (*)(nvmlDevice_t, unsigned long long*);
  TempFn temp_ = nullptr;
  ClockFn clock_ = nullptr;
  MemFn mem_ = nullptr;
  ReasonsFn reasons_ = nullptr;
};

}  // namespace
#endif

GpuLoadMonitor::GpuLoadMonitor(std::chrono::milliseconds period) : period_(period) {
#if QUANTA_HAS_CUDA
  if (cuda_is_available()) thread_ = std::thread([this] { run(); });
#endif
}

GpuLoadMonitor::~GpuLoadMonitor() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void GpuLoadMonitor::run() {
#if QUANTA_HAS_CUDA
  Nvml nvml;
  if (!nvml.open()) return;  // load stays unknown
  std::unique_lock<std::mutex> lock(mu_);
  while (!stop_) {
    nvml.sample(stats_);
    load_ = stats_.load;
    cv_.wait_for(lock, period_, [this] { return stop_; });
  }
#endif
}

GpuStats GpuLoadMonitor::stats() const {
  std::lock_guard<std::mutex> lock(mu_);
  return stats_;
}

}  // namespace quanta

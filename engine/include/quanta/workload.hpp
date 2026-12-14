#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "quanta/protocol.h"  // robot library core: ColorTarget for the follow task

namespace quanta {

enum class Target {
  Robot = 0,
  Cpu = 1,
  Gpu = 2,
  Fallback = 3,
};

inline const char* target_to_string(Target t) {
  switch (t) {
    case Target::Robot:
      return "robot";
    case Target::Cpu:
      return "cpu";
    case Target::Gpu:
      return "gpu";
    case Target::Fallback:
      return "fallback";
  }
  return "unknown";
}

inline Target target_from_string(const std::string& s) {
  if (s == "robot") return Target::Robot;
  if (s == "cpu") return Target::Cpu;
  if (s == "gpu") return Target::Gpu;
  return Target::Fallback;
}

/// Timing breakdown for a single workload execution.
struct WorkloadResult {
  double h2d_ms = 0.0;
  double kernel_ms = 0.0;
  double d2h_ms = 0.0;
  double total_ms = 0.0;
  bool gpu_available = true;
};

/// 3D float point for voxel downsampling.
struct Point3f {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

/// Unified input container across Phase 1 workloads.
struct WorkloadInput {
  // Blur: grayscale u8 image (width x height)
  int width = 0;
  int height = 0;
  std::vector<uint8_t> image;

  // Voxel: XYZ float points + voxel leaf size
  std::vector<Point3f> points;
  float voxel_size = 0.05f;

  // Batched Matmul: batch_count matrices of (mat_m x mat_k) * (mat_k x mat_n)
  int batch_count = 0;
  int mat_m = 16;
  int mat_k = 16;
  int mat_n = 16;
  std::vector<float> mat_a;
  std::vector<float> mat_b;

  // Follow: RGB888 image in `image` (width x height x 3) + the colour to find.
  proto::ColorTarget color;
};

/// Unified output container across Phase 1 workloads.
struct WorkloadOutput {
  std::vector<uint8_t> image;
  std::vector<Point3f> points;
  std::vector<float> mat_c;
  // Follow: matching pixel count and coordinate sums (centroid = sum / count).
  uint64_t blob_count = 0, blob_sum_x = 0, blob_sum_y = 0;
};

/// Common interface exposed by every workload (§10 of CLAUDE.md).
class Workload {
 public:
  virtual ~Workload() = default;
  virtual std::string name() const = 0;
  virtual std::string unit_name() const = 0;
  virtual size_t size_units(const WorkloadInput& input) const = 0;
  virtual WorkloadResult run_cpu(const WorkloadInput& input, WorkloadOutput& output,
                                 int num_threads) = 0;
  virtual WorkloadResult run_gpu(const WorkloadInput& input, WorkloadOutput& output) = 0;
  virtual bool outputs_match(const WorkloadOutput& a, const WorkloadOutput& b) const = 0;

  /// Generates deterministic synthetic input for a given size parameter.
  virtual WorkloadInput make_input(size_t size_param) const = 0;

  /// Returns the default size sweep for benchmarking (§6.3 & §6.5).
  virtual std::vector<size_t> default_sweep() const = 0;
};

std::unique_ptr<Workload> make_blur_workload();
std::unique_ptr<Workload> make_voxel_workload();
std::unique_ptr<Workload> make_matmul_workload();
std::unique_ptr<Workload> make_follow_workload();

/// Returns true if compiled with CUDA and at least one CUDA device is present.
bool cuda_is_available();

/// Returns the active GPU device name, or "none" if unavailable.
std::string get_gpu_name();

/// Initializes CUDA context upfront so first-call overhead does not pollute timings (§6.3).
void init_cuda_context();

}  // namespace quanta

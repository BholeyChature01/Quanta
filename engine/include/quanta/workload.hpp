#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "quanta/protocol.h"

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

struct WorkloadResult {
  double h2d_ms = 0.0;
  double kernel_ms = 0.0;
  double d2h_ms = 0.0;
  double total_ms = 0.0;
  bool gpu_available = true;
};

struct Point3f {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

struct WorkloadInput {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> image;

  std::vector<Point3f> points;
  float voxel_size = 0.05f;

  int batch_count = 0;
  int mat_m = 16;
  int mat_k = 16;
  int mat_n = 16;
  std::vector<float> mat_a;
  std::vector<float> mat_b;

  proto::ColorTarget color;
};

struct WorkloadOutput {
  std::vector<uint8_t> image;
  std::vector<Point3f> points;
  std::vector<float> mat_c;
  uint64_t blob_count = 0, blob_sum_x = 0, blob_sum_y = 0;
};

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

  virtual WorkloadInput make_input(size_t size_param) const = 0;

  virtual std::vector<size_t> default_sweep() const = 0;
};

std::unique_ptr<Workload> make_blur_workload();
std::unique_ptr<Workload> make_voxel_workload();
std::unique_ptr<Workload> make_matmul_workload();
std::unique_ptr<Workload> make_follow_workload();

bool cuda_is_available();

std::string get_gpu_name();

void init_cuda_context();

}

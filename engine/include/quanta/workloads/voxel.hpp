#pragma once

#include <cstdint>
#include <vector>
#include "quanta/workload.hpp"

namespace quanta {

struct Point3f {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

struct VoxelInput : public WorkloadInput {
  float voxel_size = 0.05f;
  std::vector<Point3f> points;
};

struct VoxelOutput : public WorkloadOutput {
  std::vector<Point3f> centroids;
  std::vector<int64_t> keys;  // sorted voxel keys for deterministic comparison
};

class VoxelWorkload : public Workload {
 public:
  std::string name() const override { return "voxel"; }
  std::string unit_name() const override { return "points"; }
  size_t size_units(const WorkloadInput& input) const override;
  std::unique_ptr<WorkloadInput> make_input(size_t size_param, uint32_t seed = 42) const override;
  std::unique_ptr<WorkloadOutput> make_output(const WorkloadInput& input) const override;
  std::vector<size_t> default_sweep_sizes() const override;

  WorkloadResult run_cpu(const WorkloadInput& input, WorkloadOutput& output,
                         int omp_threads) override;
  WorkloadResult run_gpu(const WorkloadInput& input, WorkloadOutput& output) override;
  bool outputs_match(const WorkloadOutput& a, const WorkloadOutput& b) const override;
};

}  // namespace quanta

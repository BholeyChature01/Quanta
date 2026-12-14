#pragma once

#include <cstdint>
#include <vector>
#include "quanta/workload.hpp"

namespace quanta {

struct BlurInput : public WorkloadInput {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> pixels;
};

struct BlurOutput : public WorkloadOutput {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> pixels;
};

class BlurWorkload : public Workload {
 public:
  std::string name() const override { return "blur"; }
  std::string unit_name() const override { return "pixels"; }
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

#pragma once

#include <string>

#include "quanta/config.hpp"

namespace quanta {

struct DemoOptions {
  double seconds = 30.0;
  double hog_start_s = 10.0;
  double hog_end_s = 20.0;
  double fps = 30.0;
  double hog_kernel_ms = 8.0;
  int probe_every_frames = 5;
  std::string policy = "quanta";
  std::string fits_path = "bench/results/fits.json";
  std::string out_path;
  std::string events_path;
};

int run_demo(const Config& cfg, const DemoOptions& opts);

}

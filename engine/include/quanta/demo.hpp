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
  // Every N frames each workload also runs once on its non-current targets so their learned
  // scale stays fresh (otherwise a target left under contention is never re-measured).
  int probe_every_frames = 5;
  std::string policy = "quanta";  // quanta | gpu
  std::string fits_path = "bench/results/fits.json";
  std::string out_path;  // default bench/results/demo_<policy>.csv
  std::string events_path;  // "" = no events, "-" = stdout, else a file (JSON lines)
};

/// GPU contention demo: streams blur/voxel/matmul frames, turns a GPU hog on and off and
/// writes one CSV row per task; optionally also the
/// dashboard event stream (protocol/PROTOCOL.md). Returns a process exit code.
int run_demo(const Config& cfg, const DemoOptions& opts);

}  // namespace quanta

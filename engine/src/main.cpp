#include "quanta/bench/benchmark_runner.hpp"
#include "quanta/config.hpp"
#include "quanta/demo/demo.hpp"
#include "quanta/live/live.hpp"

#include <exception>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void print_usage() {
  std::cout << "Usage: quanta-engine <command> [options]\n"
            << "Commands:\n"
            << "  bench   --workload <blur|voxel|matmul|all> --out <path> [--target <cpu|gpu|both>]\n"
            << "          [--iters <N>] [--warmup <W>]\n"
            << "  fit     --in <results_dir> --out <fits.json>\n"
            << "  verify  --fits <fits.json> [--results <results_dir>]\n"
            << "  demo    [--policy <quanta|gpu>] [--seconds S] [--hog-start S] [--hog-end S]\n"
            << "          [--fits <fits.json>] [--out <path>] [--events <path|->]\n"
            << "  live    [--fits <fits.json>] [--robot-port 7879] [--robot-token T] [--robot-host H]\n"
            << "          JSON-line commands on stdin, events on stdout; robots connect to\n"
            << "          ws://<this machine>:<robot-port>/ (0 = off)\n";
}

}  // namespace

static int run(int argc, char** argv) {
  if (argc < 2) {
    print_usage();
    return 1;
  }

  const std::string cmd = argv[1];
  quanta::Config cfg;

  if (cmd == "bench") {
    quanta::BenchmarkOptions opts;
    for (int i = 2; i < argc; ++i) {
      const std::string arg = argv[i];
      if (arg == "--workload" && i + 1 < argc) {
        opts.workload_name = argv[++i];
      } else if (arg == "--out" && i + 1 < argc) {
        opts.out_path = argv[++i];
      } else if (arg == "--target" && i + 1 < argc) {
        opts.target_mode = argv[++i];
      } else if (arg == "--iters" && i + 1 < argc) {
        opts.measure_iters = std::stoi(argv[++i]);
      } else if (arg == "--warmup" && i + 1 < argc) {
        opts.warmup_iters = std::stoi(argv[++i]);
      }
    }
    return quanta::run_benchmarks(cfg, opts);
  }

  if (cmd == "fit") {
    std::string in_dir = "bench/results";
    std::string out_json = "bench/results/fits.json";
    for (int i = 2; i < argc; ++i) {
      const std::string arg = argv[i];
      if (arg == "--in" && i + 1 < argc) {
        in_dir = argv[++i];
      } else if (arg == "--out" && i + 1 < argc) {
        out_json = argv[++i];
      }
    }
    return quanta::run_fit_command(in_dir, out_json);
  }

  if (cmd == "verify") {
    std::string fits_json = "bench/results/fits.json";
    std::string results_dir = "bench/results";
    for (int i = 2; i < argc; ++i) {
      const std::string arg = argv[i];
      if (arg == "--fits" && i + 1 < argc) {
        fits_json = argv[++i];
      } else if (arg == "--results" && i + 1 < argc) {
        results_dir = argv[++i];
      }
    }
    return quanta::run_verify_command(cfg, fits_json, results_dir);
  }

  if (cmd == "demo") {
    quanta::DemoOptions opts;
    for (int i = 2; i < argc; ++i) {
      const std::string arg = argv[i];
      if (arg == "--policy" && i + 1 < argc) {
        opts.policy = argv[++i];
      } else if (arg == "--seconds" && i + 1 < argc) {
        opts.seconds = std::stod(argv[++i]);
      } else if (arg == "--hog-start" && i + 1 < argc) {
        opts.hog_start_s = std::stod(argv[++i]);
      } else if (arg == "--hog-end" && i + 1 < argc) {
        opts.hog_end_s = std::stod(argv[++i]);
      } else if (arg == "--fits" && i + 1 < argc) {
        opts.fits_path = argv[++i];
      } else if (arg == "--out" && i + 1 < argc) {
        opts.out_path = argv[++i];
      } else if (arg == "--events" && i + 1 < argc) {
        opts.events_path = argv[++i];
      }
    }
    return quanta::run_demo(cfg, opts);
  }

  if (cmd == "live") {
    std::string fits = "bench/results/fits.json";
    quanta::LiveOptions opt;
    opt.robot_port = 7879;
    for (int i = 2; i < argc; ++i) {
      const std::string arg = argv[i];
      if (arg == "--fits" && i + 1 < argc) fits = argv[++i];
      else if (arg == "--robot-port" && i + 1 < argc) opt.robot_port = std::atoi(argv[++i]);
      else if (arg == "--robot-token" && i + 1 < argc) opt.robot_token = argv[++i];
      else if (arg == "--robot-host" && i + 1 < argc) opt.robot_host = argv[++i];
    }
    if (opt.robot_port < 0 || opt.robot_port > 65535) opt.robot_port = 0;
    return quanta::run_live(cfg, fits, std::cin, std::cout, opt);
  }

  print_usage();
  return 1;
}

int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {  // e.g. QUANTA_CUDA_CHECK; report instead of abort()
    std::cerr << "[ERROR] " << e.what() << "\n";
    return 1;
  }
}

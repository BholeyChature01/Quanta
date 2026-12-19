#include "quanta/demo/demo.hpp"

#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <thread>

#include "quanta/scheduler/cost_model.hpp"
#include "quanta/profiler/cpu_monitor.hpp"
#include "quanta/telemetry/events.hpp"
#include "quanta/profiler/gpu_monitor.hpp"
#include "quanta/demo/session.hpp"
#include "quanta/telemetry/telemetry.hpp"
#include "quanta/workload.hpp"

namespace quanta {

int run_demo(const Config& cfg, const DemoOptions& opts) {
  if (opts.policy != "quanta" && opts.policy != "gpu") {
    std::cerr << "[ERROR] --policy must be quanta or gpu\n";
    return 1;
  }
  if (!(opts.fps > 0.0) || !(opts.seconds > 0.0) || opts.probe_every_frames < 1) {
    std::cerr << "[ERROR] --seconds and fps must be > 0\n";
    return 1;
  }
  sched::CostModel model;
  if (!model.load_json(opts.fits_path)) {
    std::cerr << "[ERROR] cannot load fits from " << opts.fits_path << "\n";
    return 1;
  }
  const bool has_gpu = cuda_is_available();
  if (opts.policy == "gpu" && !has_gpu) {
    std::cerr << "[ERROR] --policy gpu needs a CUDA GPU; none available in this build/machine\n";
    return 1;
  }
  if (has_gpu) init_cuda_context();
  const std::string out_path =
      opts.out_path.empty() ? "bench/results/demo_" + opts.policy + ".csv" : opts.out_path;
  std::ofstream csv(out_path);
  if (!csv.is_open()) {
    std::cerr << "[ERROR] cannot write " << out_path << "\n";
    return 1;
  }
  // Optional event stream (same events as `live`): "-" = stdout.
  std::ofstream events_file;
  std::ostream* events_out = nullptr;
  if (opts.events_path == "-") {
    events_out = &std::cout;
  } else if (!opts.events_path.empty()) {
    events_file.open(opts.events_path);
    if (!events_file.is_open()) {
      std::cerr << "[ERROR] cannot write " << opts.events_path << "\n";
      return 1;
    }
    events_out = &events_file;
  }

  GpuLoadMonitor gpu_monitor;  // NVML; load stays unknown (< 0) without a GPU
  TelemetryAggregator telemetry;
  DemoSession session(cfg, model, opts.policy, has_gpu, gpu_monitor,
                      events_out ? &telemetry : nullptr, opts.probe_every_frames,
                      opts.hog_kernel_ms);

  std::unique_ptr<EventEmitter> emitter;
  std::unique_ptr<CpuMonitor> cpu_monitor;
  std::unique_ptr<TelemetryThread> telemetry_thread;
  if (events_out) {
    emitter = std::make_unique<EventEmitter>(*events_out, cfg);
    cpu_monitor = std::make_unique<CpuMonitor>();
    emitter->hello(session.workloads_info(), has_gpu, has_gpu ? get_gpu_name() : "");
    emitter->mode_changed("demo", true, "timed");
    auto last = std::chrono::steady_clock::now();
    telemetry_thread = std::make_unique<TelemetryThread>(cfg.telemetry_hz, [&, last]() mutable {
      const auto now = std::chrono::steady_clock::now();
      const double window_ms = std::chrono::duration<double, std::milli>(now - last).count();
      last = now;
      emitter->tick(&session, summarise(telemetry.swap()), window_ms, gpu_monitor.stats(),
                    cpu_monitor->utilisation());
    });
  }

  const auto t0 = exec::Clock::now();
  const auto frame_period = std::chrono::duration<double>(1.0 / opts.fps);
  const auto frames = static_cast<int64_t>(opts.seconds * opts.fps);
  for (int64_t frame = 0; frame < frames; ++frame) {
    std::this_thread::sleep_until(
        t0 + std::chrono::duration_cast<exec::Clock::duration>(frame_period * frame));
    const double now_s =
        std::chrono::duration<double>(exec::Clock::now() - t0).count();
    const bool want_hog = has_gpu && now_s >= opts.hog_start_s && now_s < opts.hog_end_s;
    if (want_hog != session.hog()) {
      if (!session.set_hog(want_hog)) {
        if (want_hog) std::cerr << "[WARN] gpu hog failed to start\n";
      } else if (emitter) {
        emitter->mode_changed("hog", want_hog, "timed");
      }
    }
    session.step(frame);
  }
  const bool hog_was_on = session.hog();
  session.finish();
  telemetry_thread.reset();  // final tick done before the summary
  const DemoSummary sum = session.summary();
  if (emitter) {
    if (hog_was_on) emitter->mode_changed("hog", false, "demo ended");
    emitter->mode_changed("demo", false, "timed");
    emitter->demo_summary(opts.policy, sum);
  }

  csv << "policy,frame,workload,size,target,hog,t_submit_ms,queue_wait_ms,exec_ms,latency_ms,"
         "predicted_ms,deadline_ms,missed,decision_us,scale,gpu_load,status\n";
  csv << std::fixed << std::setprecision(4);
  for (const DemoRow& r : session.rows()) {
    const bool missed = r.status == "ok" && r.latency_ms > cfg.frame_deadline_ms;
    csv << opts.policy << ',' << r.frame << ',' << r.workload << ',' << r.size << ','
        << target_to_string(r.target) << ',' << (r.hog ? 1 : 0) << ',' << r.t_submit_ms << ','
        << r.queue_wait_ms << ',' << r.exec_ms << ',' << r.latency_ms << ',' << r.predicted_ms
        << ',' << cfg.frame_deadline_ms << ',' << (missed ? 1 : 0) << ',' << r.decision_us << ','
        << r.scale << ',' << r.gpu_load << ',' << r.status << '\n';
  }
  if (!csv.good()) {
    std::cerr << "[ERROR] failed writing " << out_path << "\n";
    return 1;
  }
  // With events on stdout, the human summary goes to stderr so stdout stays JSON lines only.
  std::ostream& log = opts.events_path == "-" ? std::cerr : std::cout;
  log << "[DEMO] policy=" << opts.policy << " tasks=" << sum.tasks << " misses=" << sum.misses
      << " fallbacks=" << sum.fallbacks << " errors=" << sum.errors
      << " decision_us p50=" << sum.decision_us_p50 << " p99=" << sum.decision_us_p99
      << " hog_max_kernel_ms=" << sum.hog_max_kernel_ms << " -> " << out_path << "\n";
  return sum.errors == 0 ? 0 : 1;
}

}  // namespace quanta

#include "quanta/demo/session.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <utility>

#include "quanta/workloads/gpu_hog.hpp"

namespace quanta {
namespace {

double ms_between(exec::Clock::time_point a, exec::Clock::time_point b) {
  return std::chrono::duration<double, std::milli>(b - a).count();
}

}  // namespace

DemoSession::DemoSession(const Config& cfg, sched::CostModel& model, std::string policy,
                         bool has_gpu, GpuLoadMonitor& gpu_monitor,
                         TelemetryAggregator* telemetry, int probe_every_frames,
                         double hog_kernel_ms)
    : cfg_(cfg),
      model_(model),
      policy_(std::move(policy)),
      has_gpu_(has_gpu),
      gpu_monitor_(gpu_monitor),
      telemetry_(telemetry),
      probe_every_frames_(std::max(1, probe_every_frames)),
      hog_kernel_ms_(hog_kernel_ms),
      scheduler_(cfg, model),
      hysteresis_(cfg),
      t0_(exec::Clock::now()) {
  // blur and voxel run faster on the GPU at idle, so contention can push them to the CPU;
  // matmul is faster on the CPU at every swept size (bench/results/matmul.csv) and stays there.
  auto add = [this](std::unique_ptr<Workload> wl, size_t size_param) {
    auto in = std::make_shared<const WorkloadInput>(wl->make_input(size_param));
    const size_t n = wl->size_units(*in);
    streams_.push_back({std::move(wl), std::move(in), n});
  };
  add(make_blur_workload(), 1048576);
  add(make_voxel_workload(), 1048576);
  add(make_matmul_workload(), 2097152);

  targets_ = {Target::Cpu};
  if (has_gpu_) targets_.push_back(Target::Gpu);
  cpu_ex_ = std::make_unique<exec::Executor>(Target::Cpu, model_, cfg_);
  if (has_gpu_) gpu_ex_ = std::make_unique<exec::Executor>(Target::Gpu, model_, cfg_);
}

DemoSession::~DemoSession() { finish(); }

exec::Executor& DemoSession::executor_for(Target t) const {
  return t == Target::Gpu ? *gpu_ex_ : *cpu_ex_;
}

double DemoSession::queued_ms(Target t) const {
  if (t == Target::Gpu) return gpu_ex_ ? gpu_ex_->queued_ms() : 0.0;
  return t == Target::Cpu ? cpu_ex_->queued_ms() : 0.0;
}

void DemoSession::record(DemoRow row) {
  if (telemetry_) {
    TaskSample s;
    s.workload = row.workload;
    s.target = row.target;
    s.latency_ms = row.latency_ms;
    s.predicted_ms = row.predicted_ms;
    s.probe = row.status == "probe";
    s.fallback = row.status == "fallback";
    s.error = row.status.rfind("error", 0) == 0;
    s.missed = row.status == "ok" && row.latency_ms > cfg_.frame_deadline_ms;
    telemetry_->add(std::move(s));
  }
  std::lock_guard<std::mutex> lock(mu_);
  rows_.push_back(std::move(row));
}

void DemoSession::submit(Stream& st, const sched::PlacementDecision& d, const DemoRow& base,
                         Target t, bool probe) {
  const sched::TargetEstimate* est = nullptr;
  for (const auto& c : d.candidates)
    if (c.target == t) est = &c;
  DemoRow row = base;
  row.target = t;
  row.predicted_ms = est ? est->t_total_ms : 0.0;
  row.status = probe ? "probe" : "ok";
  const double compute_ms = est ? est->t_compute_ms : 0.0;
  executor_for(t).submit({next_id_++, st.workload.get(), st.input, st.size_units, compute_ms,
                          [this, row](const exec::TaskResult& r) mutable {
                            row.queue_wait_ms = ms_between(r.submitted, r.started);
                            row.exec_ms = ms_between(r.started, r.finished);
                            row.latency_ms = ms_between(r.submitted, r.finished);
                            row.scale = model_.scale(row.workload, r.target);
                            if (r.status == exec::TaskStatus::Error)
                              row.status = "error: " + r.error;
                            record(std::move(row));
                          }});
}

void DemoSession::step(int64_t frame) {
  auto queue_ms = [this](Target t) { return executor_for(t).queued_ms(); };
  auto load = [this](Target t) { return t == Target::Gpu ? gpu_monitor_.load() : -1.0; };
  auto overrun_ms = [this](Target t) { return executor_for(t).overrun_ms(); };
  struct Probe {
    size_t stream;
    sched::PlacementDecision decision;
    DemoRow base;
    Target target;
  };
  std::vector<Probe> probes;

  for (size_t s = 0; s < streams_.size(); ++s) {
    Stream& st = streams_[s];
    const std::string name = st.workload->name();
    const auto d0 = exec::Clock::now();
    const sched::PlacementDecision d =
        scheduler_.decide(name, st.size_units, targets_, queue_ms, load, overrun_ms);
    const Target target = policy_ == "gpu" ? Target::Gpu : hysteresis_.apply(name, d);
    const double decision_us =
        std::chrono::duration<double, std::micro>(exec::Clock::now() - d0).count();
    {
      std::lock_guard<std::mutex> lock(mu_);
      PlacementSnapshot snap{name, st.size_units, d, d.chosen, target};
      auto it = std::find_if(placements_.begin(), placements_.end(),
                             [&](const PlacementSnapshot& p) { return p.workload == name; });
      if (it == placements_.end()) placements_.push_back(std::move(snap));
      else *it = std::move(snap);
    }

    DemoRow base;
    base.frame = frame;
    base.workload = name;
    base.size = st.size_units;
    base.hog = hog_on_;
    base.t_submit_ms = ms_between(t0_, exec::Clock::now());
    base.decision_us = decision_us;
    base.gpu_load = gpu_monitor_.load();

    if (target == Target::Fallback) {
      DemoRow row = base;
      row.target = Target::Fallback;
      row.status = "fallback";  // a robot-side fallback would run here (Phase 3)
      record(std::move(row));
    } else {
      submit(st, d, base, target, false);
    }
    if (policy_ == "quanta" && frame % probe_every_frames_ == 0) {
      for (Target t : targets_)
        if (t != target) probes.push_back({s, d, base, t});
    }
  }
  // Probes go in after all of this frame's real tasks, so FIFO order keeps them from delaying
  // real work of the same frame.
  for (const Probe& p : probes) submit(streams_[p.stream], p.decision, p.base, p.target, true);
}

bool DemoSession::set_hog(bool on) {
  if (on == hog_on_) return true;
  if (on) {
    if (!has_gpu_ || finished_) return false;
    hog_on_ = start_gpu_hog(hog_kernel_ms_);
    return hog_on_;
  }
  stop_gpu_hog();
  hog_max_kernel_ms_ = std::max(hog_max_kernel_ms_, gpu_hog_max_kernel_ms());
  hog_on_ = false;
  return true;
}

void DemoSession::finish() {
  if (finished_) return;
  set_hog(false);
  finished_ = true;
  cpu_ex_->drain();
  if (gpu_ex_) gpu_ex_->drain();
}

DemoSummary DemoSession::summary() const {
  DemoSummary s;
  s.hog_max_kernel_ms = hog_max_kernel_ms_;
  std::vector<double> lat, dec;
  std::lock_guard<std::mutex> lock(mu_);
  for (const DemoRow& r : rows_) {
    const bool counted = r.status == "ok";
    if (r.status != "probe") dec.push_back(r.decision_us);
    if (counted) lat.push_back(r.latency_ms);
    s.tasks += counted;
    s.misses += counted && r.latency_ms > cfg_.frame_deadline_ms;
    s.fallbacks += r.status == "fallback";
    s.errors += r.status.rfind("error", 0) == 0;
  }
  s.latency_p50_ms = percentile(lat, 50);
  s.latency_p95_ms = percentile(lat, 95);
  s.latency_p99_ms = percentile(lat, 99);
  s.decision_us_p50 = percentile(dec, 50);
  s.decision_us_p99 = percentile(dec, 99);
  return s;
}

std::vector<DemoRow> DemoSession::rows() const {
  std::vector<DemoRow> out;
  {
    std::lock_guard<std::mutex> lock(mu_);
    out = rows_;
  }
  std::sort(out.begin(), out.end(), [](const DemoRow& a, const DemoRow& b) {
    if (a.frame != b.frame) return a.frame < b.frame;
    if (a.workload != b.workload) return a.workload < b.workload;
    return a.status < b.status;
  });
  return out;
}

std::vector<PlacementSnapshot> DemoSession::latest_placements() const {
  std::lock_guard<std::mutex> lock(mu_);
  return placements_;
}

std::vector<std::string> DemoSession::workloads() const {
  std::vector<std::string> out;
  for (const Stream& s : streams_) out.push_back(s.workload->name());
  return out;
}

std::vector<WorkloadInfo> DemoSession::workloads_info() const {
  std::vector<WorkloadInfo> out;
  for (const Stream& s : streams_)
    out.push_back({s.workload->name(), s.size_units, s.workload->unit_name()});
  return out;
}

std::vector<WorkloadInfo> DemoSession::stream_names() {
  std::vector<WorkloadInfo> out;
  const std::unique_ptr<Workload> wls[] = {make_blur_workload(), make_voxel_workload(),
                                           make_matmul_workload()};
  for (const auto& wl : wls) out.push_back({wl->name(), 0, wl->unit_name()});
  return out;
}

}  // namespace quanta

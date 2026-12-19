#include "quanta/executors/executor.hpp"

#include <algorithm>
#include <exception>
#include <iostream>

namespace quanta {
namespace exec {

Executor::Executor(Target target, sched::CostModel& model, const Config& cfg)
    : target_(target), model_(model), cfg_(cfg), worker_([this] { loop(); }) {}

Executor::~Executor() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    stop_ = true;
  }
  work_cv_.notify_all();
  worker_.join();
}

void Executor::submit(Task task) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    queue_.emplace_back(std::move(task), Clock::now());
  }
  work_cv_.notify_one();
}

double Executor::queued_ms() const {
  std::lock_guard<std::mutex> lock(mu_);
  double waiting = 0.0;
  for (const auto& item : queue_) waiting += item.first.predicted_ms;
  if (!running_) return waiting;
  const double elapsed =
      std::chrono::duration<double, std::milli>(Clock::now() - running_start_).count();
  if (elapsed <= running_pred_ms_) return waiting + (running_pred_ms_ - elapsed);
  // The running task has overrun: this target is at least elapsed/predicted slower than the
  // model says right now, so price the waiting work at that rate (before any task completes).
  return running_pred_ms_ > 0.0 ? waiting * (elapsed / running_pred_ms_) : waiting;
}

void Executor::drain() {
  std::unique_lock<std::mutex> lock(mu_);
  idle_cv_.wait(lock, [this] { return queue_.empty() && !running_; });
}

double Executor::overrun_ms() const {
  std::lock_guard<std::mutex> lock(mu_);
  if (!running_) return 0.0;
  const double elapsed =
      std::chrono::duration<double, std::milli>(Clock::now() - running_start_).count();
  return std::max(0.0, elapsed - running_pred_ms_);
}

void Executor::loop() {
  for (;;) {
    std::unique_lock<std::mutex> lock(mu_);
    work_cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
    if (queue_.empty()) return;  // stop_ set and nothing left to drain
    Task task = std::move(queue_.front().first);
    const Clock::time_point submitted = queue_.front().second;
    queue_.pop_front();
    running_ = true;
    running_pred_ms_ = task.predicted_ms;
    running_start_ = Clock::now();
    lock.unlock();

    TaskResult r;
    r.id = task.id;
    r.target = target_;
    r.submitted = submitted;
    r.started = Clock::now();
    try {
      WorkloadOutput out;
      if (target_ == Target::Gpu) {
        r.timing = task.workload->run_gpu(*task.input, out);
        if (!r.timing.gpu_available) {
          r.status = TaskStatus::Error;
          r.error = "gpu unavailable";
        }
      } else {
        r.timing = task.workload->run_cpu(*task.input, out, cfg_.effective_omp_threads());
      }
    } catch (const std::exception& e) {
      r.status = TaskStatus::Error;
      r.error = e.what();
    } catch (...) {
      r.status = TaskStatus::Error;
      r.error = "unknown";
    }
    r.finished = Clock::now();

    if (r.status == TaskStatus::Ok) {
      // Wall time, not kernel time: buffer setup in run_gpu is real busy time for this target.
      const double wall_ms =
          std::chrono::duration<double, std::milli>(r.finished - r.started).count();
      model_.observe(task.workload->name(), target_, task.size_units, wall_ms, cfg_.ema_alpha);
    }
    if (task.on_done) {
      try {
        task.on_done(r);
      } catch (...) {
        std::cerr << "[ERROR] executor: on_done callback threw for task " << r.id << "\n";
      }
    }

    lock.lock();
    running_ = false;
    if (queue_.empty()) idle_cv_.notify_all();
  }
}

}  // namespace exec
}  // namespace quanta

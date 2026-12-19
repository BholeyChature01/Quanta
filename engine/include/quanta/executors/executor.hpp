#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "quanta/config.hpp"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/workload.hpp"

namespace quanta {
namespace exec {

using Clock = std::chrono::steady_clock;

enum class TaskStatus { Ok, Error };

struct TaskResult {
  uint64_t id = 0;
  Target target = Target::Cpu;
  TaskStatus status = TaskStatus::Ok;
  std::string error;      // set when status == Error
  WorkloadResult timing;  // from run_cpu/run_gpu
  Clock::time_point submitted, started, finished;
};

struct Task {
  uint64_t id = 0;
  Workload* workload = nullptr;  // not owned; stateless
  std::shared_ptr<const WorkloadInput> input;
  size_t size_units = 0;
  double predicted_ms = 0.0;                       // scaled compute prediction, feeds queued_ms()
  std::function<void(const TaskResult&)> on_done;  // called on the worker thread
};

/// One worker thread + FIFO queue for one target (CPU or GPU). Never throws across threads:
/// a failing task reports TaskStatus::Error and the executor keeps serving.
class Executor {
 public:
  Executor(Target target, sched::CostModel& model, const Config& cfg);
  ~Executor();  // drains queued tasks, then joins
  Executor(const Executor&) = delete;
  Executor& operator=(const Executor&) = delete;

  void submit(Task task);
  /// Predicted ms of waiting tasks + predicted remainder of the running task (T_queue,d).
  /// If the running task has overrun its prediction, waiting work is scaled by the overrun.
  double queued_ms() const;
  /// How far the running task is past its prediction, in ms (0 when idle or on time).
  double overrun_ms() const;
  /// Blocks until the queue is empty and the worker is idle.
  void drain();
  Target target() const { return target_; }

 private:
  void loop();

  const Target target_;
  sched::CostModel& model_;
  const Config& cfg_;

  mutable std::mutex mu_;
  std::condition_variable work_cv_;
  std::condition_variable idle_cv_;
  std::deque<std::pair<Task, Clock::time_point>> queue_;  // task + submit time
  bool running_ = false;
  double running_pred_ms_ = 0.0;
  Clock::time_point running_start_;
  bool stop_ = false;
  std::thread worker_;
};

}  // namespace exec
}  // namespace quanta

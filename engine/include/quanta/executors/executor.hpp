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
  std::string error;
  WorkloadResult timing;
  Clock::time_point submitted, started, finished;
};

struct Task {
  uint64_t id = 0;
  Workload* workload = nullptr;
  std::shared_ptr<const WorkloadInput> input;
  size_t size_units = 0;
  double predicted_ms = 0.0;
  std::function<void(const TaskResult&)> on_done;
};

class Executor {
 public:
  Executor(Target target, sched::CostModel& model, const Config& cfg);
  ~Executor();
  Executor(const Executor&) = delete;
  Executor& operator=(const Executor&) = delete;

  void submit(Task task);
  double queued_ms() const;
  double overrun_ms() const;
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
  std::deque<std::pair<Task, Clock::time_point>> queue_;
  bool running_ = false;
  double running_pred_ms_ = 0.0;
  Clock::time_point running_start_;
  bool stop_ = false;
  std::thread worker_;
};

}
}

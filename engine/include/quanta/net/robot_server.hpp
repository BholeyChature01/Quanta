#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "quanta/config.hpp"
#include "quanta/scheduler/cost_model.hpp"
#include "quanta/net/link_model.hpp"
#include "quanta/net/robot_brain.hpp"

namespace ix {
class WebSocket;
class WebSocketServer;
}  // namespace ix

namespace quanta {

/// Robot link endpoint (`live --robot-port`): a WebSocket server that accepts one robot, runs its
/// RobotBrain on a service thread, PINGs every 25 ms and sends everything through the fault
/// injector (NetFault). Robots on the LAN connect to ws://<laptop>:<port>/.
class RobotServer {
 public:
  using LogFn = std::function<void(const std::string&)>;
  RobotServer(const Config& cfg, const sched::CostModel& fits, bool has_gpu,
              std::function<double()> gpu_load, int port, const std::string& host,
              const std::string& token, LogFn log = {});
  ~RobotServer();
  RobotServer(const RobotServer&) = delete;
  RobotServer& operator=(const RobotServer&) = delete;

  bool start(std::string& err);
  void stop();
  void set_fault(const NetFault& f);
  /// Robot placement policy (Phase 4 baselines); thread-safe, applies from the next frame.
  void set_policy(RobotPolicy p) { brain_.set_policy(p); }
  RobotSnapshot snapshot();

 private:
  enum class Kind { Message, Close };
  struct Event {
    Kind kind = Kind::Message;
    std::string conn;
    std::weak_ptr<ix::WebSocket> ws;
    std::string peer;
    std::vector<uint8_t> bytes;
    uint64_t recv_us = 0;
    bool is_frame = false;
  };
  struct Outgoing {
    uint64_t release_us = 0;
    std::vector<uint8_t> bytes;
  };

  void on_message(std::weak_ptr<ix::WebSocket> ws, const std::string& conn,
                  const std::string& peer, bool close, bool binary, const std::string& data);
  void service_loop();
  void delay_loop();
  void handle(Event& e);
  void send(std::vector<uint8_t> bytes);  // through the fault injector
  void refuse(const Event& e, const std::string& why);
  void publish();

  const Config& cfg_;
  const int port_;
  const std::string host_, token_;
  LogFn log_;
  std::unique_ptr<ix::WebSocketServer> server_;
  RobotBrain brain_;  // service thread only

  std::mutex mu_;  // events_, active_, fault_, stop_
  std::condition_variable cv_;
  std::deque<Event> events_;
  std::string active_conn_, active_peer_;
  std::weak_ptr<ix::WebSocket> active_ws_;
  NetFault fault_;
  bool stop_ = false;
  bool started_ = false;
  std::atomic<uint64_t> dropped_in_{0}, frames_replaced_{0}, decode_errors_{0}, refused_{0};

  std::mutex out_mu_;  // out_, last_release_
  std::condition_variable out_cv_;
  std::deque<Outgoing> out_;
  uint64_t last_release_us_ = 0;
  std::mt19937 rng_{12345};
  std::atomic<uint64_t> dropped_out_{0};

  uint32_t ping_seq_ = 0;
  uint64_t pings_ = 0, pongs_ = 0;

  std::mutex snap_mu_;
  RobotSnapshot snap_;

  std::thread service_, delay_;
};

}  // namespace quanta

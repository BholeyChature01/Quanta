// WebSocket link to the QUANTA engine for Linux / Windows robot programs (IXWebSocket).
// Reconnects automatically. Received messages are queued and handed to Robot::update() on your
// thread; nothing here touches the motors.
#pragma once

#include <stdint.h>

#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "quanta/transport.h"

namespace ix {
class WebSocket;
}

namespace quanta {

/// Monotonic microseconds (std::chrono::steady_clock) for Robot's clock.
uint64_t steady_now_us();

class WsTransport : public Transport {
 public:
  /// url: "ws://<laptop-ip>:7879/" (the address `quanta start` prints).
  explicit WsTransport(const std::string& url);
  ~WsTransport() override;
  WsTransport(const WsTransport&) = delete;
  WsTransport& operator=(const WsTransport&) = delete;

  bool connected() override;
  bool send(const std::vector<uint8_t>& msg) override;
  bool receive(std::vector<uint8_t>& msg) override;
  uint64_t last_receive_us() const override { return last_us_; }
  bool answers_pings() const override { return true; }

 private:
  std::unique_ptr<ix::WebSocket> ws_;
  std::mutex mu_;
  std::deque<std::pair<uint64_t, std::vector<uint8_t>>> inbox_;  // (arrival µs, message)
  uint64_t last_us_ = 0;
};

}  // namespace quanta

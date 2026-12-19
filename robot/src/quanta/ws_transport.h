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

uint64_t steady_now_us();

class WsTransport : public Transport {
 public:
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
  std::deque<std::pair<uint64_t, std::vector<uint8_t>>> inbox_;
  uint64_t last_us_ = 0;
};

}

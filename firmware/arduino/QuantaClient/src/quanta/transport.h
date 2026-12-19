#pragma once

#include <stdint.h>

#include <vector>

namespace quanta {

class Transport {
 public:
  virtual ~Transport() = default;
  virtual void poll() {}
  virtual bool connected() = 0;
  virtual bool send(const std::vector<uint8_t>& msg) = 0;
  virtual bool receive(std::vector<uint8_t>& msg) = 0;
  virtual uint64_t last_receive_us() const { return 0; }
  virtual bool answers_pings() const { return false; }
};

}

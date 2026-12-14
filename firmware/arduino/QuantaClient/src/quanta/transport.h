// How the robot library talks to the engine. One implementation per platform:
// Linux/Windows (robot/linux/ws_transport.h, IXWebSocket) and Arduino (QuantaClient.h, WebSockets).
#pragma once

#include <stdint.h>

#include <vector>

namespace quanta {

class Transport {
 public:
  virtual ~Transport() = default;
  /// Run pending network work (Arduino: the WebSocket loop). Called from Robot::update().
  virtual void poll() {}
  virtual bool connected() = 0;
  /// One binary WebSocket message. Returns false if it could not be queued.
  virtual bool send(const std::vector<uint8_t>& msg) = 0;
  /// Next received binary message, if any. Called only from the robot's own thread.
  virtual bool receive(std::vector<uint8_t>& msg) = 0;
  /// When the message last returned by receive() arrived, in the Robot's clock (µs); 0 if the
  /// transport does not know (then the Robot uses the time it read the message). Used only to
  /// measure link latency, never to decide whether a command is still valid.
  virtual uint64_t last_receive_us() const { return 0; }
  /// True if the transport answers PING itself (on its network thread, so RTT measures the link,
  /// not the robot's loop). It must still hand the PING to receive(): it proves the engine is alive.
  virtual bool answers_pings() const { return false; }
};

}  // namespace quanta

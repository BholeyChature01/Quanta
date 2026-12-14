// Small WebSocket client (RFC 6455, ws:// only, binary messages) for boards without a WebSocket
// library. step() does all network work and is meant to run on its own task/thread; the robot's
// loop only touches the message queues, so a slow connect never delays the safety checks
// (CLAUDE.md §8 rule 1). Never touches the motors.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "quanta/transport.h"

namespace quanta {

/// A byte pipe to the laptop: Arduino WiFiClient, or a desktop socket in tests.
class ByteStream {
 public:
  virtual ~ByteStream() = default;
  /// TCP connect. May block (it runs on the network task).
  virtual bool open(const char* host, uint16_t port) = 0;
  virtual bool isOpen() = 0;
  /// Bytes readable now without blocking.
  virtual int available() = 0;
  /// Reads up to n bytes (at most available()); returns the count.
  virtual int read(uint8_t* buf, size_t n) = 0;
  /// Writes all n bytes or returns false.
  virtual bool write(const uint8_t* buf, size_t n) = 0;
  virtual void close() = 0;
};

class WsClient : public Transport {
 public:
  using NowUs = std::function<uint64_t()>;
  using Random32 = std::function<uint32_t()>;

  WsClient(ByteStream& io, NowUs now_us, Random32 random32);
  void setServer(const std::string& host, uint16_t port, const std::string& path = "/");

  /// One round of network work: connect + handshake (retry with 250..2000 ms backoff), write
  /// queued messages, read and dispatch frames. Returns quickly; call it in a loop.
  void step();

  bool connected() override { return state_ == State::Open; }
  /// Queues one binary message (copied). False if not connected or the queue is full.
  bool send(const std::vector<uint8_t>& msg) override;
  bool receive(std::vector<uint8_t>& msg) override;
  uint64_t last_receive_us() const override { return last_us_; }
  bool answers_pings() const override { return true; }

  /// Engine -> robot messages are < 100 bytes; anything bigger is a broken peer.
  static constexpr size_t kMaxInbound = 4096;
  static constexpr size_t kMaxOutbox = 4;
  static constexpr size_t kMaxInbox = 64;

 private:
  enum class State : uint8_t { Closed, Handshake, Open };

  void fail(uint64_t now);
  bool start_handshake();
  void read_handshake(uint64_t now);
  void read_frames(uint64_t now);
  bool write_frame(uint8_t opcode, const uint8_t* data, size_t n);
  void deliver(std::vector<uint8_t>&& payload, uint64_t now);

  ByteStream& io_;
  NowUs now_;
  Random32 rnd_;
  std::string host_, path_ = "/";
  uint16_t port_ = 7879;

  std::atomic<State> state_{State::Closed};
  uint64_t next_try_us_ = 0, deadline_us_ = 0;
  uint32_t backoff_ms_ = 250;
  std::string reply_;          // handshake response so far
  std::vector<uint8_t> rx_;    // bytes of frames not yet complete

  std::mutex mu_;
  std::deque<std::vector<uint8_t>> outbox_;
  std::deque<std::pair<uint64_t, std::vector<uint8_t>>> inbox_;  // (arrival µs, message)
  uint64_t last_us_ = 0;
};

}  // namespace quanta

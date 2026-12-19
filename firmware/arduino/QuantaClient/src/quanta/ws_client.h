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

class ByteStream {
 public:
  virtual ~ByteStream() = default;
  virtual bool open(const char* host, uint16_t port) = 0;
  virtual bool isOpen() = 0;
  virtual int available() = 0;
  virtual int read(uint8_t* buf, size_t n) = 0;
  virtual bool write(const uint8_t* buf, size_t n) = 0;
  virtual void close() = 0;
};

class WsClient : public Transport {
 public:
  using NowUs = std::function<uint64_t()>;
  using Random32 = std::function<uint32_t()>;

  WsClient(ByteStream& io, NowUs now_us, Random32 random32);
  void setServer(const std::string& host, uint16_t port, const std::string& path = "/");

  void step();

  bool connected() override { return state_ == State::Open; }
  bool send(const std::vector<uint8_t>& msg) override;
  bool receive(std::vector<uint8_t>& msg) override;
  uint64_t last_receive_us() const override { return last_us_; }
  bool answers_pings() const override { return true; }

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
  std::string reply_;
  std::vector<uint8_t> rx_;

  std::mutex mu_;
  std::deque<std::vector<uint8_t>> outbox_;
  std::deque<std::pair<uint64_t, std::vector<uint8_t>>> inbox_;
  uint64_t last_us_ = 0;
};

}

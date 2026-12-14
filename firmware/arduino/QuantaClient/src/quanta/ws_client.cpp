#include "quanta/ws_client.h"

#include <string.h>

#include <algorithm>

#include "quanta/protocol.h"

namespace quanta {

namespace {

constexpr uint64_t kHandshakeTimeoutUs = 2000000;
constexpr size_t kMaxReply = 1024;
constexpr uint32_t kMinBackoffMs = 250, kMaxBackoffMs = 2000;

std::string base64(const uint8_t* p, size_t n) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string o;
  for (size_t i = 0; i < n; i += 3) {
    const uint32_t v = (uint32_t(p[i]) << 16) | (i + 1 < n ? uint32_t(p[i + 1]) << 8 : 0) |
                       (i + 2 < n ? p[i + 2] : 0);
    o += t[(v >> 18) & 63];
    o += t[(v >> 12) & 63];
    o += i + 1 < n ? t[(v >> 6) & 63] : '=';
    o += i + 2 < n ? t[v & 63] : '=';
  }
  return o;
}

}  // namespace

WsClient::WsClient(ByteStream& io, NowUs now_us, Random32 random32)
    : io_(io), now_(std::move(now_us)), rnd_(std::move(random32)) {}

void WsClient::setServer(const std::string& host, uint16_t port, const std::string& path) {
  host_ = host;
  port_ = port;
  path_ = path.empty() ? "/" : path;
}

bool WsClient::send(const std::vector<uint8_t>& msg) {
  if (!connected()) return false;
  std::lock_guard<std::mutex> lk(mu_);
  if (outbox_.size() >= kMaxOutbox) return false;
  outbox_.push_back(msg);
  return true;
}

bool WsClient::receive(std::vector<uint8_t>& msg) {
  std::lock_guard<std::mutex> lk(mu_);
  if (inbox_.empty()) return false;
  last_us_ = inbox_.front().first;
  msg = std::move(inbox_.front().second);
  inbox_.pop_front();
  return true;
}

void WsClient::fail(uint64_t now) {
  io_.close();
  state_ = State::Closed;
  rx_.clear();
  reply_.clear();
  {
    std::lock_guard<std::mutex> lk(mu_);
    outbox_.clear();  // stale frames are worthless after a reconnect
  }
  next_try_us_ = now + uint64_t(backoff_ms_) * 1000;
  backoff_ms_ = std::min(backoff_ms_ * 2, kMaxBackoffMs);
}

bool WsClient::start_handshake() {
  uint8_t key[16];
  for (int i = 0; i < 16; i += 4) {
    const uint32_t r = rnd_();
    memcpy(key + i, &r, 4);
  }
  const std::string req = "GET " + path_ + " HTTP/1.1\r\nHost: " + host_ + ":" +
                          std::to_string(port_) +
                          "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                          "Sec-WebSocket-Key: " + base64(key, 16) +
                          "\r\nSec-WebSocket-Version: 13\r\n\r\n";
  return io_.write(reinterpret_cast<const uint8_t*>(req.data()), req.size());
}

void WsClient::read_handshake(uint64_t now) {
  uint8_t b;
  while (io_.available() > 0 && io_.read(&b, 1) == 1) {
    reply_ += static_cast<char>(b);
    if (reply_.size() >= 4 && reply_.compare(reply_.size() - 4, 4, "\r\n\r\n") == 0) {
      // shortcut: Sec-WebSocket-Accept is not verified (needs SHA-1); there is no TLS either, so
      // it would add no security on the LAN. Verify it if the client ever talks to proxies.
      if (reply_.compare(0, 12, "HTTP/1.1 101") != 0) return fail(now);
      reply_.clear();
      backoff_ms_ = kMinBackoffMs;
      state_ = State::Open;
      return;
    }
    if (reply_.size() > kMaxReply) return fail(now);
  }
  if (now > deadline_us_) fail(now);
}

bool WsClient::write_frame(uint8_t opcode, const uint8_t* data, size_t n) {
  uint8_t h[14];
  size_t k = 0;
  h[k++] = static_cast<uint8_t>(0x80 | opcode);  // FIN: never fragmented
  if (n < 126) {
    h[k++] = static_cast<uint8_t>(0x80 | n);
  } else if (n <= 0xffff) {
    h[k++] = 0x80 | 126;
    h[k++] = static_cast<uint8_t>(n >> 8);
    h[k++] = static_cast<uint8_t>(n);
  } else {
    h[k++] = 0x80 | 127;
    for (int i = 7; i >= 0; --i) h[k++] = static_cast<uint8_t>(uint64_t(n) >> (8 * i));
  }
  const uint32_t r = rnd_();
  uint8_t mask[4];
  memcpy(mask, &r, 4);
  memcpy(h + k, mask, 4);
  k += 4;
  if (!io_.write(h, k)) return false;
  uint8_t chunk[512];  // clients must mask every byte (RFC 6455 §5.3)
  for (size_t off = 0; off < n; off += sizeof chunk) {
    const size_t m = std::min(sizeof chunk, n - off);
    for (size_t i = 0; i < m; ++i) chunk[i] = data[off + i] ^ mask[(off + i) & 3];
    if (!io_.write(chunk, m)) return false;
  }
  return true;
}

void WsClient::deliver(std::vector<uint8_t>&& p, uint64_t now) {
  // PING is answered here, on the network task, so the engine measures the link and not how long
  // the robot's loop is busy (same as the Linux transport).
  if (p.size() == proto::kHeaderSize && p[6] == static_cast<uint8_t>(proto::MsgType::Ping) &&
      p[7] == 0) {
    proto::Decoded d;
    if (proto::decode(p.data(), p.size(), d)) {
      const auto pong = proto::encode_simple(proto::MsgType::Pong, d.header.seq, d.header.t_capture);
      if (!write_frame(0x2, pong.data(), pong.size())) return fail(now);
      // Still queued (answers_pings): the Robot counts it as proof the engine is alive.
    }
  }
  std::lock_guard<std::mutex> lk(mu_);
  if (inbox_.size() >= kMaxInbox) inbox_.pop_front();  // robot loop stalled: keep the newest
  inbox_.emplace_back(now, std::move(p));
}

void WsClient::read_frames(uint64_t now) {
  uint8_t buf[256];
  int n;
  while ((n = io_.available()) > 0) {
    const int got = io_.read(buf, std::min<size_t>(sizeof buf, static_cast<size_t>(n)));
    if (got <= 0) break;
    rx_.insert(rx_.end(), buf, buf + got);
    if (rx_.size() > kMaxInbound + 14) return fail(now);
  }
  while (rx_.size() >= 2) {
    const bool fin = rx_[0] & 0x80;
    const uint8_t op = rx_[0] & 0x0f;
    const bool masked = rx_[1] & 0x80;
    uint64_t len = rx_[1] & 0x7f;
    size_t h = 2;
    if (len == 126) {
      if (rx_.size() < 4) return;
      len = (uint64_t(rx_[2]) << 8) | rx_[3];
      h = 4;
    } else if (len == 127) {
      if (rx_.size() < 10) return;
      len = 0;
      for (int i = 0; i < 8; ++i) len = (len << 8) | rx_[2 + i];
      h = 10;
    }
    if (len > kMaxInbound) return fail(now);
    const size_t mh = masked ? 4 : 0;  // servers don't mask; tolerate it anyway
    if (rx_.size() < h + mh + len) return;
    std::vector<uint8_t> p(rx_.begin() + h + mh, rx_.begin() + h + mh + len);
    if (masked)
      for (size_t i = 0; i < p.size(); ++i) p[i] ^= rx_[h + (i & 3)];
    rx_.erase(rx_.begin(), rx_.begin() + h + mh + len);
    // shortcut: fragmented messages are refused; the engine never fragments (IXWebSocket sends
    // each message as one frame). Reassemble here if another server is ever used.
    if (!fin || op == 0x0) return fail(now);
    switch (op) {
      case 0x2:
        deliver(std::move(p), now);
        break;
      case 0x8:
        write_frame(0x8, nullptr, 0);
        return fail(now);
      case 0x9:
        if (!write_frame(0xA, p.data(), p.size())) return fail(now);
        break;
      default:  // text and pong: not used by the protocol
        break;
    }
    if (state_ != State::Open) return;
  }
}

void WsClient::step() {
  const uint64_t now = now_();
  switch (state_.load()) {
    case State::Closed:
      if (host_.empty() || now < next_try_us_) return;
      if (!io_.open(host_.c_str(), port_) || !start_handshake()) return fail(now_());
      state_ = State::Handshake;
      deadline_us_ = now_() + kHandshakeTimeoutUs;
      return;
    case State::Handshake:
      if (!io_.isOpen()) return fail(now);
      return read_handshake(now);
    case State::Open:
      break;
  }
  if (!io_.isOpen()) return fail(now);
  for (;;) {
    std::vector<uint8_t> m;
    {
      std::lock_guard<std::mutex> lk(mu_);
      if (outbox_.empty()) break;
      m = std::move(outbox_.front());
      outbox_.pop_front();
    }
    if (!write_frame(0x2, m.data(), m.size())) return fail(now);
  }
  read_frames(now);
}

}  // namespace quanta

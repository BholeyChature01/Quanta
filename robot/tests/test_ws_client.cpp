// WsClient (the Arduino library's own WebSocket client): framing against a scripted stream, then
// a real handshake + messages against an IXWebSocket server (same library as the engine).
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocketServer.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "quanta/protocol.h"
#include "quanta/ws_client.h"
#include "quanta/ws_transport.h"
#include "socket_stream.hpp"

using namespace quanta;

namespace {

/// Scripted peer: hands the client the server's bytes one at a time, records what it writes.
struct FakeStream : ByteStream {
  std::string in;  // server -> client bytes not yet read
  std::vector<uint8_t> out;
  bool is_open = false, refuse = false;
  int opens = 0;
  bool open(const char*, uint16_t) override {
    ++opens;
    is_open = !refuse;
    return is_open;
  }
  bool isOpen() override { return is_open; }
  int available() override { return in.empty() ? 0 : 1; }  // worst case: one byte per read
  int read(uint8_t* b, size_t n) override {
    if (in.empty() || n == 0) return 0;
    b[0] = static_cast<uint8_t>(in[0]);
    in.erase(0, 1);
    return 1;
  }
  bool write(const uint8_t* b, size_t n) override {
    out.insert(out.end(), b, b + n);
    return is_open;
  }
  void close() override { is_open = false; }
};

std::string server_frame(uint8_t opcode, const std::vector<uint8_t>& p) {
  std::string f;
  f.push_back(static_cast<char>(0x80 | opcode));
  if (p.size() < 126) {
    f.push_back(static_cast<char>(p.size()));
  } else {
    f.push_back(126);
    f.push_back(static_cast<char>(p.size() >> 8));
    f.push_back(static_cast<char>(p.size() & 0xff));
  }
  f.append(p.begin(), p.end());
  return f;
}

/// Decodes the client's (masked) frames from what it wrote after the handshake request.
std::vector<std::pair<uint8_t, std::vector<uint8_t>>> client_frames(const std::vector<uint8_t>& w) {
  std::vector<std::pair<uint8_t, std::vector<uint8_t>>> r;
  const std::string s(w.begin(), w.end());
  size_t i = s.find("\r\n\r\n");
  if (i == std::string::npos) return r;
  i += 4;
  while (i + 6 <= w.size()) {
    const uint8_t op = w[i] & 0x0f;
    CHECK((w[i + 1] & 0x80) != 0);  // RFC 6455: client frames are masked
    uint64_t len = w[i + 1] & 0x7f;
    size_t h = 2;
    if (len == 126) {
      len = (uint64_t(w[i + 2]) << 8) | w[i + 3];
      h = 4;
    } else if (len == 127) {
      len = 0;
      for (int k = 0; k < 8; ++k) len = (len << 8) | w[i + 2 + k];
      h = 10;
    }
    const uint8_t* key = &w[i + h];
    std::vector<uint8_t> p(len);
    for (uint64_t k = 0; k < len; ++k) p[k] = w[i + h + 4 + k] ^ key[k % 4];
    r.emplace_back(op, std::move(p));
    i += h + 4 + len;
  }
  return r;
}

void test_framing() {
  FakeStream io;
  uint64_t t = 1000000;
  uint32_t rnd = 1;
  WsClient c(io, [&] { return t; }, [&] { return rnd = rnd * 1664525u + 1013904223u; });
  c.setServer("10.0.0.2", 7879, "/");
  c.step();
  CHECK(io.opens == 1 && !c.connected());
  const std::string req(io.out.begin(), io.out.end());
  CHECK(req.rfind("GET / HTTP/1.1\r\n", 0) == 0);
  CHECK(req.find("Host: 10.0.0.2:7879\r\n") != std::string::npos);
  CHECK(req.find("Upgrade: websocket\r\n") != std::string::npos);
  CHECK(req.find("Sec-WebSocket-Key: ") != std::string::npos);
  CHECK(!c.send({1, 2, 3}));  // not open yet: refused, never queued for later

  // Handshake reply, then a binary message, a protocol PING and a WebSocket ping, byte by byte.
  const std::vector<uint8_t> cmd = {9, 8, 7, 6};
  const auto ping = proto::encode_simple(proto::MsgType::Ping, 77, 123456);
  io.in = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
          "Sec-WebSocket-Accept: x\r\n\r\n" +
          server_frame(2, cmd) + server_frame(2, ping) + server_frame(9, {'h', 'i'});
  for (int i = 0; i < 400 && !io.in.empty(); ++i) c.step();
  CHECK(c.connected());
  std::vector<uint8_t> m;
  t = 2000000;
  CHECK(c.receive(m) && m == cmd);
  CHECK(c.last_receive_us() == 1000000);  // stamped when it arrived, not when it was read
  // The PING was answered here and also queued: the Robot counts it as engine liveness.
  CHECK(c.answers_pings());
  CHECK(c.receive(m) && m == ping);
  CHECK(!c.receive(m));

  CHECK(c.send(std::vector<uint8_t>(300, 5)));  // 16-bit length
  c.step();
  auto frames = client_frames(io.out);
  CHECK(frames.size() == 3);
  if (frames.size() == 3) {
    proto::Decoded d;
    CHECK(frames[0].first == 0x2 && proto::decode(frames[0].second.data(), frames[0].second.size(), d) &&
          d.header.type == proto::MsgType::Pong && d.header.seq == 77 && d.header.t_capture == 123456);
    CHECK(frames[1].first == 0xA && frames[1].second == std::vector<uint8_t>({'h', 'i'}));
    CHECK(frames[2].first == 0x2 && frames[2].second == std::vector<uint8_t>(300, 5));
  }

  // Oversized message from the server: dropped connection, reconnect after a backoff.
  io.in = server_frame(2, std::vector<uint8_t>(WsClient::kMaxInbound + 1, 1));
  for (int i = 0; i < 20000 && c.connected(); ++i) c.step();
  CHECK(!c.connected() && !io.is_open);
  c.step();
  CHECK(io.opens == 1);  // waits for the backoff
  t += 300000;
  c.step();
  CHECK(io.opens == 2);

  // No handshake reply within 2 s: gives up and retries later.
  io.out.clear();
  t += 2100000;
  c.step();
  CHECK(!io.is_open && !c.connected());
}

void test_interop() {
  ix::initNetSystem();
  const int port = 17895;
  ix::WebSocketServer srv(port, "127.0.0.1");
  srv.disablePerMessageDeflate();
  std::mutex mu;
  std::vector<std::string> got;
  srv.setOnClientMessageCallback(
      [&](std::shared_ptr<ix::ConnectionState>, ix::WebSocket& ws, const ix::WebSocketMessagePtr& m) {
        if (m->type == ix::WebSocketMessageType::Open) {
          const auto ping = proto::encode_simple(proto::MsgType::Ping, 5, 42);
          ws.sendBinary(std::string(ping.begin(), ping.end()));
          ws.sendBinary(std::string("\x01\x02\x03", 3));
        } else if (m->type == ix::WebSocketMessageType::Message && m->binary) {
          std::lock_guard<std::mutex> lk(mu);
          got.push_back(m->str);
        }
      });
  auto res = srv.listen();
  CHECK(res.first);
  if (!res.first) return;
  srv.start();

  SocketStream io;
  WsClient c(io, steady_now_us, [] { return static_cast<uint32_t>(steady_now_us() * 2654435761u); });
  c.setServer("127.0.0.1", static_cast<uint16_t>(port));
  std::atomic<bool> run{true};
  std::thread net([&] {
    while (run) {
      c.step();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  });
  std::vector<uint8_t> m;
  bool have = false;
  bool got_ping = false;  // the PING is queued too (answered on this thread already)
  for (int i = 0; i < 300 && !have; ++i) {
    if (c.receive(m)) {
      if (m.size() == proto::kHeaderSize && m[6] == static_cast<uint8_t>(proto::MsgType::Ping))
        got_ping = true;
      else
        have = true;
    } else {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
  CHECK(got_ping);
  CHECK(c.connected());
  CHECK(have && m == std::vector<uint8_t>({1, 2, 3}));
  std::vector<uint8_t> big(70000);  // 64-bit length, like an RGB frame
  for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i * 7);
  CHECK(c.send(big));
  bool done = false;
  for (int i = 0; i < 300 && !done; ++i) {
    {
      std::lock_guard<std::mutex> lk(mu);
      done = got.size() >= 2;
    }
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  {
    std::lock_guard<std::mutex> lk(mu);
    CHECK(got.size() == 2);
    if (got.size() == 2) {
      proto::Decoded d;
      CHECK(proto::decode(reinterpret_cast<const uint8_t*>(got[0].data()), got[0].size(), d) &&
            d.header.type == proto::MsgType::Pong && d.header.seq == 5);
      CHECK(got[1] == std::string(big.begin(), big.end()));
    }
  }
  srv.stop();  // server goes away: the client notices
  bool down = false;
  for (int i = 0; i < 300 && !down; ++i) {
    down = !c.connected();
    if (!down) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  CHECK(down);
  run = false;
  net.join();
}

}  // namespace

void test_ws_client() {
  test_framing();
  test_interop();
}

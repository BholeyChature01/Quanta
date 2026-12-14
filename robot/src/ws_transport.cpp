#include "quanta/ws_transport.h"

#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>

#include <chrono>

#include "quanta/protocol.h"

namespace quanta {

uint64_t steady_now_us() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

WsTransport::WsTransport(const std::string& url) : ws_(new ix::WebSocket()) {
  ix::initNetSystem();
  ws_->setUrl(url);
  ws_->disablePerMessageDeflate();  // frames are raw pixels; deflate costs CPU on small boards
  ws_->enableAutomaticReconnection();
  ws_->setMinWaitBetweenReconnectionRetries(250);
  ws_->setMaxWaitBetweenReconnectionRetries(2000);
  ws_->setOnMessageCallback([this](const ix::WebSocketMessagePtr& m) {
    if (m->type != ix::WebSocketMessageType::Message || !m->binary) return;
    // PING is answered here, on the network thread, so the engine measures the link and not how
    // long the robot's loop is busy (e.g. running its onboard model). Never touches the motors.
    if (m->str.size() == proto::kHeaderSize && static_cast<uint8_t>(m->str[6]) ==
            static_cast<uint8_t>(proto::MsgType::Ping) && m->str[7] == 0) {
      proto::Decoded d;
      if (proto::decode(reinterpret_cast<const uint8_t*>(m->str.data()), m->str.size(), d)) {
        const auto pong = proto::encode_simple(proto::MsgType::Pong, d.header.seq, d.header.t_capture);
        ws_->sendBinary(std::string(pong.begin(), pong.end()));
        // Still queued (answers_pings): the Robot counts it as proof the engine is alive.
      }
    }
    std::lock_guard<std::mutex> lk(mu_);
    if (inbox_.size() >= 256) inbox_.pop_front();  // robot loop stalled: keep the newest
    inbox_.emplace_back(steady_now_us(), std::vector<uint8_t>(m->str.begin(), m->str.end()));
  });
  ws_->start();
}

WsTransport::~WsTransport() { ws_->stop(); }

bool WsTransport::connected() { return ws_->getReadyState() == ix::ReadyState::Open; }

bool WsTransport::send(const std::vector<uint8_t>& msg) {
  if (!connected()) return false;
  return ws_->sendBinary(std::string(msg.begin(), msg.end())).success;
}

bool WsTransport::receive(std::vector<uint8_t>& msg) {
  std::lock_guard<std::mutex> lk(mu_);
  if (inbox_.empty()) return false;
  last_us_ = inbox_.front().first;
  msg = std::move(inbox_.front().second);
  inbox_.pop_front();
  return true;
}

}  // namespace quanta

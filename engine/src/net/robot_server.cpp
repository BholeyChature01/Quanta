#include "quanta/net/robot_server.hpp"

#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>
#include <ixwebsocket/IXWebSocketServer.h>

#include <chrono>

namespace quanta {

namespace {

uint64_t now_us() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

// 25 ms: the rtt_window (100 samples) spans 2.5 s, so a delay that ended is forgotten fast.
constexpr uint64_t kPingEveryUs = 25000;
constexpr uint64_t kPublishEveryUs = 100000;
constexpr size_t kMaxQueuedEvents = 256;

}  // namespace

RobotServer::RobotServer(const Config& cfg, const sched::CostModel& fits, bool has_gpu,
                         std::function<double()> gpu_load, int port, const std::string& host,
                         const std::string& token, LogFn log)
    : cfg_(cfg),
      port_(port),
      host_(host),
      token_(token),
      log_(std::move(log)),
      // shortcut: 2 OpenMP threads for the robot's small frames, so an idle robot link does not
      // keep a full spin-waiting OpenMP team busy; the online scale absorbs the difference from
      // the 14-thread bench fit.
      brain_(cfg, fits, has_gpu, std::move(gpu_load), std::min(2, cfg.effective_omp_threads())) {
  snap_.enabled = true;
  snap_.port = port;
}

RobotServer::~RobotServer() { stop(); }

bool RobotServer::start(std::string& err) {
  ix::initNetSystem();
  server_ = std::make_unique<ix::WebSocketServer>(port_, host_);
  server_->disablePerMessageDeflate();
  server_->setOnConnectionCallback(
      [this](std::weak_ptr<ix::WebSocket> wws, std::shared_ptr<ix::ConnectionState> st) {
        auto ws = wws.lock();
        if (!ws) return;
        const std::string conn = st->getId();
        const std::string peer = st->getRemoteIp();
        ws->setOnMessageCallback([this, wws, conn, peer](const ix::WebSocketMessagePtr& m) {
          if (m->type == ix::WebSocketMessageType::Message)
            on_message(wws, conn, peer, false, m->binary, m->str);
          else if (m->type == ix::WebSocketMessageType::Close)
            on_message(wws, conn, peer, true, false, std::string());
        });
      });
  const auto res = server_->listen();
  if (!res.first) {
    err = "robot port " + std::to_string(port_) + ": " + res.second;
    server_.reset();
    return false;
  }
  server_->start();
  started_ = true;
  if (!brain_.has_laptop_fits() && log_)
    log_("fits have no 'follow' entries: the robot will run on board only (run bench --workload "
         "follow, then fit)");
  service_ = std::thread([this] { service_loop(); });
  delay_ = std::thread([this] { delay_loop(); });
  return true;
}

void RobotServer::stop() {
  if (!started_) return;
  {
    std::lock_guard<std::mutex> lk(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  {
    std::lock_guard<std::mutex> lk(out_mu_);
  }
  out_cv_.notify_all();
  if (service_.joinable()) service_.join();
  if (delay_.joinable()) delay_.join();
  server_->stop();
  started_ = false;
}

void RobotServer::set_fault(const NetFault& f) {
  std::lock_guard<std::mutex> lk(mu_);
  fault_ = f;
}

RobotSnapshot RobotServer::snapshot() {
  std::lock_guard<std::mutex> lk(snap_mu_);
  RobotSnapshot s = snap_;
  s.policy = brain_.policy();  // atomic: current even before a robot connects
  return s;
}

void RobotServer::on_message(std::weak_ptr<ix::WebSocket> ws, const std::string& conn,
                             const std::string& peer, bool close, bool binary,
                             const std::string& data) {
  Event e;
  e.kind = close ? Kind::Close : Kind::Message;
  e.conn = conn;
  e.ws = std::move(ws);
  e.peer = peer;
  e.recv_us = now_us();
  if (!close) {
    if (!binary) return;  // the robot protocol is binary only
    e.bytes.assign(data.begin(), data.end());
    // Peek at the type: FRAME (type 2 at offset 6) may replace a stale queued frame.
    e.is_frame = e.bytes.size() >= proto::kHeaderSize && e.bytes[6] == 2 && e.bytes[7] == 0;
  }
  std::lock_guard<std::mutex> lk(mu_);
  if (!close && fault_.cut) {
    ++dropped_in_;
    return;
  }
  if (e.is_frame) {
    for (Event& q : events_)
      if (q.is_frame && q.conn == e.conn) {  // latest frame wins (send_queue_depth 1)
        q = std::move(e);
        ++frames_replaced_;
        cv_.notify_one();
        return;
      }
  }
  if (events_.size() >= kMaxQueuedEvents) {
    ++dropped_in_;
    return;
  }
  events_.push_back(std::move(e));
  cv_.notify_one();
}

void RobotServer::service_loop() {
  uint64_t next_ping = now_us() + kPingEveryUs, next_publish = now_us() + kPublishEveryUs;
  std::unique_lock<std::mutex> lk(mu_);
  while (!stop_) {
    cv_.wait_for(lk, std::chrono::microseconds(next_ping > now_us() ? next_ping - now_us() : 0),
                 [this] { return stop_ || !events_.empty(); });
    if (stop_) break;
    while (!events_.empty()) {
      Event e = std::move(events_.front());
      events_.pop_front();
      lk.unlock();
      handle(e);
      lk.lock();
    }
    const bool connected = !active_conn_.empty();
    if (now_us() >= next_ping) {
      next_ping = now_us() + kPingEveryUs;
      if (connected) {
        lk.unlock();
        send(proto::encode_simple(proto::MsgType::Ping, ++ping_seq_, now_us()));
        ++pings_;
        lk.lock();
      }
    }
    if (now_us() >= next_publish) {
      next_publish = now_us() + kPublishEveryUs;
      lk.unlock();
      publish();
      lk.lock();
    }
  }
}

void RobotServer::refuse(const Event& e, const std::string& why) {
  ++refused_;
  if (log_) log_("robot from " + e.peer + " refused: " + why);
  if (auto ws = e.ws.lock()) {
    proto::HelloReply r;
    r.accepted = false;
    r.message = why;
    const auto b = proto::encode_hello_reply(r);
    ws->sendBinary(std::string(b.begin(), b.end()));
    ws->close();
  }
}

void RobotServer::handle(Event& e) {
  std::string active;
  {
    std::lock_guard<std::mutex> lk(mu_);
    active = active_conn_;
  }
  if (e.kind == Kind::Close) {
    if (e.conn == active) {
      {
        std::lock_guard<std::mutex> lk(mu_);
        active_conn_.clear();
        active_ws_.reset();
      }
      brain_.reset();
      if (log_) log_("robot disconnected");
      publish();
    }
    return;
  }
  proto::Decoded d;
  if (!proto::decode(e.bytes.data(), e.bytes.size(), d)) {
    ++decode_errors_;
    return;
  }
  if (d.header.type == proto::MsgType::Hello && !d.is_reply) {
    if (!active.empty() && active != e.conn) return refuse(e, "another robot is connected");
    if (!token_.empty() && d.hello.token != token_) return refuse(e, "token mismatch");
    if (d.hello.task != 1) return refuse(e, "unknown task");
    {
      std::lock_guard<std::mutex> lk(mu_);
      active_conn_ = e.conn;
      active_peer_ = e.peer;
      active_ws_ = e.ws;
    }
    send(proto::encode_hello_reply(brain_.hello(d.hello)));
    for (auto& m : brain_.on_sensor(proto::RobotStatus{}, e.recv_us)) send(std::move(m));
    if (log_) log_("robot '" + d.hello.name + "' connected from " + e.peer);
    publish();
    return;
  }
  if (e.conn != active) return;  // nothing counts before HELLO is accepted
  std::vector<std::vector<uint8_t>> out;
  switch (d.header.type) {
    case proto::MsgType::Frame:
      out = brain_.on_frame(d, e.recv_us);
      break;
    case proto::MsgType::Sensor:
      out = brain_.on_sensor(d.sensor, e.recv_us);
      break;
    case proto::MsgType::Pong: {
      const uint64_t t = now_us();
      if (d.header.t_capture <= t) {
        brain_.on_rtt(static_cast<double>(t - d.header.t_capture) / 1000.0);
        ++pongs_;
      }
      break;
    }
    case proto::MsgType::Ping:
      out.push_back(proto::encode_simple(proto::MsgType::Pong, d.header.seq, d.header.t_capture));
      break;
    case proto::MsgType::Bye:
      if (log_) log_("robot said BYE: " + d.bye_reason);
      break;
    default:
      break;
  }
  for (auto& m : out) send(std::move(m));
}

void RobotServer::send(std::vector<uint8_t> bytes) {
  NetFault f;
  {
    std::lock_guard<std::mutex> lk(mu_);
    f = fault_;
  }
  std::lock_guard<std::mutex> lk(out_mu_);
  if (f.cut || (f.drop > 0.0 && std::uniform_real_distribution<double>(0.0, 1.0)(rng_) < f.drop)) {
    ++dropped_out_;
    return;
  }
  double delay_ms = f.delay_ms;
  if (f.jitter_ms > 0.0) delay_ms += std::uniform_real_distribution<double>(0.0, f.jitter_ms)(rng_);
  uint64_t release = now_us() + static_cast<uint64_t>(delay_ms * 1000.0);
  if (release < last_release_us_) release = last_release_us_;  // keep order, like TCP
  last_release_us_ = release;
  out_.push_back(Outgoing{release, std::move(bytes)});
  out_cv_.notify_one();
}

void RobotServer::delay_loop() {
  std::unique_lock<std::mutex> lk(out_mu_);
  for (;;) {
    {
      std::lock_guard<std::mutex> s(mu_);
      if (stop_) return;
    }
    if (out_.empty()) {
      out_cv_.wait_for(lk, std::chrono::milliseconds(50));
      continue;
    }
    const uint64_t t = now_us();
    if (out_.front().release_us > t) {
      out_cv_.wait_for(lk, std::chrono::microseconds(out_.front().release_us - t));
      continue;
    }
    Outgoing o = std::move(out_.front());
    out_.pop_front();
    lk.unlock();
    std::shared_ptr<ix::WebSocket> ws;
    bool cut = false;
    {
      std::lock_guard<std::mutex> s(mu_);
      ws = active_ws_.lock();
      cut = fault_.cut;  // cut while in the delay line: lost too
    }
    if (ws && !cut)
      ws->sendBinary(std::string(o.bytes.begin(), o.bytes.end()));
    else
      ++dropped_out_;
    lk.lock();
  }
}

void RobotServer::publish() {
  RobotSnapshot s;
  brain_.fill(s);
  s.enabled = true;
  s.port = port_;
  {
    std::lock_guard<std::mutex> lk(mu_);
    s.connected = !active_conn_.empty();
    s.peer = active_peer_;
    s.fault = fault_;
  }
  if (!s.connected) {
    s.name.clear();
    s.has_status = false;
  }
  s.refused = refused_;
  s.decode_errors = decode_errors_;
  s.dropped_in = dropped_in_;
  s.dropped_out = dropped_out_;
  s.frames_replaced = frames_replaced_;
  s.pings = pings_;
  s.pongs = pongs_;
  std::lock_guard<std::mutex> lk(snap_mu_);
  snap_ = s;
}

}  // namespace quanta

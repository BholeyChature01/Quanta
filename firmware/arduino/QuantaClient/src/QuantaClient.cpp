#include "QuantaClient.h"

#include <esp_random.h>
#include <esp_timer.h>

namespace {

uint64_t now_us() { return static_cast<uint64_t>(esp_timer_get_time()); }  // monotonic, 64-bit

/// WiFiClient as the WebSocket client's byte pipe. Used only on the network task.
class WiFiStream : public quanta::ByteStream {
 public:
  bool open(const char* host, uint16_t port) override {
    c_.stop();
    if (!c_.connect(host, port, 1000)) return false;
    c_.setNoDelay(true);  // small commands must not wait for Nagle
    return true;
  }
  bool isOpen() override { return c_.connected(); }
  int available() override { return c_.available(); }
  int read(uint8_t* b, size_t n) override {
    const int r = c_.read(b, n);
    return r > 0 ? r : 0;
  }
  bool write(const uint8_t* b, size_t n) override {
    const uint32_t start = millis();
    while (n > 0) {
      const size_t w = c_.write(b, n);
      if (w == 0) {
        if (!c_.connected() || millis() - start > 1000) return false;
        delay(1);
        continue;
      }
      b += w;
      n -= w;
    }
    return true;
  }
  void close() override { c_.stop(); }

 private:
  WiFiClient c_;
};

}  // namespace

bool QuantaClient::begin(const char* laptop_ip, uint16_t port) {
  if (robot_) return true;
  stream_.reset(new WiFiStream());
  ws_.reset(new quanta::WsClient(*stream_, now_us, [] { return esp_random(); }));
  ws_->setServer(laptop_ip, port);
  robot_.reset(new quanta::Robot(config, *ws_, now_us));
  robot_->onDrive(drive_);
  robot_->onStop(stop_);
  robot_->obstacle(obstacle_);
  if (fallback_) robot_->fallback(fallback_);
  robot_->onLog(log_ ? log_ : [](const char* m) { Serial.println(m); });
  robot_->begin();
  // Core 0 (with the Wi-Fi stack); Arduino's loop() and the safety checks run on core 1.
  return xTaskCreatePinnedToCore(net_task, "quanta-net", 8192, ws_.get(), 1, nullptr, 0) == pdPASS;
}

void QuantaClient::net_task(void* ws) {
  auto* c = static_cast<quanta::WsClient*>(ws);
  for (;;) {
    c->step();
    vTaskDelay(1);
  }
}

void QuantaClient::update() {
  if (robot_) robot_->update();
}

void QuantaClient::process(const uint8_t* rgb, int w, int h) {
  if (robot_) robot_->process(rgb, w, h);
}

quanta::Mode QuantaClient::mode() const {
  return robot_ ? robot_->mode() : quanta::Mode::SafeStop;
}

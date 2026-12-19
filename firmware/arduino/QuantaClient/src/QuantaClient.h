#pragma once

#if !defined(ESP32)
#error "QuantaClient needs an ESP32: the network runs on its own FreeRTOS task so a slow Wi-Fi connect never delays the obstacle stop."
#endif

#include <Arduino.h>
#include <WiFi.h>

#include <memory>

#include "quanta/robot.h"
#include "quanta/ws_client.h"

class QuantaClient {
 public:
  quanta::RobotConfig config;

  void onDrive(quanta::Robot::DriveFn f) { drive_ = f; }
  void onStop(quanta::Robot::StopFn f) { stop_ = f; }
  void obstacle(quanta::Robot::ObstacleFn f) { obstacle_ = f; }
  void fallback(quanta::Robot::FallbackFn f) { fallback_ = f; }
  void onLog(quanta::Robot::LogFn f) { log_ = f; }

  bool begin(const char* laptop_ip, uint16_t port = 7879);
  void update();
  void process(const uint8_t* rgb, int w, int h);

  quanta::Mode mode() const;
  const quanta::Robot* robot() const { return robot_.get(); }

 private:
  static void net_task(void* self);

  quanta::Robot::DriveFn drive_;
  quanta::Robot::StopFn stop_;
  quanta::Robot::ObstacleFn obstacle_;
  quanta::Robot::FallbackFn fallback_;
  quanta::Robot::LogFn log_;
  std::unique_ptr<quanta::ByteStream> stream_;
  std::unique_ptr<quanta::WsClient> ws_;
  std::unique_ptr<quanta::Robot> robot_;
};

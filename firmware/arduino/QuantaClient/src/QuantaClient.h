// QUANTA for Arduino (ESP32). Add it to your sketch: give it camera frames and three callbacks,
// and it decides each frame whether the laptop or the board computes the drive command.
//
//   QuantaClient robot;                 // any name except "quanta" (the library namespace)
//   void setup() {
//     WiFi.begin(ssid, pass);
//     robot.onDrive([](float v, float w) { /* set motors */ });
//     robot.onStop([] { /* motors off */ });
//     robot.obstacle([] { return distanceCm() < 20; });
//     robot.begin("192.168.1.20");      // the address `npx quanta-robotics start` prints
//   }
//   void loop() {
//     robot.update();                   // every loop: safety checks, watchdog, messages
//     if (frameReady) robot.process(rgb, w, h);
//   }
//
// Safety (CLAUDE.md §8) runs in update() on your loop and never waits for the network: the
// network runs on its own FreeRTOS task on the other core.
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
  /// Name, token, colour target, follower gains, watchdog. Set before begin().
  quanta::RobotConfig config;

  void onDrive(quanta::Robot::DriveFn f) { drive_ = f; }
  void onStop(quanta::Robot::StopFn f) { stop_ = f; }
  void obstacle(quanta::Robot::ObstacleFn f) { obstacle_ = f; }
  /// Optional: your own onboard model. Default: the built-in colour follower.
  void fallback(quanta::Robot::FallbackFn f) { fallback_ = f; }
  /// Optional: library messages (mode changes, errors). Default: Serial.
  void onLog(quanta::Robot::LogFn f) { log_ = f; }

  /// Starts the robot (motors off, SafeStop until frames prove it can drive) and the network task.
  /// Call once, after WiFi.begin(). Returns false if the task could not start.
  bool begin(const char* laptop_ip, uint16_t port = 7879);
  /// Call every loop (at least every 20 ms).
  void update();
  /// One RGB888 frame, w*h*3 bytes (128x128 keeps it under the 50 KB frame budget).
  void process(const uint8_t* rgb, int w, int h);

  quanta::Mode mode() const;
  /// The robot, for its getters (placement, linkUp, stats, ...). Null before begin().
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

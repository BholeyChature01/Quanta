# Add QUANTA to your robot

QUANTA is a library you add to **your own robot program**. It does not replace your code and
does not touch anything you did not hand it: you give it camera frames and three callbacks
(drive, stop, obstacle), and every frame it decides whether the laptop or the robot computes the
drive command. Your program keeps its own sensors, motor drivers and other tasks.

```
your robot program ──frames──▶ QUANTA library ──WebSocket──▶ laptop: npx quanta-robotics start
        ▲                         │  safety layer (on the robot, always)        (engine + dashboard)
        └── drive / stop ◀────────┘
```

## 1. On the laptop

```bash
npx quanta-robotics start          # Windows or Linux x64, Node 20+; NVIDIA driver optional
```

The first start measures the laptop's CPU and GPU for the cost model (about 15 s, cached; redo it
with `npx quanta-robotics calibrate`). Until the package is on npm, build this repository
(CLAUDE.md §9) and run `node cli/bin/quanta.js start` from its root instead.

It opens the dashboard and prints the address robots use, e.g.
`robots connect to ws://192.168.1.20:7879/`. Add `--robot-token <secret>` so only your robot can
connect.

No robot yet? `npx quanta-robotics robot --sim` runs a simulated robot that uses this library.

## 2a. Linux robot (Raspberry Pi, Jetson, any Linux board) — C++17

Build with CMake: copy or clone this repository onto the robot, then in your `CMakeLists.txt`:

```cmake
add_subdirectory(path/to/quanta/robot quanta)   # builds the library (fetches IXWebSocket)
target_link_libraries(my_robot PRIVATE quanta_robot)
```

In your program:

```cpp
#include "quanta/quanta.h"

quanta::RobotConfig cfg;
cfg.name = "pi-rover";
cfg.target = {220, 30, 30, 60};                        // colour to follow: r, g, b, tolerance
quanta::WsTransport link("ws://192.168.1.20:7879/");  // the address the laptop printed
quanta::Robot robot(cfg, link, quanta::steady_now_us);
robot.onDrive([](float v, float w) { motors.set(v, w); });   // m/s, rad/s
robot.onStop([] { motors.stop(); });
robot.obstacle([] { return lidar.front_m() < 0.25; });
robot.begin();

while (running) {
  robot.update();                                     // at least every 20 ms
  if (camera.grab(rgb)) robot.process(rgb.data(), w, h);   // RGB888, w*h*3 bytes
}
```

Keep frames small (the budget is 50 KB: 128×128 or 160×100 RGB). The network runs on its own
thread inside `WsTransport`; everything else runs on your thread.

## 2b. ESP32 (Arduino IDE)

Download `QuantaClient-<version>.zip` from the
[GitHub releases](https://github.com/BholeyChature01/Quanta/releases) and add it with
Sketch → Include Library → Add .ZIP Library (or copy `firmware/arduino/QuantaClient` into your
Arduino `libraries` folder). It needs no other library.
Open **File → Examples → QuantaClient → FollowColor** for a complete ESP32-CAM robot, or add it
to your own sketch:

```cpp
#include <QuantaClient.h>

QuantaClient robot;   // any name except "quanta" (the library's namespace)

void setup() {
  WiFi.begin("ssid", "password");
  robot.config.name = "esp32cam";
  robot.onDrive([](float v, float w) { /* set motors */ });
  robot.onStop([] { /* motors off */ });
  robot.obstacle([] { return digitalRead(IR_PIN) == LOW; });
  robot.begin("192.168.1.20");   // the laptop's address
}

void loop() {
  robot.update();
  // when a camera frame is ready: robot.process(rgb, 128, 128);
}
```

ESP32 only for now: the network runs on its own FreeRTOS task (core 0), so a slow Wi-Fi connect
never delays `update()` and the obstacle stop.

## What runs where

| | Robot (always) | Laptop |
| --- | --- | --- |
| Obstacle stop, watchdog, command checks | ✔ | |
| Onboard model (built-in colour follower, or yours via `fallback(...)`) | ✔ | |
| Same task on CPU or GPU, cost model, placement | | ✔ |
| Dashboard | | ✔ |

## Safety rules the library enforces (CLAUDE.md §8)

1. The obstacle check and the watchdog run in `update()` on your thread and never wait for the
   network or the laptop.
2. A command is applied only if its frame is newer than the last applied one and it is still
   valid: `t_capture` of that frame (the robot's own clock) + `valid_for_ms`. Laptop clocks are
   never trusted.
3. No valid command for `watchdog_ms` (200 ms) → onboard fallback (Local); fallback silent too →
   Safe stop (motors off).
4. Any error inside a callback → motors stop first, then it is logged.
5. Modes change one step at a time: Offload ⇄ Local ⇄ SafeStop, back up only after 5 good frames.
   The robot starts in SafeStop.
6. An obstacle stops the motors in every mode.

Every command is also clamped to `cfg.follow.max_linear` / `max_angular`.

## Your own onboard model

The built-in task is a colour-blob follower. To run your own model when the link is slow, pass
`robot.fallback([](const uint8_t* rgb, int w, int h) { return quanta::DriveCommand{true, v, w}; })`.
The laptop side still runs the built-in follower; custom laptop tasks are not supported yet.

## Measuring what the robot applies

`robot.onApply([](uint32_t seq, bool from_engine, float latency_ms) { ... })` is called after each
command the safety layer applied: the frame's sequence number, whether the laptop or the onboard
model computed it, and the time from capture to apply on the robot's own clock. It only observes;
if it throws, the robot stops its motors (rule 4). The simulated robot's `--csv` uses it.

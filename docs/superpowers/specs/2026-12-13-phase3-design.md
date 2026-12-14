# Phase 3 design: robot client library, robot as a target, safety layer, simulated robot

Requested 2026-12-13. The user asked for the build without further questions: "make it simple for
people who write their robot code on Linux (Pi) or in the Arduino IDE; QUANTA's small code gets
added and does the orchestration. Build the complete app and setup; test with a simulated robot
now, real robots later." Calls marked *(builder call)* were not discussed.

## Decided with the user (2026-12-13)

- **Library only.** QUANTA never opens the robot's camera or drives its motors on its own: the
  robot's code owns the hardware and calls the library (no collision with existing robot software,
  works for complex robots). No no-code agent.
- Languages now: C++ (Linux) and Arduino. Python later.
- One command on the laptop opens the dashboard: `npx quanta-robotics start` (already does).

## Intent

A robot developer adds a small library to their own program, gives it a camera frame each loop,
plus three callbacks: drive the motors, stop the motors, read the obstacle sensor. QUANTA does the
rest: sends frames to the laptop when that is faster, runs the onboard fallback when it is not or
when the link is bad, and stops the robot safely when nothing works. The laptop side is
`quanta start` from the Dashboard track, which now also accepts a robot.

## Goals

- Robot client library, one portable C++17 core (protocol codec, safety layer, mode machine,
  placement follower, colour-follow fallback) used by:
  - Linux (Raspberry Pi and other boards): CMake library `quanta_robot` + WebSocket transport.
  - Arduino IDE (ESP32 / ESP32-CAM): library `QuantaClient` + WebSocket transport.
- Engine accepts one robot over WebSocket (§7 binary protocol), runs the robot's task on the laptop
  CPU or GPU, and places every frame across robot / CPU / GPU with the §5 cost model including
  network terms (`T_send`, `T_return` from measured RTT p95 and bandwidth).
- Built-in task `follow`: find a coloured target in an RGB frame and steer towards it (CPU OpenMP +
  CUDA on the laptop; single-threaded on the robot as the fallback).
- Safety rules §8 1–6 implemented on the robot side only, each with a test.
- Link fault injector (delay, jitter, drop, cut) on the engine, driven from the dashboard.
- Dashboard: Network panel and Robot panel.
- Simulated robot (`quanta-sim-robot`) using the Linux library: a 2D world with a moving ball, a
  rendered camera, simulated motors and an obstacle sensor. Used for every test now.
- `quanta robot --sim` in the CLI starts the simulated robot (a test tool and an example of the library, not an agent for real robots).

## Non-goals

- Running user-written tasks on the laptop: the laptop only runs built-in tasks (`follow` now).
- Several robots at once (§1). A second robot is refused.
- Python client, ROS 2 bridge, neural-net detector, packaging/publishing (Phase 5).
- Testing on real hardware (later, by the user).

## Constraints

- §8 safety rules are non-negotiable: obstacle stop and watchdog never depend on network, engine or
  scheduler; command applied only if `seq_of_frame > last_applied_seq` and robot `now <
  t_capture(seq_of_frame) + valid_for_ms` using the robot's own stored `t_capture`; no valid command
  within `watchdog_ms` → Local fallback → Safe stop; any error → motors stop first, then log; mode
  changes one step at a time with hysteresis; obstacle stops motors in any mode.
- §7 header unchanged (24 bytes, little-endian, magic 'QNTA', version 1). Payloads defined in
  `protocol/PROTOCOL.md`.
- Frame payload ≤ `max_frame_kb` (50 KB) for the sim: 128×96 RGB888 = 36 KB. JPEG accepted for real
  cameras (engine decodes with stb_image) *(builder call)*.
- `send_queue_depth` 1: the robot keeps at most one offloaded frame in flight; while one is in
  flight new frames are not sent (the next frame after the reply is the newest).
- Tunable defaults unchanged.

## Approaches considered

- **Robot side as a library in the user's program (chosen, user's direction).** Fits "add a small
  code to my robot program". One core, two transports.
- Robot side as a separate `quanta-engine robot` process the user talks to (CLAUDE.md's earlier
  plan). Harder to use (two processes, IPC) and impossible on an ESP32.

Engine WebSocket library *(builder call; §14 open decision)*: **IXWebSocket** (BSD-3, C++11, client
and server, Windows/Linux, no Boost, fetched by CMake). The Arduino transport uses the standard
`WebSockets` library (Markus Sattler / links2004).

## Design

### Who decides what

- The **engine** decides placement (robot / cpu / gpu) for the robot's next frames and tells the
  robot with `PLACEMENT`; it computes commands for frames it receives.
- The **robot** decides safety: its mode machine and watchdog override everything; it never needs
  the engine to stop.

### Robot library API (same names on Linux and Arduino)

```cpp
quanta::RobotConfig cfg;            // server, name, token, watchdog_ms, target colour, ...
quanta::Robot robot(cfg, transport, now_us);
robot.onDrive([](float linear, float angular) { ... });   // only called with a valid command
robot.onStop([] { ... });                                  // motors off
robot.obstacle([] { return distance_m() < 0.25f; });       // polled every update()
robot.fallback(...);   // optional; default: built-in colour follower on RGB888 frames
robot.begin();
// loop: robot.process(frame) for each camera frame; robot.update() at >= 50 Hz
```

Everything runs on the caller's thread; the Linux transport queues received messages and hands
them over in `update()`. Modes: **Offload** (link healthy; commands come from the laptop, or from
the local fallback when placement = robot), **Local** (link unhealthy or no command within
`watchdog_ms`; fallback drives), **Safe stop** (fallback produced no command within `watchdog_ms`;
motors off). Recovery is one step at a time after `hysteresis_frames` consecutive good frames
(Local→Offload: valid replies to probe frames; SafeStop→Local: fallback commands).

### Protocol (robot link)

Messages: HELLO (both ways), FRAME, SENSOR, COMMAND, PING, PONG, PLACEMENT, BYE. Robot status
(mode, local compute ms, last measured offload latency, obstacle) rides on every FRAME and SENSOR.
The engine PINGs every 100 ms; RTT window = `rtt_window`, network term uses `rtt_percentile`.
Bandwidth: robot reports the measured end-to-end latency of its last offloaded frame; the engine
subtracts its own processing time and RTT p50 and divides bytes by the rest (EMA). Exact layouts in
`protocol/PROTOCOL.md`.

### Engine

- `quanta-engine live --robot-port 7879 [--robot-token T]`: robot server on all interfaces next to
  the existing stdin/stdout dashboard channel. One robot; others get BYE.
- Robot frames run on the engine's own CPU/GPU executors (workload `follow`), command sent back
  through the fault injector.
- Placement: `Scheduler::decide` with Robot as a target (fit α = robot-reported local ms, β = 0) and
  network terms for Cpu/Gpu; per-robot hysteresis; Fallback decision → placement robot.
- New dashboard events `robot_stats`, `net_stats`; `placement` candidates gain `t_send_ms`,
  `t_return_ms`; new command `net` (delay_ms, jitter_ms, drop, cut).
- `follow` is a normal workload (bench/fit/verify work; fits.json gains `follow`).

### Simulated robot

`quanta-sim-robot --server ws://127.0.0.1:7879 [--fps 30] [--robot-slowdown 8] [--seconds S]`: 2D
arena, robot pose integrated from drive commands, red ball on a path, camera rendering 128×96 RGB,
walls as obstacles (range sensor), optional slowdown to emulate a Pi's slower CPU. Prints one status
line per second (mode, placement, latency, distance to ball).

## Left to the builder

Follower gains, sim world details, exact message field order, Network/Robot panel layout.

## CLAUDE.md updates in the same change

§2 status, §3/§4 (robot side is a library; `robot/` + `firmware/arduino/QuantaClient/`), §7 (robot
payloads, new dashboard events/commands), §9 commands, §14 (WebSocket library = IXWebSocket;
fallback detector = colour follower for now).

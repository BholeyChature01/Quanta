<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-dark.svg">
    <img src="assets/logo.svg" width="400" alt="QUANTA: robot, laptop CPU, laptop GPU">
  </picture>
</p>

<p align="center">
  Your robot thinks on the laptop when that is faster, and on its own when the Wi-Fi is not
</p>

<p align="center">
  <img src="https://img.shields.io/badge/license-MIT-4b5694?style=flat-square&labelColor=111844" alt="MIT license">
  <img src="https://img.shields.io/badge/laptop-Windows%20%7C%20Linux%20x64-4b5694?style=flat-square&labelColor=111844" alt="Windows and Linux x64">
  <img src="https://img.shields.io/badge/node-%E2%89%A5%2020-4b5694?style=flat-square&labelColor=111844" alt="Node 20 or newer">
  <img src="https://img.shields.io/badge/GPU-CUDA%2C%20optional-4b5694?style=flat-square&labelColor=111844" alt="CUDA GPU optional">
  <img src="https://img.shields.io/badge/robots-ESP32%20%7C%20Pi%20%7C%20Jetson-4b5694?style=flat-square&labelColor=111844" alt="ESP32, Raspberry Pi, Jetson">
</p>

<p align="center">
  <img src="assets/hero.svg" width="880" alt="QUANTA, measured: 6.7 times faster robot commands on a good link (3.0 ms via the laptop vs 20.0 ms onboard); 1.1% missed deadlines as the Wi-Fi degrades, against 31.0% for always-offload; 0.1% missed under GPU contention, against 50.7% for always-GPU; drives on its own 192 ms after the link is cut.">
</p>

<p align="center">
  <strong>One cost model across the robot, the laptop CPU and the laptop GPU.</strong><br>
  <strong>Re-decided every frame, from live measurements. The robot stays safe when the link does not.</strong><br>
  <sub>Simulated robot on localhost, 30 fps, 100 ms deadline, RTX 5050 Laptop GPU; 3 runs per condition. <a href="#numbers">Details and limits</a>.</sub>
</p>

---

You know the setup. A robot that costs less than a pizza: an ESP32 with a camera, two motors, a battery. And on the desk next to it, a laptop with a GPU that could run its vision model a hundred times over.

So you send the frames to the laptop. It works beautifully, until someone starts a download, the Wi-Fi gets busy and the commands arrive 300 ms late. Or another program grabs the GPU. Or the link drops, and the robot keeps driving on its last command.

QUANTA decides, for every frame, where the work runs: **on the robot, on the laptop CPU or on the laptop GPU**, whichever meets the deadline right now. When nothing on the laptop can, the robot runs its own model. When the link dies, the robot's own safety layer takes over within 200 ms. One `npx` command on the laptop, one small library on the robot.

## Numbers

<p align="center">
  <img src="assets/steps.svg" width="880" alt="Frame latency over 30 s while the link delay steps from 0 to 50, 150 and 300 ms and back. QUANTA moves the task onto the robot 0.6 s after the first delay step and back to the laptop after the delay clears: 1.1% missed. Always offload keeps sending frames to the laptop and misses 31.0%. Always onboard never misses, at 20 ms per command.">
</p>

The link gets worse every 6 s. Always-offload keeps waiting on the laptop and misses almost a third of its deadlines. QUANTA moves the task onto the robot 0.6 s after the first delay step, and back to the laptop about 3 s after the delay clears. Its misses are the frames during that first switch.

<p align="center">
  <img src="assets/contention.svg" width="880" alt="Three vision tasks at 30 fps while another program hogs the GPU from 10 s to 20 s. Always GPU queues behind the hog and misses 50.7% of tasks, and its backlog keeps missing after the hog stops. QUANTA moves blur, voxel and matmul to the CPU within a frame and back afterwards: 0.1% missed, 4 of 2700 tasks, all in the frames when the hog starts.">
</p>

Another program grabs the GPU for 10 seconds. Always-GPU queues behind it and is still catching up after the hog has left. QUANTA sees the GPU slow down within one task and moves the work to the CPU.

| Link | Policy | Missed | Latency p50 / p95 / p99 | Computed on the laptop |
|---|---|---|---|---|
| good | **QUANTA** | **0.0%** | **3.0 / 3.5 / 22.6 ms** | 100% |
| good | always onboard | 0.0% | 20.0 / 20.3 / 20.3 ms | 0% |
| busy Wi-Fi (2 ms + 0–8 ms jitter) | **QUANTA** | **0.0%** | **16.2 / 23.8 / 25.9 ms** | 100% |
| delay steps 0 → 300 ms | **QUANTA** | **1.1%** | **20.0 / 20.3 / 23.0 ms** | 30% |
| delay steps 0 → 300 ms | always offload | 31.0% | 20.0 / 153.1 / 164.4 ms | 50% |
| link cut for 4 s | **QUANTA** | **1.0%** | **3.0 / 20.1 / 22.5 ms** | 75% |

**The honest part.** These runs use a simulated robot on the same machine, so the network is localhost plus injected faults; real Wi-Fi and real hardware are next. The built-in task is a colour follower that the robot can run in 20 ms, so always-onboard never misses here. QUANTA's case gets stronger as the task gets heavier than the robot can handle, and the 6.7× faster commands are already the difference between reacting in 3 ms and 20 ms. Under GPU contention, QUANTA misses 0 to 5 of 2700 tasks per run: work already queued on the GPU when the hog starts cannot move, by design. Every number above comes from `bench/eval.py`, `quanta-engine demo` and `bench/robot_scenario.py`, and `bench/readme_figures.py` redraws these figures from their output.

## The dashboard

<p align="center">
  <img src="assets/dashboard.png" width="880" alt="The QUANTA dashboard: key numbers in the centre (deadline misses 0.00%, task latency p95 10.1 ms, robot task on the laptop CPU, link round trip p95 0.85 ms, GPU kernel busy 15%) above the robot's mode and controls; predicted latency per target for each task and the network on the left; latency timelines per workload on the right.">
</p>

Every decision is on screen: what each target would cost for each task, which one won and why, the robot's mode, the link's round-trip time, the GPU's clock and temperature. Nothing is typed in by hand: every number is a live measurement from the engine. Panels can be dragged, resized, hidden and exported as a layout.

## How it works

<p align="center">
  <img src="assets/how-it-works.svg" width="880" alt="The robot sends each camera frame and its status over a WebSocket. The laptop engine predicts the latency on every target, T = send + queue + (alpha + beta times n) + return, and picks the fastest one under the deadline, switching only when a new target is 15% faster for 5 frames. The robot applies a drive command only while it is valid; its safety layer stops the motors on an obstacle and falls back to its onboard model when no valid command arrives for 200 ms.">
</p>

**The cost model.** For each task and target, QUANTA predicts `send + queue + (α + β·n) + return`. α and β are measured on your machine the first time you start it, then corrected after every task, so thermal throttling and a busy GPU show up within one frame. Network terms use the 95th-percentile round-trip time, never the mean. The robot is a target too, with no network cost.

**The decision.** Drop every target that would miss the deadline, take the fastest of the rest, and switch only when a new target wins by 15% for 5 frames in a row, so it does not flap. When nothing qualifies, the robot runs its onboard model.

**The safety layer** lives on the robot and does not depend on the network, the laptop or the scheduler:

1. An obstacle stops the motors in any mode, immediately.
2. A command is applied only if it is newer than the last one and still valid on the robot's own clock. The laptop's clock is never trusted.
3. No valid command for 200 ms: drive on the onboard model. The model is silent too: stop.
4. Any unexpected error in robot code: motors off first, then log.
5. Modes change one step at a time: Offload ⇄ Local ⇄ Safe stop.

The laptop advises where to compute. The robot decides what its motors do.

## Quick start

> **Status:** v0.1.0 is being packaged for npm. Until it is published, [build from source](#build-from-source) and run the same commands with `node cli/bin/quanta.js` from the repository root.

On the laptop (Windows or Linux x64, Node 20 or newer; an NVIDIA driver is optional):

```bash
npx quanta-robotics start
```

The first start measures your CPU and GPU for the cost model (about 15 seconds; the result is cached), then opens the dashboard and prints the address robots connect to, for example `ws://192.168.1.20:7879/`.

No robot yet? Start a simulated one that uses the same library:

```bash
npx quanta-robotics robot --sim
```

Then press **Run 60 s demo** on the dashboard: it adds a 150 ms delay, cuts the link and restores it, and you watch the robot move between Offload, Local and back.

## Put it on your robot

QUANTA is a library inside **your** robot program. You hand it camera frames and three callbacks; it never touches anything else.

**Linux (Raspberry Pi, Jetson), C++17:**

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
  robot.update();                                       // at least every 20 ms
  if (camera.grab(rgb)) robot.process(rgb.data(), w, h);
}
```

**ESP32 (Arduino IDE):** add the `QuantaClient` library (the release zip, or `firmware/arduino/QuantaClient`), then open **File → Examples → QuantaClient → FollowColor** for a complete ESP32-CAM robot. No other libraries needed.

Full guide, including your own onboard model and a robot token: [robot/README.md](robot/README.md).

## Commands

| Command | What it does |
|---------|--------------|
| `npx quanta-robotics start` | Start the engine and the dashboard at `http://127.0.0.1:7878`. Robots connect on port 7879. Options: `--robot-token <secret>`, `--port`, `--robot-port`, `--no-open`, `--fits <file>`, `--engine <file>`. |
| `npx quanta-robotics robot --sim` | Run the simulated robot. Options: `--server ws://host:7879/`, `--seconds`, `--hide-ball A-B`. |
| `npx quanta-robotics calibrate` | Measure this machine again for the cost model (new GPU, new driver). |

The dashboard listens on 127.0.0.1 only. The robot port listens on your network: set `--robot-token` so only your robot can connect.

## Build from source

Needs CMake 3.20+, a C++17 compiler with OpenMP, Node 20+, and for GPU support the CUDA toolkit (12.8 or newer for RTX 50-series GPUs).

```bash
cmake -S engine -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DQUANTA_CUDA=ON   # -DQUANTA_CUDA=OFF without a GPU
cmake --build build
ctest --test-dir build --output-on-failure
npm install && npm run build && npm test
node cli/bin/quanta.js start
```

On Windows, run these from a shell set up by `vcvars64.bat` (Visual Studio Build Tools). Everything else, including the benchmarks and the evaluation, is in [CLAUDE.md §9](CLAUDE.md#9-commands).

## What's in here

| Folder | What |
|---|---|
| [`engine/`](engine/) | `quanta-engine`: C++17/CUDA scheduler, CPU (OpenMP) and GPU (CUDA) executors, robot server, telemetry |
| [`robot/`](robot/) | Robot library for Linux, the simulated robot, tests |
| [`firmware/arduino/QuantaClient/`](firmware/arduino/QuantaClient/) | The same library for ESP32, with its own small WebSocket client |
| [`cli/`](cli/) | The `quanta-robotics` command: starts the engine, relays events, serves the dashboard |
| [`dashboard/`](dashboard/) | React + uPlot dashboard |
| [`protocol/PROTOCOL.md`](protocol/PROTOCOL.md) | Robot ↔ engine messages and dashboard events |
| [`bench/`](bench/) | Benchmarks, evaluation, README figures |

## FAQ

**Do I need an NVIDIA GPU?**
No. Without one, the engine says so and schedules between the laptop CPU and the robot.

**Do I need ROS?**
No. A ROS 2 bridge may come later, as an add-on.

**What happens if the Wi-Fi dies in the middle of a turn?**
The robot stops getting valid commands. 200 ms later it is driving on its own model. If that model loses the target too, it stops.

**Does it overclock or tune my GPU?**
Never. It reads clocks and temperature and leaves them alone. A throttling GPU just looks slower to the cost model, which is the point.

**Is it real-time?**
No. QUANTA is best effort and says so. What guarantees a safe stop is the robot's own safety layer, which needs neither the laptop nor the network.

**Can it move a task that is already running?**
No, on purpose. A placement change applies to the next frame. That is also why a GPU hog can catch a few tasks that were already queued.

## Prior work

QUANTA builds on ideas from [FogROS2](https://arxiv.org/abs/2205.09778) (robot to cloud offloading for ROS 2), [FogROS2-LS](https://autolab.berkeley.edu/assets/publications/media/2024-05-FogROS2-LS.pdf) (latency-sensitive server selection), [QoS-aware Adaptive Task Placement](https://arxiv.org/html/2606.00552v1) (a Raspberry Pi testbed, the closest work), [Offload or Overload](https://arxiv.org/abs/2603.18284) (onboard, edge and cloud GPU measurements), ROS 2 [`adaptive_component`](https://docs.ros.org/en/jazzy/p/adaptive_component) and NVIDIA NITROS. What QUANTA adds: one cost model across the robot, the laptop CPU and the laptop GPU, with network latency, GPU contention and deadlines, on low-cost hardware, no cloud, one install command.

## License

[MIT](LICENSE).

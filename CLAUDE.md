# CLAUDE.md — QUANTA

Guidance for Claude Code (and humans) working in this repository. Read this fully before making changes. Keep it up to date: when a command, path or decision changes, update this file in the same change.

---

## 1. What QUANTA is

QUANTA is a latency-aware compute orchestrator for low-cost robots. It decides **at run time, for every task**, whether the task runs on:

1. the **robot** (Raspberry Pi / ESP32),
2. the **laptop CPU**, or
3. the **laptop GPU** (CUDA),

so that each task meets its deadline as network and load conditions change. The robot must stay safe when the link fails.

It ships as **one npm package** (`npx quanta-robotics start`) with a **live web dashboard** that shows every placement decision, benchmark and cost-model term, all computed from live measurements.

**Problem statement:** For a low-cost mobile robot paired with a nearby laptop, decide at run time, for every task, whether it runs on the robot, the laptop CPU or the laptop GPU. Each task must meet its deadline as network and load conditions change, and the robot must stay safe when the link fails.

### Non-goals (do not build these unless asked)

- Migrating a task while it is running. Placement changes apply to the **next** task only.
- Cloud servers, multi-robot fleets, multi-GPU.
- Hard real-time guarantees. QUANTA is best effort; the robot's local safety layer is what guarantees a safe stop.
- A ROS 2 dependency. A ROS 2 bridge is a later, optional add-on.
- A Node native addon for the engine. The engine is a separate process (see §3).

---

## 2. Current status

**Current phase: Phase 5 built (2026-12-14) on branch `phase5`: packaging, calibration, CI written; first CI run and npm publish pending. Real-robot test still pending.**
Update this line whenever a phase is completed.

| Phase | Goal | Status |
| --- | --- | --- |
| 1 | Benchmark 3 workloads on CPU and GPU, fit cost model, pick the faster target by input size | Done (fit error open, see below) |
| 2 | Executors with queues, online learning (EMA), hysteresis, GPU contention demo | Done (see below) |
| Dashboard track | Node CLI + live dashboard, grows alongside Phases 2–4 | Dark design pass + Overview, Events, Robot demo panels done in Phase 4 |
| 3 | Robot offload over WebSockets, robot as 3rd target, onboard fallback, safety layer + watchdog | Built, simulated (see below); real hardware pending |
| 4 | Degradation demo and evaluation vs baselines | Done in simulation (see below); real hardware pending |
| 5 | npm packaging: per-platform binaries via CI, ESP32 Arduino library, publish | Built (see below); CI not run yet, publish by hand |

### Phase 1 definition of done

- [x] Three workloads, each with a CPU (OpenMP) and CUDA implementation that produce matching outputs (within tolerance). *(verified on RTX 5050 Laptop, sm_120, CUDA 13.5, every sweep size)*
- [x] Benchmark harness that follows every rule in §6.
- [x] Size sweep per workload per target, written to CSV (§6.4).
- [x] α and β fitted per workload per target (§5).
- [x] Scheduler v1 picks the lower-predicted target; verified against measured times on held-out sizes.
- [x] Crossover plot per workload (CSV → plot script for now; dashboard later).

### Phase 2 results (2026-12-13; spec `docs/superpowers/specs/2026-12-13-phase2-design.md`)

- Offline fit: least absolute relative error (IRLS), α ≥ 0. Median fit error: blur cpu/gpu 1.5% / 12.0%, matmul 2.2% / 7.1%, voxel 2.6% / 8.0% (all ≤ 15%, no formula change needed); `verify` 11/12 (miss: blur n=48000 near-tie, cpu 0.15 vs gpu 0.26 ms).
- GPU workloads reuse per-thread buffers, streams, events (and Thrust scratch for voxel); GPU `total_ms` is the synchronised wall time of the whole call. Blur 1M px on GPU: 3.1 → 0.52 ms.
- Voxel CPU is now a parallel radix sort on packed 8-byte (cell, index) keys + segmented reduce (was a single-threaded `std::sort`, against §6.2; 16-byte keys kept as fallback for very wide sparse clouds): 2M points 259 → 15.5 ms, 1M 5.05 ms (GPU 4.2 ms, so voxel CPU and GPU now nearly tie at 0.5–1M points).
- GPU contention demo (30 s, 30 fps, hog 10–20 s; `bench/results/demo_*.csv`): QUANTA 0/2700 deadline misses in 3 of 3 runs, latency p50/p95/p99 6.8–6.9 / 16.9–17.8 / 20.2–21.3 ms; always-GPU 1176/2700 (43.6%) and its backlog keeps missing after the hog ends. Blur and voxel leave the GPU 1 frame after hog-on (overrun rule, §5); blur returns 15–20 frames after hog-off, voxel 50–83 (near-tie, so the 15% hysteresis gain rarely holds); matmul mostly stays on the CPU.
- Re-run 2026-12-14 (current build, 30 s, hog 10–20 s): QUANTA 4, 5, 4 misses of 2700 (`OMP_WAIT_POLICY=PASSIVE`) and 0, 4 (ACTIVE); always-GPU 1368/2700 (50.7%). Every QUANTA miss is in the 3 frames after hog-on: work already queued on the GPU cannot move (no migration, §1 non-goals). So the Phase 2 "0 in 3 of 3 runs" is the good end of a 0–5 range, not a regression.
- Run-time median prediction error 10.4–11.1% (≤ 15% met); decision time p50 3.1–3.3 µs, p99 45–48 µs (< 0.1 ms met). Hog kernels measured ≤ 9.8 ms (≤ `max_kernel_ms`). Our own GPU load at idle 11–15%; `gpu_load_cap` enforced via NVML (hog: 98%).
- Dev laptop timings swing up to 1.6× between runs (Balanced power plan); compare A/B builds with interleaved runs, not one run each. CPU and GPU executors running together slow each other (shared memory bandwidth: blur GPU 0.5 → 1.6 ms, matmul CPU 3 → 5.6 ms in the demo); the online scale absorbs it.
- `clang-format` is not installed on the dev machine.

### Dashboard track, first slice (2026-12-13; spec `docs/superpowers/specs/2026-12-13-dashboard-design.md`)

- `quanta-engine live` (JSON-line commands on stdin, events on stdout, `protocol/PROTOCOL.md`) + `node cli/bin/quanta.js start` (relay + static server, 127.0.0.1 only, WebSocket Origin check) + React dashboard with 6 panels (Controls, Placement, Pipeline, Hardware, Latency timeline, Crossover). The Phase 2 demo loop is now `DemoSession` (`engine/src/demo/session.cpp`), shared by `demo` and `live`; `demo` results unchanged (A/B vs old binary, 3 interleaved pairs: misses 0/0/0 vs 0/0/1).
- Telemetry overhead (§6.8): telemetry thread 0.025–0.043% of engine process CPU (3 runs); latency p50/p95 with vs without events within run-to-run noise (pairs 9.3/71.3 vs 8.5/30.6, 8.9/28.8 vs 9.9/43.7, 8.1/22.2 vs 8.2/22.1 ms). Met.
- Dashboard rate: 15 events/s per type (`hw_stats`, `placement`, `task_stats`, `model`), ~39 KB/s through the relay; history = 60 s ring buffers. Met (10–20/s).
- Hardware sampled via NVML (read-only): temp, SM clock, memory, throttle reasons; the dashboard flags throttling (GPU hog runs hit `sw_power_cap`, SM clock down to ~240 MHz).
- Live run via the browser: hog on → blur/voxel/matmul to CPU, hog off → blur/voxel back to GPU. Scripted 30 s live runs through the relay: 0 misses with the dashboard open or closed.
- Fixed: the machine's CPU was ~95% busy during demos (OpenMP threads spin-wait between tasks). The CLI now launches the engine with `OMP_WAIT_POLICY=PASSIVE` (unless already set): 15 s demo with hog, 3 interleaved pairs, engine CPU time 199–202 s → 50–61 s, 0 misses either way, latency p50/p95/p99 within noise (p99 slightly lower); live dashboard demo CPU 96–100% → 48%. `bench/eval.py` and `bench/robot_scenario.py` set it too; running `quanta-engine` directly keeps spinning unless you set it (MSVC OpenMP reads it at load, so the engine cannot set it for itself). The GPU hog's ~8 ms kernels stretch to 11–13 ms when the power cap lowers clocks (still ≤ `max_kernel_ms`; `test_gpu_hog`'s ≤ 10 ms bound flaked once).

### Phase 3 results (2026-12-13; spec `docs/superpowers/specs/2026-12-13-phase3-design.md`)

- **Library only** (decided with the user): the robot's own program calls QUANTA (frames in, drive/stop/obstacle callbacks out); no agent that takes over the robot's hardware. Linux C++ (`robot/`, `quanta_robot`) and ESP32 Arduino (`firmware/arduino/QuantaClient`) share one portable core (protocol codec, safety layer, colour follower). Python later.
- Built-in task `follow` (colour-blob follower, integer sums so robot/CPU/GPU agree exactly). Bench (`bench/results/follow.csv`): CPU beats GPU at every size (12288 px 0.003 vs 0.069 ms; 2M px 0.274 vs 1.076 ms); fit error cpu 0.87%, gpu 14.28%; `verify` 4/4 for follow.
- Engine `live` serves robots on `--robot-port` (default 7879, one robot, optional `--robot-token`): RTT window from PING every 100 ms, bandwidth from the robot's measured offload latency (minus the newest RTT), robot as third target (T_send = 0, compute = robot-reported `local_ms`), hysteresis, PLACEMENT sent on change. Fault injector (`net` command / Network panel): delay, jitter, drop, cut.
- Simulated robot (`quanta robot --sim`: arena, differential drive, ball on a figure-eight, 128×96 camera, range sensor; onboard model busy-waits 20 ms). `bench/robot_scenario.py`, 4 runs, all 8 checks pass: Offload 0.82 s after start; +150 ms delay → robot placement 0.62–0.67 s; cut → Local 0.19 s (watchdog 200 ms); ball hidden → SafeStop 0.19 s; ball back → Local 0.16 s; link back → Offload 0.66–0.83 s; no direct Offload↔SafeStop; RTT p95 0.30–0.35 ms (localhost); engine time per frame p50 0.05 ms.
- Fixed (2026-12-13): after a delay was removed, placement took 10–15 s to return to the laptop (RTT p95 window = 100 pings × 100 ms). The engine now PINGs every 25 ms (`rtt_window` still 100 samples, now 2.5 s; `robot_stats` still published every 100 ms): 150 ms delay removed → back on the laptop in 3.2 s (was 10.4 s), and onto the robot 0.50 s after it starts (was 0.66 s).
- ESP32 library: own minimal WebSocket client (no third-party library), network on a FreeRTOS task on core 0; FollowColor example (ESP32-CAM, 128×128) compiles with arduino-cli 1.5.1 for `esp32:esp32:esp32cam`: 1,039,101 B flash (33%), 107,856 B globals (32%). Not run on hardware yet. `esp_camera_fb_get()` can wait up to one frame, so the example's obstacle reaction is about one frame + loop time (unmeasured).
- Tests: robot library (codec + fuzz, follower, safety rules 1–6, WebSocket client framing + IXWebSocket interop), engine (link model, robot brain, real-socket server), CLI e2e (real engine + sim robot: offload, cut → Local, restore → Offload), dashboard store/registry.

### Phase 4 results (2026-12-13; spec `docs/superpowers/specs/2026-12-13-phase4-design.md`)

- Baselines via the `policy` command (event protocol 3): `local` = always the robot, `offload` = always the cheapest laptop target even past the deadline. The robot's safety layer is the same under every policy.
- `bench/eval.py`, 3 runs × 3 policies × 4 conditions, sim robot on localhost (onboard model 20 ms), 30 fps, scored after a 3 s warm-up (`bench/results/eval_summary.md`). Miss = no command applied within 100 ms of capture. Runs were near-identical (miss % min–max within 0.2).

  Table = after the 2026-12-13 fixes (PING liveness, `local_refresh_ms`, 25 ms pings); first run in brackets where it changed.

  | condition | policy | miss % | p50 / p95 / p99 ms | bearing err ° | offloaded % |
  |---|---|---|---|---|---|
  | good | quanta | 0.0 | 3.0 / 3.5 / 22.6 (was 3.0 / 23.0 / 23.2) | 4.8 | 100 |
  | good | local | 0.0 | 20.0 / 20.3 / 20.3 | 4.8 | 0 |
  | good | offload | 0.0 | 3.0 / 3.4 / 22.9 | 4.8 | 100 |
  | wifi (2 ms + 0–8 ms jitter) | quanta | 0.0 | 16.2 / 23.8 / 25.9 | 4.8 | 100 |
  | wifi | local | 0.0 | 20.0 / 20.3 / 20.3 | 4.8 | 0 |
  | steps (0→50→150→300→0 ms) | quanta | 1.1 (was 1.8) | 20.0 / 20.3 / 23.0 (was 20.0 / 22.5 / 57.1) | 4.6 | 30 (was 22) |
  | steps | local | 0.0 | 20.0 / 20.3 / 20.3 | 4.6 | 0 |
  | steps | offload | 31.0 | 20.0 / 153.1 / 164.4 | 8.1 | 50 |
  | cut (4 s) | quanta | 1.0 | 3.0 / 20.1 / 22.5 | 4.8 | 75 |
  | cut | local | 0.0 | 20.0 / 20.3 / 20.3 | 4.8 | 0 |

- Reading: on a good link QUANTA's command latency is 6.7× lower than onboard at p50 (3.0 vs 20.0 ms) and 5.8× at p95 (3.5 vs 20.3). Under delay steps it misses 1.1% vs 31.0% for always-offload (always-onboard: 0%, because the built-in follower is cheap enough to run onboard). QUANTA's misses are the switch time: ~18 frames (0.6 s) to leave the laptop after a delay step (RTT window + hysteresis), and the 200 ms watchdog gap on a cut. Its median reaction under steps reads 60 frames now (was 18) only because the return to the laptop after the delay is cleared (~3.4 s) now lands inside the metric's 6 s window; before it took > 10 s and was not counted.
- Fixed: QUANTA's p95 on a good link was 23 ms (worse than onboard's 20.3), because every 5th offloaded frame re-ran the 20 ms onboard model inline to refresh `local_ms` and that frame's command waited behind it. The robot now re-times it at most once per `local_refresh_ms` (`RobotConfig`, default 1000 ms): p95 3.5 ms.
- Fixed: under a 150 ms delay the robot flipped Offload → Local ("link lost") 4 times in 15 s. Cause: both robot transports answered PING on their network thread and never handed it to the library, so with the task on the robot the only engine messages it saw were probe replies (~every 165 ms; one slip = > 200 ms gap). Transports now also queue the PING (`Transport::answers_pings()` stops a second PONG): 0 flips in the same run.
- §6.6: misses < 1% on a good link met (0%); frame latency p95 ≤ 100 ms met for QUANTA in every condition (≤ 24 ms; p99 ≤ 26 ms); RTT p95 only measured on localhost (0.30–0.39 ms), Wi-Fi not measured.
- Dashboard: dark design pass (tokens + `app.css`), Overview stat strip, Events feed, placement route board (incl. the robot's task and the baseline in force), Robot demo panel (60 s scripted fault timeline + policy selector). Layout key now `quanta.layout.v4` (old saved layouts dropped once; v4 = three columns from the third design pass, 2026-12-14).


### Phase 5 results (2026-12-14; spec `docs/superpowers/specs/2026-12-14-phase5-design.md`, plan `docs/superpowers/plans/2026-12-14-phase5.md`)

- Packages (esbuild pattern): `quanta-robotics` 0.1.0 (CLI + built dashboard, MIT) with optional dependencies `quanta-robotics-win32-x64` / `quanta-robotics-linux-x64` (`bin/quanta-engine`, `bin/quanta-sim-robot`). Binary lookup: `--engine`/`--sim-bin` → platform package → `./build/` (`cli/src/binaries.js`).
- Fits lookup: `--fits` → `./bench/results/fits.json` → per-user cache `fits-<version>.json` (`%LOCALAPPDATA%\quanta-robotics`, `$XDG_CACHE_HOME/quanta-robotics` or `~/.cache/quanta-robotics`). Missing → first start runs `bench` (4 workloads, `--target both`) + `fit` into a temp dir and renames into place (`cli/src/fits.js`); `quanta calibrate` re-measures. Measured: 14.9 s (CUDA build), 7.9 s (CPU-only build).
- Install proof outside the repo (path with spaces, throwaway `LOCALAPPDATA`): `npm install` of the two packed tgz → `npx quanta-robotics start` calibrates then serves the dashboard; second start uses the cache; `robot --sim` reaches Offload in 0.82 s; `calibrate` works.
- CI (`.github/workflows/ci.yml`): CPU-only engine + ctest + npm test on Windows and Ubuntu, CUDA build-only, ESP32 compile. Release (`release.yml`, on `v*` tags): CUDA 13.3.1 engine for `75-real;80-real;86-real;89-real;90-real;120`, Linux built on ubuntu-22.04 with `-DQUANTA_MARCH=x86-64-v2` (portable; dev builds keep `native`), three tgz + `QuantaClient-<v>.zip` on a GitHub release. No npm publish in CI. **Neither workflow has run yet; the Linux build has never been compiled.**
- README with measured figures (`bench/readme_figures.py` → `assets/`). Repo: https://github.com/BholeyChature01/Quanta (private).

---

## 3. Architecture

```
Robot (Pi or ESP32)                              Laptop
┌─────────────────────────────┐   WebSocket   ┌──────────────────────────────────┐
│ Sensors → QUANTA client ────┼──── frame ───▶│ Engine (C++/CUDA, own process)   │
│ Onboard fallback model      │               │  ├─ Network endpoint              │
│ Safety layer + watchdog  ◀──┼── command ────┤  ├─ Scheduler + cost model        │
│ Motor control               │               │  ├─ CPU executor (OpenMP)         │
└─────────────────────────────┘               │  ├─ GPU executor (CUDA streams)   │
                                              │  └─ Profiler (feeds cost model)   │
                                              │              ▲ JSON lines (stdio) │
                                              │ Node CLI ────┘ serves dashboard   │
                                              │ Dashboard (React, browser)        │
                                              └──────────────────────────────────┘
```

Key decisions (do not change without updating this file):

- **Engine is a standalone C++17/CUDA executable** (`quanta-engine`). Node only launches it, relays events and serves the dashboard. Reason: a CUDA crash must not take down the dashboard, and the engine must be testable alone.
- **WebSockets for every network link.** Robot ↔ engine, ESP32 ↔ engine, Node ↔ browser dashboard. The local engine → Node hop is JSON lines over the engine's stdin/stdout (Node spawns the engine). Engine and Linux robots use IXWebSocket (pinned, TLS/zlib off, TCP_NODELAY patched in for accepted sockets); the ESP32 library uses its own small RFC 6455 client.
- **The robot side is a library**, not an agent: the robot's own program owns its sensors and motors and calls QUANTA (decided with the user 2026-12-13).
- **Reflexes never leave the robot.** Motor loop, obstacle stop, watchdog and command validity checks always run on the robot.
- **CUDA runtime linked statically** in release builds so users need only the NVIDIA driver. No GPU → engine runs CPU-only and reports it.
- **npm distribution follows the esbuild pattern:** main package + one optional binary package per platform.

---

## 4. Repository layout

```
quanta-robotics/
├── CLAUDE.md
├── README.md
├── engine/                      # C++17 / CUDA engine (standalone process)
│   ├── CMakeLists.txt
│   ├── include/quanta/          # public headers
│   ├── src/
│   │   ├── main.cpp             # subcommands: bench, serve, robot
│   │   ├── workloads/           # blur, voxel, matmul
│   │   │   ├── cpu/             # OpenMP implementations
│   │   │   └── cuda/            # .cu kernels + host wrappers
│   │   ├── scheduler/           # cost model, decision rule, hysteresis
│   │   ├── executors/           # Executor: one worker thread + FIFO per target (CPU, GPU)
│   │   ├── demo/                # GPU contention demo (`demo` subcommand)
│   │   ├── profiler/            # timers, EMA updates, NVML/CPU stats
│   │   ├── telemetry/           # JSON line writer/reader, aggregator, event emitter
│   │   ├── live/                # `live` subcommand: commands on stdin, events on stdout
│   │   └── net/                 # robot server (IXWebSocket), link model, robot brain, fault injector
│   └── tests/                   # unit tests + CPU/GPU output-equivalence tests
├── robot/                       # robot library for Linux (CMake: quanta_robot), sim robot, tests
│   ├── README.md                # "add QUANTA to your robot" (Linux + ESP32)
│   ├── src/                     # WsTransport (IXWebSocket)
│   ├── examples/sim_robot/      # simulated robot (`quanta robot --sim`)
│   └── tests/
├── protocol/                    # single source of truth for messages
│   └── PROTOCOL.md              # see §7
├── scripts/dev.js               # `npm run dev`: CLI (engine + relay) + Vite dev server
├── cli/                         # npm main package (Node, ESM, no build step)
│   ├── package.json
│   ├── bin/quanta.js            # `quanta-robotics start | robot --sim`
│   └── src/                     # binary resolver, engine launcher, WS relay, static server
├── dashboard/                   # React + TypeScript web app (built into cli/ on release)
├── firmware/arduino/QuantaClient/ # Arduino library (ESP32); src/quanta/ = portable core shared with robot/
├── bench/
│   ├── configs/                 # size sweeps per workload
│   ├── results/                 # CSV output (gitignored except samples/)
│   ├── plot_crossover.py        # temporary until dashboard exists
│   ├── plot_demo.py             # demo summary + timeline SVG (temporary)
│   ├── robot_scenario.py        # end-to-end engine + sim robot scenario (Phase 3 checks)
│   └── eval.py                  # Phase 4: QUANTA vs always-local vs always-offload, 4 link conditions
│   └── readme_figures.py        # README figures (assets/*.svg) from bench/results, no hand-entered numbers
├── assets/                      # README images: logo, figures (bench/readme_figures.py), dashboard screenshot
├── packages/                    # per-platform npm packages (package.json + README; bin/ staged by scripts/stage-binaries.js)
├── scripts/stage-binaries.js    # copy a build's binaries into packages/<platform>/bin/
├── LICENSE                      # MIT (copy in firmware/arduino/QuantaClient/)
└── .github/workflows/           # ci.yml (build + test), release.yml (v* tag -> GitHub release assets)
```

Create directories only when the current phase needs them.

---

## 5. Cost model and scheduler

Predicted latency for task *k*, input size *n*, target *d*:

```
T_d(k, n) = T_send(n) + T_queue,d + (α_{k,d} + β_{k,d} · n) + T_return
```

| Term | Meaning | Source |
| --- | --- | --- |
| `T_send`, `T_return` | Network transfer each way | bytes ÷ measured bandwidth + ½ RTT_p95. **0 when target is the robot itself** |
| `T_queue,d` | Wait before target is free | executor's queued work estimate |
| `α` | Fixed cost per call (kernel launch, thread start-up) | fitted from benchmarks |
| `β` | Cost per unit of input (pixel, point, element) | fitted from benchmarks |
| Host↔GPU copy | GPU target only | **skip when data is already resident on the GPU** |

### Decision rule

1. Compute `T_d` for each available target.
2. Drop targets where `T_d + margin > deadline`.
3. Pick the lowest remaining `T_d`. If none qualify → run the task's lightweight fallback on the robot.
4. After execution, update α, β for that (task, target) with an EMA of the measured time.

### Scheduling several tasks at once (HEFT-style)

Picking the fastest target per task in isolation overloads the GPU while the CPU idles. With multiple ready tasks:

1. **Order by deadline** (earliest deadline first). Safety-related work always first.
2. **Place by earliest finish time** on each target: queue wait + transfer + compute. Data already resident on the GPU usually stays there.
3. **Respect headroom:** a target above its load cap (`gpu_load_cap`) only receives work that cannot meet its deadline anywhere else.
4. **Reserve CPU cores** (`reserved_cpu_cores`) for networking, GPU feeding and telemetry; OpenMP uses the rest.

### Tunables (live in one config struct; defaults below, all overridable via CLI flags)

| Name | Default | Meaning |
| --- | --- | --- |
| `frame_deadline_ms` | 100 | end-to-end budget per frame |
| `safety_margin_ms` | 10 | added to predictions before comparing to deadline |
| `ema_alpha` | 0.2 | weight of newest measurement in α/β updates |
| `rtt_window` | 100 | samples in the rolling RTT window |
| `rtt_percentile` | 95 | percentile used for network terms (never the mean) |
| `hysteresis_gain` | 0.15 | a new target must win by ≥15% … |
| `hysteresis_frames` | 5 | … for this many consecutive frames before switching |
| `watchdog_ms` | 200 | robot stops/falls back if no valid command in this time |
| `gpu_load_cap` | 0.85 | max sustained GPU load before work spills to CPU/robot |
| `reserved_cpu_cores` | 2 | cores kept free for engine I/O, GPU feeding, telemetry |
| `max_kernel_ms` | 50 | longest allowed single kernel; split work that exceeds it |
| `max_frame_kb` | 50 | target compressed frame size |
| `send_queue_depth` | 1 | frames in flight per robot; newer frame replaces a stale one |
| `telemetry_hz` | 15 | dashboard summary rate (10–20) |

Fitting α, β: linear fit of measured median time vs `n` over the size sweep, minimising absolute relative error (IRLS seeded by 1/median² weights), α clamped ≥ 0. Store fits in `bench/results/fits.json` and load them at engine start.

Online learning (Phase 2): per (task, target) the engine keeps `scale`, an EMA (`ema_alpha`) of log(measured wall time ÷ `(α + β·n)`), ratio clamped to [0.01, 100]; predictions use `scale · (α + β·n)`. The log form unlearns a slowdown as fast as it learned it. Executors update it after every task. `T_queue,d` is the predicted work queued on the target; if its running task has overrun its prediction, the waiting work is scaled by that overrun. Each target not chosen for a task gets a shadow probe every 5 frames, queued after the frame's real work, so its scale stays fresh (demo only so far). GPU load comes from NVML (loaded at run time, so the engine still starts without a driver). A target whose running task is more than `safety_margin_ms` past its prediction counts as overloaded too (same rule as `gpu_load_cap`): it reacts within one task, while NVML lags ~100 ms.

---

## 6. Benchmarking rules and performance standards (non-negotiable)

Wrong benchmarks make the whole project meaningless. Every timing in this repo must follow these rules.

### 6.1 GPU timing

- Time kernels with `cudaEventRecord` / `cudaEventSynchronize` / `cudaEventElapsedTime`. Never wrap an async launch in `std::chrono` without synchronizing first.
- Report **H2D copy, kernel, D2H copy separately** (events), plus `total_ms` = synchronised `steady_clock` wall time of the whole call (staging copies included), which is what the cost model predicts.
- Use **pinned host memory** (`cudaMallocHost`) for transfer buffers.
- Wrap every CUDA call in an error-check macro (`QUANTA_CUDA_CHECK`). Check `cudaGetLastError()` after every launch.

### 6.2 CPU timing

- Use `std::chrono::steady_clock`.
- CPU baselines must be **multi-threaded (OpenMP) and compiled with `-O3 -march=native`** (or MSVC equivalent). Never compare a single-threaded naive loop against CUDA.
- Record the OpenMP thread count used.

### 6.3 Procedure

- Create the CUDA context before any measurement (first CUDA call costs hundreds of ms).
- **10 warm-up iterations**, then **≥30 measured iterations** per (workload, target, size).
- Report **median and p95**, not mean only.
- Verify CPU and GPU outputs match (tolerance per workload) before recording timings.
- Size sweep: powers of two across the realistic range for each workload.

### 6.4 CSV schema (`bench/results/<workload>.csv`)

```
workload,target,size,unit,threads,iter,h2d_ms,kernel_ms,d2h_ms,total_ms,host,gpu_name,commit
```

One row per measured iteration. Aggregation (median/p95) happens in analysis, not at write time.

### 6.5 Workloads (Phase 1)

| Workload | Input size unit | Sweep range | CPU impl | GPU impl |
| --- | --- | --- | --- | --- |
| `blur` — 5×5 Gaussian blur, grayscale u8 | pixels | 160×120 → 3840×2160 | OpenMP over rows | tiled shared-memory kernel |
| `voxel` — voxel-grid downsample of XYZ float points | points | 1k → 2M | OpenMP hash + reduce | hash/sort-based kernel |
| `matmul` — batched small float matrix multiply | elements | 1k → 16M | OpenMP blocked | tiled kernel |

### 6.6 Performance standards (check every phase against these)

Starting targets, to be tuned after Phase 1 measurements. If a change makes one of these worse, say so with numbers.

| Area | Target |
| --- | --- |
| Network | RTT p95 ≤ 20 ms on 5 GHz Wi-Fi, same room |
| Network | Frame payload ≤ 50 KB; stale frames dropped (latest frame wins) |
| End-to-end | Frame latency p95 ≤ 100 ms; deadline misses < 1% on a good link |
| Cost model | Median prediction error ≤ 15% vs measured |
| Scheduler | < 0.1 ms per decision |
| GPU | Stock clocks; sustained load ≤ 85%; every kernel ≤ `max_kernel_ms` |
| GPU | Temperature and clock speed sampled; throttling flagged on the dashboard |
| CPU | `reserved_cpu_cores` kept free; OpenMP threads = cores − reserved |
| Dashboard | 10–20 updates/s; telemetry overhead < 2% of engine time (measure it) |
| Safety | Watchdog 200 ms; obstacle stop works with no network |

### 6.7 GPU rules

- **Never** change GPU clocks, power limits, fan curves or call any overclocking API. Driver/firmware manage clocks and throttle on heat; heavy work does not overclock the GPU.
- Throttling shifts timings, which is why α/β are updated online; never rely only on start-up benchmarks.
- Keep kernels short. On Windows a GPU that also drives the display is reset if a kernel runs ~2 s; `max_kernel_ms` keeps us far below that and keeps latency predictable.
- GPU utilisation from the driver says whether a kernel was running, not how efficiently. Label it that way; don't present it as efficiency.

### 6.8 Telemetry rules

- The engine aggregates stats and emits summaries at `telemetry_hz`; never one dashboard message per task.
- Telemetry runs on a reserved core and must not block executors.
- Measure telemetry overhead (engine time with vs without telemetry) and keep it < 2%.

---

## 7. Message protocol (summary — full spec in `protocol/PROTOCOL.md`)

Binary over WebSocket between robot and engine; JSON lines over stdio between engine and the Node CLI, which relays them over WebSocket to the dashboard.

### Robot ↔ engine header (little-endian, packed)

```
u32 magic      = 'QNTA'
u16 version    = 1
u16 type       // HELLO, FRAME, SENSOR, COMMAND, PING, PONG, PLACEMENT, BYE
u32 seq        // frame sequence number, set by the robot
u64 t_capture  // robot steady-clock µs at capture
u32 payload_len
```

`COMMAND` payload: `seq_of_frame`, `linear_vel`, `angular_vel`, `valid_for_ms`.

**Clock rule:** the robot never trusts the laptop's clock. It computes validity as `its own t_capture(seq_of_frame) + valid_for_ms`. No clock sync is required.

### Engine → dashboard events (JSON, one per line/message; fields in `protocol/PROTOCOL.md`)

Protocol version 3. `hello`, `state`, `placement` (all `T_d` terms per target + scheduler pick + chosen + deadline), `task_stats` (per workload × target latency p50/p95/max, misses, queue per target, aggregated per tick — replaces per-task `task_started`/`task_finished`, §6.8), `model` (α, β, scale), `hw_stats` (CPU %, GPU kernel-busy %, temp, clock, memory, throttle reasons), `robot_stats` (connected robot, its mode, decision with all terms, robot `policy`), `net_stats` (RTT p50/p95, bandwidth, injected faults), `robot_log`, `mode_changed`, `demo_summary`, `error`; the CLI adds `engine_exit`. Later: `bench_point`. Commands back: `start`, `stop`, `hog`, `net` (fault injector), `policy` (robot placement: `quanta` \| `local` \| `offload` baselines), `quit`.

Any change to the protocol must update `PROTOCOL.md`, the C++ codec, the JS decoder and the ESP32 library **in the same change**, and bump `version`. The robot codec is one file shared by engine, Linux library and ESP32 library (`firmware/arduino/QuantaClient/src/quanta/protocol.{h,cpp}`).

---

## 8. Safety rules (non-negotiable)

These apply to all robot-side code, including the ESP32 library. They live in `firmware/arduino/QuantaClient/src/quanta/robot.cpp` (shared by Linux and ESP32) and are tested in `robot/tests/test_robot.cpp`.

1. The obstacle stop and watchdog **must not depend** on the network, the engine or the scheduler.
2. A command is applied **only if** `seq_of_frame > last_applied_seq` **and** `now < valid_until`. Otherwise drop it.
3. No valid command within `watchdog_ms` → switch to Local fallback; if fallback cannot produce commands → **Safe stop** (motors off).
4. On **any** unexpected error in robot code: stop the motors first, then log.
5. Mode transitions are one step at a time: Offload ⇄ Local fallback ⇄ Safe stop, with hysteresis.
6. An obstacle in any mode stops the motors immediately.

Never weaken these to make a demo work. If a change touches `robot/` or `firmware/`, state explicitly in the PR how rules 1–6 still hold.

---

## 9. Commands

```bash
# Engine: configure + build (CUDA on)
cmake -S engine -B build -DCMAKE_BUILD_TYPE=Release -DQUANTA_CUDA=ON
cmake --build build -j

# Engine: CPU-only build (no NVIDIA GPU)
cmake -S engine -B build-cpu -DCMAKE_BUILD_TYPE=Release -DQUANTA_CUDA=OFF
cmake --build build-cpu -j

# Tests (includes CPU/GPU output-equivalence tests)
ctest --test-dir build --output-on-failure

# Windows: run the above from a shell set up by (VS 18 Build Tools; provides cl, cmake, ninja, ctest)
#   "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
#   add -G Ninja to the configure step. CUDA arch defaults to 120; override with -DCMAKE_CUDA_ARCHITECTURES=<cc>.

# Benchmarks (--target cpu|gpu|both; both verifies CPU/GPU outputs match at every size before timing)
.\build\quanta-engine.exe bench --workload blur   --out bench/results/blur.csv   --target both
.\build\quanta-engine.exe bench --workload voxel  --out bench/results/voxel.csv  --target both
.\build\quanta-engine.exe bench --workload matmul --out bench/results/matmul.csv --target both
.\build\quanta-engine.exe fit    --in bench/results --out bench/results/fits.json
.\build\quanta-engine.exe verify --fits bench/results/fits.json

# GPU contention demo (Phase 2): 30 s at 30 fps, GPU hog 10–20 s; writes bench/results/demo_<policy>.csv
.\build\quanta-engine.exe demo --policy quanta     # [--seconds S] [--hog-start S] [--hog-end S] [--fits P] [--out P] [--events P|-]
.\build\quanta-engine.exe demo --policy gpu        # always-GPU baseline (needs a GPU)
python bench/plot_demo.py bench/results          # summary + bench/results/demo_timeline.svg

# Crossover plots (temporary, until the dashboard has them)
python bench/plot_crossover.py bench/results

# CLI + dashboard (run from the repo root; engine must be built). Fits: --fits, else
# bench/results/fits.json, else measured on first start into the per-user cache (~15 s).
npm install
npm run build                                 # dashboard -> cli/dashboard-dist
node cli/bin/quanta.js start                  # http://127.0.0.1:7878 [--engine P] [--fits P] [--port N] [--no-open]
                                              #   robots: ws://<laptop-ip>:7879/ [--robot-port N|0] [--robot-token T]
npm run dev                                   # engine + relay on 7878 and Vite on http://localhost:5173
npm test                                      # CLI (node:test, incl. real-engine e2e) + dashboard (Vitest)
.\build\quanta-engine.exe live                # engine alone: type {"cmd":"start"} / {"cmd":"hog","on":true} / {"cmd":"stop"}

# Robot side (Phase 3): the library goes into the robot's own program, see robot/README.md
node cli/bin/quanta.js robot --sim            # simulated robot [--server ws://H:7879/] [--seconds S] [--hide-ball A-B]
.\build\quanta-engine.exe bench --workload follow --out bench/results/follow.csv --target both
python bench/robot_scenario.py                 # engine + sim robot end to end; writes bench/results/robot_scenario.json

# Phase 4 evaluation: policies x conditions (good, wifi, steps, cut) x runs, ~19 min for 3 runs
python bench/eval.py                           # [--runs 3] [--policies quanta,local,offload] [--conditions good,wifi,steps,cut]
                                               #   writes bench/results/eval_summary.{csv,md}, eval_timeline.svg, eval_frames/
.\build\robot\quanta-sim-robot.exe --csv frames.csv   # sim robot alone, one row per camera frame (what eval.py scores)
python bench/readme_figures.py                 # redraw assets/{hero,steps,contention}.svg from bench/results after eval/demo/scenario
cmake -S robot -B build-robot && cmake --build build-robot   # robot library alone (on a Pi / Jetson)

# Phase 5 packaging (npm publish is manual and needs the user's OK; CI never publishes)
node cli/bin/quanta.js calibrate              # re-measure this machine into the per-user fits cache
node scripts/stage-binaries.js build win32-x64   # copy build/ binaries into packages/win32-x64/bin/
npm pack --dry-run -w cli                     # what the main package ships
# Release: bump the version in cli/package.json, packages/*/package.json (and optionalDependencies),
#   library.properties; tag vX.Y.Z and push the tag -> release.yml attaches 3 tgz + QuantaClient zip.
#   Then, by hand: npm publish quanta-robotics-win32-x64-X.Y.Z.tgz; npm publish quanta-robotics-linux-x64-X.Y.Z.tgz;
#   npm publish quanta-robotics-X.Y.Z.tgz (platform packages first).

# ESP32 library: compile the example (Arduino IDE's bundled CLI; ESP32 core installed)
"C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" compile --fqbn esp32:esp32:esp32cam --library firmware/arduino/QuantaClient firmware/arduino/QuantaClient/examples/FollowColor
```

---

## 10. Coding conventions

### C++ / CUDA

- C++17, CUDA (target the GPU in use; set `CMAKE_CUDA_ARCHITECTURES` explicitly).
- `clang-format` (Google style, 100 cols). Run before committing.
- Namespaces: `quanta::`, `quanta::cuda::`, `quanta::sched::`, `quanta::net::`.
- Every workload exposes the same interface so the scheduler can treat targets uniformly:

  ```cpp
  struct WorkloadResult { double h2d_ms, kernel_ms, d2h_ms, total_ms; };
  class Workload {
   public:
    virtual std::string name() const = 0;
    virtual size_t size_units(const Input&) const = 0;      // the n in the cost model
    virtual WorkloadResult run_cpu(const Input&, Output&) = 0;
    virtual WorkloadResult run_gpu(const Input&, Output&) = 0;
    virtual bool outputs_match(const Output&, const Output&) const = 0;
  };
  ```
- No exceptions across thread boundaries; executors return status values.
- RAII wrappers for CUDA memory, streams and events. No raw `cudaFree` in business logic.
- GPU-resident data stays on the GPU between pipeline stages; copying back is an explicit, timed step.

### Node CLI (`cli/`)

- Plain Node ESM, no build step, minimal dependencies.
- Resolves the engine binary from the installed platform package; falls back to `--engine <path>` for dev.
- Never does compute. It launches, relays and serves.

### Dashboard (`dashboard/`)

- React + TypeScript (Vite). Charts must handle a stream of ~30 updates/s without dropping frames: **uPlot** (canvas) for charts, **react-grid-layout** for drag/resize (decided 2026-12-13).
- Every displayed number comes from an engine event. **No hard-coded or hand-entered values.**
- Panels: Overview (stat strip), Events, Controls, Placement (route board), Pipeline, Hardware, Latency timeline, Crossover curves, Robot, Network, Robot demo.

**The dashboard must stay editable.** Second design pass 2026-12-14, the user's palette ("chart table at night": navy #111844 ground, indigo slate #4B5694 surfaces, steel #7288AE, cream #EAE0CF ink and the one chrome accent; targets robot = cream, CPU = steel, GPU = brass; weights 400/500, no glows or shadows, 4 px spacing grid). README figures (`bench/readme_figures.py`, `assets/`) use the same tokens. Third pass 2026-12-14 (Warp-style type and components, same palette): monospace panel titles, labels, figures and buttons; 4 px radii; bordered status chips; dot-grid page ground. Layout: name centred in the top bar; key numbers (Overview, figures sized to their panel), Robot and Controls in the wide centre column; placement bars and Network on the left, latency timelines and Pipeline on the right; Robot demo, Events, Hardware and Crossover below. Under 900 px the panels stack in one column, centre column first (`stackLayout`), and drag is off. Keep it structured so it can be redesigned without touching the engine or the data code:

- **Data layer separate from UI.** One store (`dashboard/src/data/`) receives engine events over the WebSocket and holds current state and short history. Panels only read from the store via typed selectors; they never open sockets or parse messages.
- **Panel registry.** Each panel is a self-contained component in `dashboard/src/panels/<name>/`, registered by id in `dashboard/src/panels/registry.ts` with its title, default size and the store data it needs. Adding/removing/swapping a panel = one registry entry.
- **Layout as config.** Which panels show, their order, size and grid position live in `dashboard/layouts/default.json`. Users can drag, resize, hide and restore panels; their layout is saved locally and can be exported/imported as JSON.
- **Theme tokens.** All colours, fonts, spacing and radii come from one theme file (`dashboard/src/theme/tokens.ts`, exposed as CSS variables). No hard-coded colours or sizes inside panels. A redesign should be a theme + layout change, not a rewrite.
- **Documented data contract.** The store's shape is documented in `dashboard/DATA.md` so custom panels can be written later without engine changes.
- **Correct numbers before polish.** Change the look through `tokens.ts` + `app.css` + `layouts/default.json`; no animations beyond what explains a change.

### Robot library (`robot/`, `firmware/arduino/QuantaClient/`)

- One portable C++17 core in `firmware/arduino/QuantaClient/src/quanta/` (no OS, no exceptions required, no network), built by CMake and the Arduino IDE. Platform code only in transports (`robot/src/ws_transport.cpp`, `QuantaClient.cpp`).
- Network work never runs on the thread that calls `Robot::update()` (rule 1): Linux uses IXWebSocket's thread, ESP32 a FreeRTOS task.
- A sketch must not name its `QuantaClient` variable `quanta` (namespace clash).

---

## 11. How Claude should work in this repo

- **Work in small, verifiable steps.** Build and run tests after each change.
- **Evidence before claims.** Never state a speedup, crossover point or latency without the CSV or log that shows it. Quote the numbers and the file.
- **When touching a kernel or a CPU workload:** rerun its equivalence test and its benchmark, and compare against the previous CSV.
- **Check results against the performance standards (§6.6)** before calling a phase or feature done. Report which targets are met, missed or not yet measurable.
- **Stay in the current phase.** Don't scaffold later phases unless asked. Note ideas under §13 instead.
- **Ask before:** changing the protocol, the cost model formula, tunable defaults, safety rules, or the package/distribution design.
- **Never:** touch GPU clocks or power settings; let sustained GPU load run past `gpu_load_cap` for throughput; time async GPU work without sync; compare against a single-threaded CPU baseline; move safety logic off the robot; add ROS 2 as a required dependency; turn the engine into a Node addon; commit large binaries or raw benchmark dumps.
- Update §2 (status) and §9 (commands) whenever they change.

---

## 12. Evaluation plan (run in simulation 2026-12-13: `bench/eval.py`, results in §2; repeat on real hardware)

Baselines: **always-local**, **always-offload**, **QUANTA**.

Metrics: deadline miss rate; end-to-end latency p50/p95/p99; task quality (fallback accuracy); robot CPU load / power if measurable; reaction time (frames between link change and new placement).

Experiments: CPU/GPU crossover (idle); GPU contention on/off; good link; degraded link (delay/jitter steps via the built-in delay injector or `tc netem`); link loss.

Demo (60 s): robot follows an object with detection on laptop GPU → delay added → dashboard shows switch to onboard detector → link cut → safe stop within watchdog → link back → offload resumes.

---

## 13. Prior work (cite in README)

- FogROS2 (UC Berkeley) — robot → cloud offloading for ROS 2. https://arxiv.org/abs/2205.09778
- FogROS2-LS — latency-sensitive server selection. https://autolab.berkeley.edu/assets/publications/media/2024-05-FogROS2-LS.pdf
- QoS-aware Adaptive Task Placement (May 2026) — Raspberry Pi testbed, closest work. https://arxiv.org/html/2606.00552v1
- Offload or Overload (Microsoft Research, 2026) — onboard/edge/cloud GPU measurement study. https://arxiv.org/abs/2603.18284
- ROS 2 `adaptive_component` — manual CPU/GPU/FPGA selection. https://docs.ros.org/en/jazzy/p/adaptive_component
- NVIDIA NITROS — zero-copy GPU transport for ROS 2.

**QUANTA's angle:** one cost model across robot, laptop CPU and laptop GPU, with network latency, GPU contention and deadlines, on low-cost hardware, no cloud, installable with one npm command.

### Ideas parking lot


- (add ideas here instead of building them early)
- Move the shadow-probe rule from the demo into the scheduler when Phase 3 adds the serve loop.
- Piecewise (per size regime) cost fits if a future workload's curve has cache steps the line misses.
- GPU hog: size kernels by time (events) instead of cycles, so they stay ~8 ms when the power cap lowers clocks.
- Custom laptop-side tasks for robots (today only the built-in `follow`); Python robot library; QuantaClient on non-ESP32 boards (needs a task/thread for the network); verify Sec-WebSocket-Accept and fragmented frames in the ESP32 client if it ever talks to something other than the engine.
- Robot frames as JPEG (protocol has the format code; engine counts JPEG as bad frames today).

---

## 14. Open decisions

- [x] npm package name: `quanta-robotics` (free on npm 2026-12-14), plus `quanta-robotics-win32-x64` / `-linux-x64`. Licence MIT. Repo private on GitHub; npm publish by hand (decided with the user 2026-12-14).
- [x] C++ WebSocket library: IXWebSocket v13.0.0 (pinned commit) for engine + Linux robots; own small client in the ESP32 library.
- [x] Dashboard chart library: uPlot; layout: react-grid-layout.
- [x] Onboard fallback: built-in colour follower (same task as the laptop runs); users can pass their own via `fallback(...)`.
- [x] Message encoding: fixed little-endian structs, bounds-checked decode (`protocol/PROTOCOL.md`).

Full specification: the "QUANTA: Latency-Aware Compute Orchestration for Robots" Claude Doc.

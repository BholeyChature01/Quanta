# QUANTA protocol

Single source of truth for messages. Any change updates this file, the C++ codec
(`engine/src/telemetry/`), the JS side (`cli/src/commands.js`, `dashboard/src/data/types.ts`) and,
for the robot link, the ESP32 library, in the same change, and bumps the version.

## Engine ↔ Node (local, JSON lines) — protocol version 3

Version 3 (Phase 4) adds the `policy` command, `robot_stats.policy` and `mode_changed.what = "policy"`.

Version 2 (Phase 3) adds `hello.robot_port`, `t_send_ms`/`t_return_ms` in placement candidates,
the events `robot_stats`, `net_stats`, `robot_log`, `mode_changed.what = "net"` and the `net`
command.

`quanta-engine live` reads **commands** from stdin and writes **events** to stdout, one compact
JSON object per line (`\n` or `\r\n`). stdout carries nothing else; logs go to stderr.
`quanta-engine demo --events <path|->` writes the same events for a timed demo.

The Node CLI relays events to browsers unchanged over WebSocket `/ws` and adds one event of its
own (`engine_exit`). Browsers send commands as JSON text messages; the CLI validates them and
writes them to the engine's stdin.

### Common rules

- Every event has `type` (string) and `t_ms` (number, ms since the engine started, steady clock).
- Times are milliseconds (`_ms`), utilisation is a fraction in [0, 1] (`_util`).
- A value the engine cannot measure (no GPU, no NVML, unknown) is `null`, never 0 or -1.
- Targets are `"cpu"`, `"gpu"`, `"robot"` or `"fallback"`.
- Consumers ignore unknown fields (fields may be added without a version bump; removing or
  changing a field bumps the version).

### Events (engine → Node)

**`hello`** — once, first line.

| Field | Type | Meaning |
| --- | --- | --- |
| `protocol` | int | 3 |
| `robot_port` | int | port robots connect to (`live --robot-port`); 0 = robot link off |
| `commit` | string | engine build commit or `"unknown"` |
| `has_gpu` | bool | a CUDA GPU is usable |
| `gpu_name` | string \| null | |
| `omp_threads` | int | OpenMP threads used by the CPU target |
| `config` | object | every tunable from CLAUDE.md §5 by name (`frame_deadline_ms`, `safety_margin_ms`, `ema_alpha`, `rtt_window`, `rtt_percentile`, `hysteresis_gain`, `hysteresis_frames`, `watchdog_ms`, `gpu_load_cap`, `reserved_cpu_cores`, `max_kernel_ms`, `max_frame_kb`, `send_queue_depth`, `telemetry_hz`) |
| `workloads` | array | `{name, unit, size}`; `size` (units per task) is `null` until a demo builds its inputs — use `placement.workloads[].size` |

**`state`** — on every change and once a second.

| Field | Type | Meaning |
| --- | --- | --- |
| `running` | bool | a demo is running |
| `policy` | string \| null | `"quanta"` or `"gpu"` while running |
| `hog` | bool | GPU hog active |
| `elapsed_s` | number | seconds since the demo started (0 when idle) |

**`hw_stats`** — every tick (`telemetry_hz`, default 15/s), also while idle.

| Field | Type | Meaning |
| --- | --- | --- |
| `cpu_util` | number \| null | whole-machine CPU busy fraction |
| `gpu_util` | number \| null | NVML: fraction of time a kernel was running ("kernel busy"), **not** efficiency |
| `gpu_temp_c` | number \| null | |
| `gpu_sm_clock_mhz` | number \| null | |
| `gpu_mem_used_mb`, `gpu_mem_total_mb` | number \| null | |
| `gpu_throttle` | string[] \| null | active slowdown reasons: `sw_power_cap`, `hw_slowdown`, `sw_thermal`, `hw_thermal`, `hw_power_brake`; `[]` = none; `null` = unknown |

**`placement`** — every tick while a demo runs. Latest decision per workload stream.

| Field | Type | Meaning |
| --- | --- | --- |
| `deadline_ms`, `margin_ms` | number | `frame_deadline_ms`, `safety_margin_ms` |
| `workloads[]` | array | one per stream |
| `.workload`, `.size` | string, int | stream name, units per task (the `n` in the cost model) |
| `.scheduler_pick` | target | the scheduler's raw choice |
| `.chosen` | target | target actually used (after hysteresis; always `gpu` for policy gpu) |
| `.candidates[]` | array | `{target, t_send_ms, t_queue_ms, t_compute_ms, t_return_ms, t_total_ms, meets_deadline, overloaded}` — `t_compute_ms` = scale·(α+β·n); `t_send_ms`/`t_return_ms` = network terms (0 for laptop targets in the local demo, `null` while infinite: link not measured yet); `t_total_ms` = all terms (`null` if infinite); `overloaded` = above `gpu_load_cap` or running task overrun > `safety_margin_ms` |

**`task_stats`** — every tick while a demo runs. Tasks that finished since the previous tick.

| Field | Type | Meaning |
| --- | --- | --- |
| `window_ms` | number | length of the window |
| `groups[]` | array | per (workload, target): `{workload, target, count, misses, fallbacks, errors, probes, p50_ms, p95_ms, max_ms, predicted_mean_ms}`; latency = submit → finish; stats cover real tasks only (`count`), probes/fallbacks/errors are counted apart; percentiles nearest-rank; 0 when `count` = 0 |
| `targets[]` | array | `{target, queued_ms}` — predicted queued work (T_queue) at tick time |

**`model`** — every tick while a demo runs.

| Field | Type | Meaning |
| --- | --- | --- |
| `entries[]` | array | `{workload, target, alpha_ms, beta_ms, scale}`; prediction = `scale · (alpha_ms + beta_ms · n)` |

**`mode_changed`** — `{what: "demo" | "hog" | "net" | "policy", on: bool, reason: string}`; for `net`,
`on` = any fault injected and reason is `command`; for `policy`, `on` = a baseline is active and reason
is the policy name; otherwise reason is `command`,
`time` (demo `seconds` ran out), `timed` (timed `demo` subcommand), `demo stopped`, `demo ended`
or `quit`.

**`demo_summary`** — when a demo ends: `{policy, tasks, misses, fallbacks, errors,
latency_p50_ms, latency_p95_ms, latency_p99_ms, decision_us_p50, decision_us_p99,
hog_max_kernel_ms}`. Probes are excluded from all of these.

**`robot_stats`** — every tick. The connected robot (one at a time) and the engine's decision for it.

| Field | Type | Meaning |
| --- | --- | --- |
| `enabled`, `port` | bool, int | robot link listening, on which port |
| `connected` | bool | a robot has said HELLO and is connected |
| `policy` | `"quanta"` \| `"local"` \| `"offload"` | who places the robot's task (`policy` command); reported with or without a robot |
| `name`, `peer` | string \| null | robot name from HELLO, its IP |
| `mode` | `"Offload"` \| `"Local"` \| `"SafeStop"` \| null | the robot's own mode (its safety layer decides it; from RobotStatus) |
| `obstacle` | bool \| null | robot reports an obstacle |
| `robot_placement` | target \| null | placement the robot follows now (from RobotStatus) |
| `placement` | target \| null | what the engine decided last (`robot`, `cpu`, `gpu`) |
| `local_ms` | number \| null | robot's onboard compute time per frame |
| `last_offload_ms` | number \| null | robot-measured capture → command latency of the last offloaded frame |
| `frames`, `probes`, `sensors`, `commands` | int | received FRAMEs (probes counted apart), SENSOR messages, COMMANDs sent |
| `bad_frames`, `frames_replaced`, `refused`, `decode_errors` | int | unsupported/invalid frames, frames replaced by a newer one before processing, refused connections (second robot, token), undecodable messages |
| `proc_ms_p50`, `proc_ms_max` | number \| null | engine time per frame (decode → command sent) |
| `decision` | object \| null | `{deadline_ms, scheduler_pick, candidates[]}` (candidates as in `placement`), null when no robot |

**`net_stats`** — every tick. The robot link as the cost model sees it.

| Field | Type | Meaning |
| --- | --- | --- |
| `connected` | bool | |
| `rtt_p50_ms`, `rtt_p95_ms` | number \| null | over the last `rtt_window` PING/PONG samples; null before the first |
| `rtt_samples` | int | |
| `bandwidth_mb_s` | number \| null | estimate used for T_send (MB/s) |
| `bandwidth_measured` | bool | false = still the 5 MB/s default |
| `pings`, `pongs` | int | |
| `dropped_in`, `dropped_out` | int | messages dropped by the fault injector |
| `fault` | object | `{delay_ms, jitter_ms, drop, cut}` currently injected |

**`robot_log`** — `{message}`: robot connected, disconnected, refused (and why), said BYE; missing `follow` fits.

**`error`** — `{message}`; a rejected command or a failure. The engine keeps running.

**`engine_exit`** (sent by the CLI, not the engine) — `{code: int | null, signal: string | null}`.

### Commands (Node → engine)

Flat JSON objects; any other key or type is rejected with an `error` event.

| Command | Fields | Rules |
| --- | --- | --- |
| `{"cmd":"start"}` | `policy`: `"quanta"` (default) \| `"gpu"`; `seconds`: number ≥ 0, 0 = until `stop` | error if a demo runs, or policy gpu without a GPU |
| `{"cmd":"stop"}` | — | error if nothing runs; emits `mode_changed`, `demo_summary`, `state` |
| `{"cmd":"hog","on":true}` | `on`: bool, required | error without a GPU or with no demo running |
| `{"cmd":"quit"}` | — | stops a running demo, exits 0. stdin EOF does the same |
| `{"cmd":"policy","robot":"local"}` | `robot`: `"quanta"` \| `"local"` \| `"offload"`, required | who places the robot's task from the next frame: QUANTA (cost model + hysteresis), `local` = always the robot, `offload` = always the cheapest laptop target even past the deadline (Phase 4 baselines). The robot's safety layer is unchanged under every policy. Error if the robot link is off |
| `{"cmd":"net"}` | `delay_ms`, `jitter_ms`: number in [0, 60000]; `drop`: number in [0, 1]; `cut`: bool; all optional, missing = 0/false (so `{"cmd":"net"}` clears every fault) | fault injector on the robot link: delay + uniform jitter on everything the engine sends (order kept), drop with probability `drop`, `cut` drops both ways. Error if the robot link is off. Emits `mode_changed` (`what: "net"`) |

## Robot ↔ engine (binary over WebSocket) — version 1

Codec: `firmware/arduino/QuantaClient/src/quanta/protocol.{h,cpp}` (shared by the robot library, the
Arduino library and the engine). One binary WebSocket message = one QUANTA message. Little-endian,
no padding. The robot connects to `ws://<laptop>:7879/` (engine `live --robot-port`). One robot at a
time; a second one gets `BYE "another robot is connected"`.

### Header (24 bytes)

| Offset | Type | Field |
| --- | --- | --- |
| 0 | u8[4] | magic `Q` `N` `T` `A` |
| 4 | u16 | version = 1 |
| 6 | u16 | type: 1 HELLO, 2 FRAME, 3 SENSOR, 4 COMMAND, 5 PING, 6 PONG, 7 PLACEMENT, 8 BYE |
| 8 | u32 | seq (FRAME/SENSOR: robot frame sequence; COMMAND: engine counter) |
| 12 | u64 | t_capture: robot steady-clock µs on FRAME/SENSOR (echoed on COMMAND); sender's µs on PING, echoed on PONG |
| 20 | u32 | payload_len (must equal message size − 24; max 4 MiB) |

A message with a bad magic, version, type, length, field range or a NaN velocity is dropped
(counted, never crashes). `str` = u8 length + bytes.

### RobotStatus (16 bytes, on every FRAME and SENSOR)

`u8 mode` (0 Offload, 1 Local, 2 SafeStop) · `u8 obstacle` · `u8 placement` (0 robot, 1 cpu, 2 gpu:
what the robot follows now) · `u8 reserved` · `f32 local_ms` (EMA of on-robot compute, −1 unknown) ·
`f32 last_offload_ms` (capture → command received for the last offloaded frame, −1 none) ·
`u32 last_offload_seq`.

### Payloads

| Type | Direction | Payload |
| --- | --- | --- |
| HELLO (kind 0) | robot → engine | `u8 0` · `str name` (≤32) · `str token` (≤64, "" none) · `u16 watchdog_ms` · `u8 task` (1 follow) · `u8 r,g,b,tol` (colour to follow) · `f32 max_linear` · `f32 max_angular` · `f32 target_area_frac` · `u32 min_area_px` · `f32 local_ms` |
| HELLO (kind 1) | engine → robot | `u8 1` · `u8 accepted` · `f32 deadline_ms` · `str message` |
| FRAME | robot → engine | RobotStatus · `u8 probe` · `u8 format` (1 RGB888, 2 JPEG) · `u16 width` · `u16 height` · `u16 reserved` · pixels (RGB888: exactly w·h·3 bytes) |
| SENSOR | robot → engine | RobotStatus (sent instead of FRAME while running locally, so the engine still sees the robot) |
| COMMAND | engine → robot | `u32 seq_of_frame` · `f32 linear_vel` (m/s) · `f32 angular_vel` (rad/s) · `u16 valid_for_ms` · `u8 flags` (bit0 valid = a target was seen, bit1 probe) · `u8 computed_on` (1 cpu, 2 gpu) |
| PLACEMENT | engine → robot | `u8 target` (0 robot, 1 cpu, 2 gpu) · 3 × u8 reserved · `f32 t_robot_ms` · `f32 t_cpu_ms` · `f32 t_gpu_ms` (predicted T_d, −1 unknown) |
| PING / PONG | both | none; PONG echoes the PING's seq and t_capture |
| BYE | both | `str reason` |

### Rules

- **Validity (CLAUDE.md §8 rule 2):** the robot applies a COMMAND only if `seq_of_frame >
  last_applied_seq` and its own clock `now < t_capture(seq_of_frame) + valid_for_ms`, where
  `t_capture(seq)` is the value the robot stored when it sent that frame. The echoed header
  t_capture is never trusted. Probe replies are never applied.
- **In flight:** at most one non-probe FRAME in flight (`send_queue_depth` 1). Frames captured while
  one is in flight are not sent.
- **Placement:** the engine sends PLACEMENT whenever it changes and once after HELLO. `robot` means
  run the task on board and send SENSOR; the robot then sends a probe FRAME every 5 frames so the
  laptop path stays measured.
- **RTT:** the engine PINGs every 25 ms and keeps `rtt_window` samples (2.5 s); network terms use
  `rtt_percentile`. Bandwidth = frame bytes ÷ (last_offload_ms − engine processing ms − RTT p50),
  EMA.
- **Liveness:** every engine message counts as proof the link is up, PING included. A transport
  may answer PING on its own network thread (so RTT measures the link, not the robot's loop), but
  it still hands the PING to the robot library (`Transport::answers_pings()`).
- **Onboard timing:** while offloading, the robot re-runs its onboard model at most once per
  `local_refresh_ms` (default 1000) to keep `local_ms` fresh; the result is not applied.

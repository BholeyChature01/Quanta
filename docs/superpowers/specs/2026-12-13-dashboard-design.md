# Dashboard track design: live events, Node CLI, first dashboard

Approved in chat 2026-12-13 (transport A: JSON lines on stdout). Calls marked *(builder call)* were
not discussed and can be changed.

## Intent

Watch QUANTA decide live. Start the GPU contention demo from a browser, switch the GPU hog on and
off by hand, and see placements move to the CPU and back, with predicted vs measured latency, the
cost model and hardware state, all from engine measurements. This is the first slice of the
dashboard; it grows with Phases 3–4 (network, robot).

## Goals

- `quanta-engine live`: an engine mode driven by JSON commands on stdin that streams aggregated
  JSON events on stdout at `telemetry_hz`.
- `node cli/bin/quanta.js start`: launches the engine, relays events to the browser over a
  WebSocket, relays commands back, serves the dashboard.
- Dashboard (React + TS) with six panels: Pipeline, Placement decision, Latency timeline,
  Crossover curves, Hardware, Controls. Structure per CLAUDE.md §10 (store, registry, layout
  config, theme tokens, DATA.md).
- `protocol/PROTOCOL.md` defines every engine↔Node event and command.
- Telemetry overhead measured and < 2% (§6.8).

## Non-goals

- Network and Robot mode panels (no data until Phase 3). Live benchmarks (`bench_point`).
- npm packaging / per-platform binaries (Phase 5). The CLI takes `--engine <path>`.
- Visual design, branding, animations (§10: deferred).
- Editing tunables from the dashboard. Controls only start/stop the demo and toggle the hog.

## Constraints

- stdout of `live` is the event channel: one JSON object per line, nothing else. Logs go to stderr.
- Telemetry aggregates; never one message per task (§6.8). It must not block executors.
- Every number on screen comes from an engine event; no hand-entered values (§10).
- GPU stats are read-only NVML queries; nothing touches clocks or power (§6.7). Utilisation is
  labelled "kernel busy %", not efficiency.
- The engine still builds and runs CPU-only and without NVML; events then mark GPU fields `null`.

## Approaches considered (engine → Node transport)

- **A. JSON lines on stdout, commands on stdin (chosen).** No C++ WebSocket library before the
  robot needs one; engine stays a separate process and can be tested by piping. Costs: the local
  hop is not a WebSocket, so CLAUDE.md §3 changes.
- B. WebSocket server in the engine now. Matches CLAUDE.md as written but forces the C++ library
  choice (§14) and a dependency before Phase 3.

## Design

### Engine

- **Shared demo loop.** Extract the frame loop from `run_demo` into one function used by both
  `demo` (timed hog, CSV) and `live` (manual hog, events). Behaviour of `demo` is unchanged; its
  CSV and numbers must match the Phase 2 results within run-to-run noise.
- **`live` subcommand:** `quanta-engine live [--fits P]`. Emits `hello` at start, then idles.
  Reads one JSON command per line from stdin. stdin EOF = quit (the CLI died). Runs at most one
  demo at a time; the demo runs until `stop` or its optional `seconds` elapse.
- **`demo --events <path|->`:** the timed demo can also write the same event stream (used for the
  telemetry overhead test and for testing without Node).
- **Telemetry:** executors' `on_done` callbacks add each finished task to an aggregator under a
  short mutex (they already take one for CSV rows). A telemetry thread wakes at `telemetry_hz`,
  swaps out the window, computes summaries and writes lines to stdout. Only that thread formats
  JSON or touches stdout. In `live` it ticks while idle too (`hw_stats`, `state`); `placement`,
  `task_stats` and `model` are sent only while a demo runs.
- **Hardware stats:** extend the NVML monitor with temperature, SM clock, memory used/total and
  clock-event (throttle) reasons; add process-independent CPU utilisation (Windows
  `GetSystemTimes`, Linux `/proc/stat`) *(builder call)*. Sampled at the monitor's 100 ms period.
- **JSON:** events are written with a small hand-written writer (escaping strings, non-finite
  numbers as `null`); commands are flat objects parsed by a small reader that rejects anything
  else with an `error` event *(builder call: no JSON dependency for a handful of flat objects)*.

### Events (engine → Node), commands (Node → engine)

Every event: `{"type": ..., "t_ms": <ms since engine start>, ...}`. Full field lists go in
`protocol/PROTOCOL.md`; summary:

| Event | When | Content |
| --- | --- | --- |
| `hello` | once at start | protocol version 1, engine build/commit, has_gpu, gpu_name, OMP threads, all tunables, workloads with sizes |
| `state` | on change + 1 Hz | idle/running, policy, hog on/off, elapsed s |
| `placement` | each tick | per workload: latest decision, every target's T_queue/T_compute/T_total, meets_deadline, overloaded, scheduler pick, hysteresis pick, deadline, margin |
| `task_stats` | each tick | per workload × target over the tick window: count, latency p50/p95/max, predicted mean, misses, fallbacks, errors, probes; per target: queued_ms, running |
| `model` | each tick | per workload × target: α, β, scale |
| `hw_stats` | each tick | CPU %, GPU kernel-busy %, temp °C, SM clock MHz, mem used/total MB, throttle reasons (list), any field `null` if unknown |
| `mode_changed` | on change | demo started/stopped, hog on/off, with reason |
| `demo_summary` | demo end | tasks, misses, fallbacks, errors, latency p50/p95/p99, decision µs p50/p99 |
| `error` | on bad command or failure | message |

Commands: `{"cmd":"start","policy":"quanta"|"gpu","seconds":<optional>}`, `{"cmd":"stop"}`,
`{"cmd":"hog","on":true|false}`, `{"cmd":"quit"}`.

CLAUDE.md §7 listed `task_started` / `task_finished` per task; that contradicts §6.8, so they are
replaced by the aggregated `task_stats` *(builder call)*. `bench_point` and `net_stats` come later.

### Node CLI (`cli/`)

- Plain ESM, no build step. One dependency: `ws` (Node has no built-in WebSocket server)
  *(builder call)*.
- `start [--engine P] [--fits P] [--port 7878] [--no-open]`: spawns the engine, splits stdout into
  lines, parses each, broadcasts to browser clients, keeps the latest `hello`, `state` and
  latest event of each type so a newly opened tab gets a snapshot. Engine stderr is passed through
  to the terminal.
- Browser → engine: only the four commands above, validated by shape, re-serialised before
  writing to stdin.
- **Security:** listens on 127.0.0.1 only; the WebSocket upgrade checks `Origin` is the CLI's own
  origin (blocks other websites from driving the GPU hog). `--dev-origin <url>` adds the Vite dev
  server's origin for `npm run dev`.
- **Engine exit:** the CLI keeps serving, sends `{"type":"engine_exit","code":...}` and the
  dashboard shows it. A CUDA crash never takes down the dashboard.
- Serves the built dashboard from `cli/dashboard-dist/`.

### Dashboard (`dashboard/`)

- Vite + React + TypeScript. Charts: uPlot (canvas, small, handles ~30 updates/s). Panel
  drag/resize: react-grid-layout *(builder calls; record in CLAUDE.md §14)*.
- `src/data/`: one WebSocket client + store (`useSyncExternalStore`, no state library), ring
  buffers of ~60 s history at `telemetry_hz`, typed selectors. Panels never touch the socket.
- `src/panels/<name>/` + `src/panels/registry.ts`; `layouts/default.json`; layout saved to
  localStorage with export/import JSON; `src/theme/tokens.ts` as CSS variables; `DATA.md`.
- Panels:
  - **Pipeline:** per target: queued ms, running yes/no, tasks/s.
  - **Placement decision:** per workload: T_d per target as bars against deadline − margin,
    scheduler pick vs hysteresis pick, overloaded flags.
  - **Latency timeline:** p50/p95 per workload over time, deadline line, hog-on shading, target
    shown per workload (colour or lane).
  - **Crossover curves:** predicted `scale · (α + β·n)` per target vs size (log axes), live
    measured point at the demo size.
  - **Hardware:** CPU %, GPU kernel-busy %, temp, clock, memory; throttle reasons flagged.
  - **Controls:** policy, start/stop, hog toggle, connection and engine state, last
    `demo_summary`.
- Dev: `npm run dev` runs the CLI (engine + relay) and the Vite dev server, which proxies `/ws`.
  `npm run build` builds the dashboard into `cli/dashboard-dist/`.

### Tests

- Engine: JSON writer escaping/non-finite; command parser (valid, malformed, unknown cmd);
  aggregator percentiles and window swap; `live` smoke test piping commands
  (start → hog on → stop → quit) and checking event types and that every stdout line parses.
- CLI: `node:test` for line splitting across chunk boundaries, command validation, Origin check,
  snapshot on connect, `engine_exit` relay (using a fake engine script).
- Dashboard: store reducer/selectors unit tests (Vitest); a browser check that all six panels
  render with live data.

### Evidence to report

- Telemetry overhead: `demo` with vs without `--events`, 3 interleaved pairs; report telemetry
  thread CPU time ÷ process CPU time and latency p50/p95 delta. Target < 2%.
- Dashboard update rate (events/s received) and that the browser keeps up (no growing backlog).
- `demo` results unchanged vs Phase 2 (0 misses, similar p95).

## Left to the builder

Exact JSON field names, ring-buffer length, panel default sizes, colours (placeholder tokens),
how the timeline shows target per workload, CPU % method on Linux.

## CLAUDE.md updates in the same change

§2 status, §3 (engine ↔ Node link is JSON lines over stdio; robot link stays WebSocket), §7 event
list, §9 commands, §14 (chart library decided: uPlot; dashboard layout: react-grid-layout).

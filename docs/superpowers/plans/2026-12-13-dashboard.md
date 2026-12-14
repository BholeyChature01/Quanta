# Dashboard Track (first slice) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `quanta-engine live` streams aggregated JSON-line events on stdout and takes JSON-line commands on stdin; `node cli/bin/quanta.js start` relays them to a React dashboard with six live panels.

**Architecture:** The Phase 2 demo loop becomes a reusable `DemoSession` that both `demo` (timed hog, CSV) and `live` (manual hog) drive. Finished tasks feed a `TelemetryAggregator`; a telemetry thread emits summaries at `telemetry_hz`. The Node CLI spawns the engine, relays lines over a localhost WebSocket (`ws`), and serves the Vite-built dashboard.

**Tech Stack:** C++17/CUDA engine (existing CMake, custom EXPECT test harness in `engine/tests/test_main.cpp`), Node 26 ESM + `ws`, React 18 + TypeScript + Vite, uPlot, react-grid-layout, Vitest.

**Spec:** `docs/superpowers/specs/2026-12-13-dashboard-design.md`

## Global Constraints

- `live` stdout carries only JSON lines (one object per line); all logs go to stderr.
- Telemetry aggregates; never one event per task. Only the telemetry thread formats JSON or writes stdout. Executor callbacks hold the aggregator mutex only to append a sample.
- Default `telemetry_hz` = 15 (from `Config`). No tunable defaults change.
- Every event has `"type"` and `"t_ms"` (ms since engine start). `hello` carries `"protocol": 1`.
- Unknown GPU values are JSON `null`, never 0 or -1. Non-finite numbers serialise as `null`.
- GPU utilisation is labelled "kernel busy %" in the UI, never "efficiency". NVML is read-only.
- CPU-only build must compile and `live` must run without a GPU or NVML.
- CLI listens on 127.0.0.1 only; WebSocket upgrades from any Origin other than the CLI's own (plus `--dev-origin`) are rejected with 403.
- Browser → engine: only `start` / `stop` / `hog` / `quit`, validated and re-serialised by the CLI.
- Dashboard panels read only from the store via selectors; no hard-coded colours or sizes in panels (theme tokens only); no hand-entered numbers.
- Engine build/test: `cmd //c "<scratchpad>\b.cmd" all` (vcvars + Ninja, CUDA and CPU-only builds, ctest). The repo is not a git repo: commit steps are skipped.
- `demo` behaviour and CSV columns unchanged.

## Review Focus

- Engine dies or is killed mid-demo (CUDA error, Ctrl+C): CLI stays up, dashboard shows `engine_exit`, browser tab does not spin. → Task 6 test `engine exit is relayed`.
- A line of engine stdout split across two `data` chunks, or two lines in one chunk: relayed as exactly the original events. → Task 6 test `splits lines across chunks`.
- Browser sends `start` while a demo runs, or `hog on` with no GPU: engine replies with an `error` event and keeps running. → Task 5 command tests.
- Browser tab opened mid-demo: receives `hello` + latest `state` immediately so panels render without waiting. → Task 6 test `snapshot on connect`.
- Dashboard left open for minutes: history buffers stay bounded (ring buffer length fixed). → Task 7 test `ring buffer is bounded`.

---

### Task 1: JSON line writer and command reader

**Files:**
- Create: `engine/include/quanta/json_line.hpp`, `engine/src/telemetry/json_line.cpp`
- Modify: `engine/CMakeLists.txt` (add source to `QUANTA_SOURCES` and `QUANTA_TEST_SOURCES`), `engine/tests/test_main.cpp`

**Interfaces:**
- Produces:
  - `class quanta::JsonWriter` — builds one object: `JsonWriter& key(const char*)`, `value(double)` (non-finite → `null`), `value(int64_t)`, `value(bool)`, `value(const std::string&)` (escapes `"` `\` and control chars as `\uXXXX`), `null()`, `begin_object()/end_object()`, `begin_array()/end_array()`, `std::string str() const`. Commas inserted automatically.
  - `struct quanta::Command { std::string cmd; std::string policy; double seconds = 0; bool on = false; };`
  - `bool quanta::parse_command(const std::string& line, Command& out, std::string& err);` — accepts a flat JSON object with string/number/bool values only; `cmd` required and one of `start|stop|hog|quit`; `start.policy` defaults `"quanta"`, must be `quanta|gpu`; `start.seconds` optional ≥ 0 (0 = until stop); `hog.on` required bool. Anything else → false with `err` set.

- [ ] **Step 1: Write failing tests** in `test_main.cpp` block "json":
  - writer: `{"a":1.5,"b":null,"s":"x\"y\\\n"}` from key/value calls incl. `NAN` → `null` and newline → `\n`; nested array of objects round-trips commas.
  - parser: `{"cmd":"start","policy":"gpu","seconds":5}` → ok; `{"cmd":"hog","on":true}` → `on==true`; `{"cmd":"hog"}` → false; `{"cmd":"rm"}` → false; `not json` → false; `{"cmd":"start","x":{}}` → false; `{"cmd":"start","policy":"cpu"}` → false.
- [ ] **Step 2:** Build; expect compile failure (`json_line.hpp` missing).
- [ ] **Step 3:** Implement. Reader: hand-written scanner over one object (whitespace, string with escapes, number via `std::strtod`, `true/false/null`); reject nesting.
- [ ] **Step 4:** Build + ctest both builds. Expected: `[PASS] All QUANTA tests passed.`

### Task 2: Telemetry aggregator

**Files:**
- Create: `engine/include/quanta/telemetry.hpp`, `engine/src/telemetry/telemetry.cpp`
- Modify: `engine/CMakeLists.txt`, `engine/tests/test_main.cpp`

**Interfaces:**
- Consumes: `JsonWriter` (Task 1), `Target`, `target_to_string`.
- Produces:
  - `struct TaskSample { std::string workload; Target target; double latency_ms, predicted_ms; bool missed, probe, fallback, error; };`
  - `class TelemetryAggregator { void add(TaskSample s); /* thread-safe, O(1) amortised */ std::vector<TaskSample> swap(); };`
  - `struct GroupStats { std::string workload; Target target; int64_t count, misses, fallbacks, errors, probes; double p50_ms, p95_ms, max_ms, predicted_mean_ms; };`
  - `std::vector<GroupStats> summarise(const std::vector<TaskSample>&);` — groups by (workload, target); probes counted but excluded from latency percentiles; fallbacks grouped under target `fallback`; percentile = nearest-rank on sorted latencies (same as `demo.cpp`'s `percentile`).

- [ ] **Step 1: Failing tests** block "telemetry": 4 samples blur/cpu latencies {1,2,3,10} + 1 probe at 50 → count 4, probes 1, p50 2, max 10, p95 3 (nearest-rank index `int(0.95*3)=2`); `swap()` twice → second empty; 2 threads × 10000 `add` → 20000 swapped.
- [ ] **Step 2:** Build; expect compile failure.
- [ ] **Step 3:** Implement (vector under `std::mutex`, `swap` exchanges with an empty vector).
- [ ] **Step 4:** Build + ctest both. Expected PASS.

### Task 3: Hardware stats

**Files:**
- Modify: `engine/include/quanta/gpu_monitor.hpp`, `engine/src/profiler/gpu_monitor.cpp`, `engine/tests/test_main.cpp`
- Create: `engine/include/quanta/cpu_monitor.hpp`, `engine/src/profiler/cpu_monitor.cpp` (+ CMake lists)

**Interfaces:**
- Produces:
  - `struct GpuStats { double load = -1, temp_c = -1, sm_clock_mhz = -1, mem_used_mb = -1, mem_total_mb = -1; std::vector<std::string> throttle; bool known = false; };` — `-1` = unknown (writer emits `null`).
  - `GpuStats GpuLoadMonitor::stats() const;` (copy under a mutex; `load()` unchanged). NVML symbols loaded the same way as now: `nvmlDeviceGetTemperature` (GPU sensor), `nvmlDeviceGetClockInfo` (`NVML_CLOCK_SM`), `nvmlDeviceGetMemoryInfo`, `nvmlDeviceGetCurrentClocksEventReasons` (fallback `...ThrottleReasons`). Reasons mapped to names: `sw_power_cap`, `hw_slowdown`, `sw_thermal`, `hw_thermal`, `hw_power_brake`; idle/app-clock bits ignored. A missing symbol leaves that field unknown.
  - `class CpuMonitor { double utilisation() const; /* [0,1] or -1 */ };` background thread, 100 ms period, Windows `GetSystemTimes`, Linux `/proc/stat`.

- [ ] **Step 1: Failing tests:** after 300 ms, `CpuMonitor().utilisation()` in [0,1]; `GpuLoadMonitor` on CUDA build with GPU: `stats().known`, `temp_c` in (0,120), `sm_clock_mhz > 0`, `mem_total_mb > mem_used_mb > 0`; CPU-only build: `!stats().known`.
- [ ] **Step 2:** Build; expect compile failure.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Build + ctest both. Expected PASS (prints sampled values).

### Task 4: DemoSession refactor + `demo --events`

**Files:**
- Create: `engine/include/quanta/session.hpp`, `engine/src/demo/session.cpp`, `engine/src/telemetry/events.cpp`, `engine/include/quanta/events.hpp`
- Modify: `engine/src/demo/demo.cpp` (becomes a thin timed driver), `engine/include/quanta/demo.hpp` (`std::string events_path;` "" = off, "-" = stdout), `engine/src/main.cpp` (`--events`), CMake lists.

**Interfaces:**
- Consumes: Tasks 1–3.
- Produces:
  - `class DemoSession` (one run): `DemoSession(const Config&, sched::CostModel&, std::string policy, bool has_gpu, TelemetryAggregator*)`; `void step(int64_t frame)` (decide + submit one frame for all streams, probes after); `bool set_hog(bool on)`; `bool hog() const`; `void finish()` (stop hog, drain executors); `Summary summary() const` (tasks, misses, fallbacks, errors, latency p50/p95/p99, decision µs p50/p99, hog_max_kernel_ms); `const std::vector<Row>& rows()` for the CSV; `std::vector<PlacementSnapshot> latest_placements() const` (last `PlacementDecision` + scheduler pick + hysteresis pick per workload, under a mutex); `double queued_ms(Target)`, `bool running(Target)`; `const std::vector<std::string>& workloads()`, `size_t size_units(const std::string&)`.
  - `class EventEmitter { EventEmitter(std::ostream&, const Config&); void hello(...); void state(...); void tick(DemoSession* s /*nullable*/, const GpuStats&, double cpu); void mode_changed(const std::string& what, bool on, const std::string& reason); void demo_summary(const Summary&); void error(const std::string&); }` — writes one line per event, flushes after each tick. Field names exactly as in `protocol/PROTOCOL.md` (written in Task 5).
  - `class TelemetryThread { TelemetryThread(EventEmitter&, std::function<void()> tick_fn, int hz); ~TelemetryThread(); }` — `sleep_until`-paced, joins on destruction.
- Rule: `run_demo` keeps its timed hog schedule and CSV; with `events_path` set it also runs a `TelemetryThread`.

- [ ] **Step 1: Regression baseline:** run `.\build\quanta-engine.exe demo --policy quanta --out <scratch>\before.csv` and keep the `[DEMO]` line.
- [ ] **Step 2: Failing test** block "session": CPU-only `DemoSession` with policy `quanta`, 10 `step()` calls, `finish()` → `summary().tasks == 30`, `errors == 0`, `latest_placements().size() == 3`, each with ≥ 1 candidate.
- [ ] **Step 3:** Build; expect compile failure.
- [ ] **Step 4:** Move the loop body from `demo.cpp` into `DemoSession` without changing logic; `run_demo` drives it frame by frame.
- [ ] **Step 5:** Build + ctest both. Expected PASS.
- [ ] **Step 6: Regression:** `demo --policy quanta` and `demo --policy gpu`: same CSV header; quanta `misses=0`, gpu misses within 1100–1250 (Phase 2: 1176). `demo --policy quanta --events <scratch>\ev.jsonl`: every line parses (`python -c "import json,sys;[json.loads(l) for l in open(sys.argv[1])]" <path>`), ~15 `hw_stats`/s, one `demo_summary` matching the `[DEMO]` line.

### Task 5: `live` subcommand + PROTOCOL.md

**Files:**
- Create: `engine/src/live/live.cpp`, `engine/include/quanta/live.hpp`, `protocol/PROTOCOL.md`
- Modify: `engine/src/main.cpp`, CMake lists, `engine/tests/test_main.cpp`

**Interfaces:**
- Consumes: Tasks 1–4.
- Produces:
  - `int run_live(const Config&, const std::string& fits_path, std::istream& in, std::ostream& out);` — CLI `quanta-engine live [--fits P]`.
  - `class LiveController { LiveController(const Config&, sched::CostModel&, bool has_gpu, EventEmitter&); void handle(const Command&); void frame_tick(); bool running() const; }` — `handle` is unit-testable without stdin. A frame thread steps the session at 30 fps while running.
- Rules: `start` while running → `error` "demo already running"; `hog` with no GPU or while idle → `error`; `policy gpu` without GPU → `error`; `stop` → `finish()`, `demo_summary`, `mode_changed`; `seconds` > 0 auto-stops; `quit` or stdin EOF → stop, emit final `state`, return 0. A bad line → `error` event, loop continues.
- `PROTOCOL.md` "Engine ↔ Node (JSON lines)" section: every event and command from the spec table with exact field names, types, units and `null` rules; protocol version 1.

- [ ] **Step 1: Failing tests** block "live": `LiveController` on CPU-only path with an `std::ostringstream` emitter: `start` → `mode_changed` line; second `start` → `error`; `hog on` without GPU → `error`; `stop` → `demo_summary` line; every output line passes `parse`-as-object check (reuse a test helper that checks balanced braces + starts with `{"type":`).
- [ ] **Step 2:** Build; expect compile failure.
- [ ] **Step 3:** Implement + write `PROTOCOL.md`.
- [ ] **Step 4:** Build + ctest both. Expected PASS.
- [ ] **Step 5: Manual pipe check:** `(echo {"cmd":"start","seconds":3}; timeout 5) | .\build\quanta-engine.exe live` style run in PowerShell via a script file of commands with a delay; stdout lines all parse; `hello` first.

### Task 6: Node CLI relay

**Files:**
- Create: `package.json` (root, workspaces `cli`, `dashboard`; scripts `dev`, `build`, `test`), `cli/package.json` (`"type":"module"`, bin `quanta`, dep `ws`), `cli/bin/quanta.js`, `cli/src/engine.js`, `cli/src/relay.js`, `cli/src/server.js`, `cli/src/commands.js`, `cli/test/*.test.js`, `cli/test/fake-engine.js`
- Modify: `.gitignore` (`node_modules/`, `cli/dashboard-dist/`)

**Interfaces:**
- Consumes: event/command shapes from `protocol/PROTOCOL.md`.
- Produces:
  - `lineSplitter(onLine): (chunk: string) => void` (`engine.js`) — buffers partial lines.
  - `validateCommand(obj): {ok: true, line: string} | {ok: false, error: string}` (`commands.js`).
  - `startServer({engineCmd: string[], port, devOrigins: string[], staticDir}) → Promise<{url, close()}>` (`server.js`) — spawns the engine, WS path `/ws`, snapshot = latest event per `type` (sent in order `hello`, `state`, then others), `engine_exit` event `{type, code, signal}` on exit.
  - `quanta start [--engine P] [--fits P] [--port 7878] [--no-open] [--dev-origin URL]`; opens the browser with the platform opener (`start`/`open`/`xdg-open`) unless `--no-open`. Missing engine path → clear error, exit 1.

- [ ] **Step 1: Failing tests** (`node --test cli/test`): `splits lines across chunks` (`'{"a":1}\n{"b'` + `'":2}\n'` → 2 lines); `validateCommand` accepts the four commands, rejects `{"cmd":"rm"}`, extra keys, wrong types; with `fake-engine.js` (prints `hello`, echoes stdin commands as `{"type":"echo",...}`, exits on `quit`): `snapshot on connect`, `command reaches engine`, `rejects foreign origin` (403), `engine exit is relayed`. Plus `engine-live.test.js` using the real `build/quanta-engine(.exe)` (skipped if absent): start → receives `hw_stats` within 1 s → stop → `demo_summary`.
- [ ] **Step 2:** `npm install`; run tests; expect failures (modules missing).
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** `npm test -w cli`. Expected: all pass.

### Task 7: Dashboard data layer

**Files:**
- Create: `dashboard/package.json`, `dashboard/vite.config.ts` (proxy `/ws` → `ws://127.0.0.1:7878`, `build.outDir` `../cli/dashboard-dist`), `dashboard/tsconfig.json`, `dashboard/index.html`, `dashboard/src/main.tsx`, `dashboard/src/data/types.ts`, `dashboard/src/data/store.ts`, `dashboard/src/data/socket.ts`, `dashboard/src/data/ring.ts`, `dashboard/src/data/selectors.ts`, `dashboard/src/data/store.test.ts`, `dashboard/DATA.md`

**Interfaces:**
- Consumes: PROTOCOL.md event types.
- Produces:
  - `types.ts`: TS types for every event (`HelloEvent`, `StateEvent`, `PlacementEvent`, `TaskStatsEvent`, `ModelEvent`, `HwStatsEvent`, `ModeChangedEvent`, `DemoSummaryEvent`, `ErrorEvent`, `EngineExitEvent`, union `EngineEvent`).
  - `class Ring<T>(capacity)` with `push`, `toArray`, `length`.
  - `store.ts`: `apply(state: DashState, ev: EngineEvent): DashState` (pure) and `useDash<T>(selector: (s: DashState) => T): T` via `useSyncExternalStore`; `send(cmd)` exported from `socket.ts`. History capacity = 60 s × `telemetry_hz` from `hello` (default 900).
  - `selectors.ts`: `selectPipeline`, `selectPlacements`, `selectLatencySeries(workload)`, `selectCurves(workload)`, `selectHw`, `selectControls`.
- [ ] **Step 1: Failing Vitest tests:** `apply` on `hello` sets config; `task_stats` appends to per-workload series; `engine_exit` sets `engine: "exited"`; `ring buffer is bounded` (push 1000 into capacity 900 → length 900, first item is #100).
- [ ] **Step 2:** `npm test -w dashboard` → fail.
- [ ] **Step 3:** Implement; write `DATA.md` (store shape, selectors, how to add a panel).
- [ ] **Step 4:** `npm test -w dashboard` → pass.

### Task 8: Panels, registry, layout, theme

**Files:**
- Create: `dashboard/src/theme/tokens.ts` (+ `applyTokens()` writing CSS vars), `dashboard/src/panels/registry.ts`, `dashboard/layouts/default.json`, `dashboard/src/App.tsx`, `dashboard/src/layout/Grid.tsx` (react-grid-layout, localStorage key `quanta.layout.v1`, export/import JSON, hide/restore), `dashboard/src/panels/{pipeline,placement,latency,crossover,hardware,controls}/index.tsx`, `dashboard/src/charts/UPlotChart.tsx`

**Interfaces:**
- Consumes: Task 7 selectors and `send`.
- Produces: `registry: Record<PanelId, {title: string; component: React.FC; defaultSize: {w: number; h: number}}>`; `PanelId = "pipeline"|"placement"|"latency"|"crossover"|"hardware"|"controls"`.
- Panel content per spec §Dashboard. Crossover: log-log axes, sizes from 1e3 to 1e7 units, one line per target `scale·(α+β·n)`, measured point from latest `task_stats` p50 at the demo size. Latency timeline: one uPlot per workload, p95 lines per target, deadline line, hog-on bands from `mode_changed` history. Hardware: GPU util labelled "GPU kernel busy %"; throttle reasons shown as a warning badge.
- [ ] **Step 1: Failing test:** `registry.test.ts` — every id in `layouts/default.json` exists in the registry and vice versa.
- [ ] **Step 2:** Run → fail. **Step 3:** Implement. **Step 4:** `npm test -w dashboard`, `npm run build` (typecheck + build) → pass.
- [ ] **Step 5: Browser check:** `npm run build`, `node cli/bin/quanta.js start --engine .\build\quanta-engine.exe --no-open`, open `http://127.0.0.1:7878` in the built-in browser, start demo, hog on for ~10 s, hog off, stop. Expected: all six panels show live data; placement for blur/voxel moves to CPU after hog on and back after hog off; `demo_summary` shown; no console errors.

### Task 9: Evidence + docs

**Files:**
- Modify: `CLAUDE.md` (§2 status, §3 engine↔Node link = JSON lines on stdio, §7 event list, §9 commands, §14 chart lib = uPlot, layout = react-grid-layout), `protocol/PROTOCOL.md` if fields changed.

- [ ] **Step 1: Telemetry overhead:** 3 interleaved pairs `demo --policy quanta` vs `demo --policy quanta --events NUL`; record telemetry thread CPU time ÷ process CPU time (log at exit from `GetThreadTimes`/`GetProcessTimes` on stderr in `TelemetryThread` dtor) and latency p50/p95 deltas. Expected: < 2%.
- [ ] **Step 2: Update rate:** in the browser, count events/s received over 10 s (`hw_stats` ≈ 15/s) and confirm the store history length stays at capacity.
- [ ] **Step 3:** Update CLAUDE.md with numbers and files. Run full engine ctest (both builds), `npm test`.

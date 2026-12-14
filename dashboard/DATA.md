# Dashboard data contract

Panels never open sockets or parse messages. They read one store through selectors.
Event fields are defined in `protocol/PROTOCOL.md`; their TypeScript types are in
`src/data/types.ts`.

## Flow

```
engine (stdout JSON lines) → CLI relay (/ws) → src/data/socket.ts → dispatch(event)
  → apply(state, event) in src/data/store.ts → useDash(selector) in panels
```

- `socket.ts` connects to `/ws` on the page's own origin and reconnects every second.
  `send(cmd)` sends a command: `start` / `stop` / `hog` / `net`. The CLI validates it again.
- `apply` returns a new top-level state object for every event, so React sees the change.
  The history rings are shared between states and mutated in place.

## State (`DashState`)

| Field | Type | Source |
| --- | --- | --- |
| `conn` | `'connecting' \| 'open' \| 'closed'` | the WebSocket to the CLI |
| `engine` | `'unknown' \| 'running' \| 'exited'` | `hello` sets running, `engine_exit` sets exited |
| `exit` | `{code, signal}` | `engine_exit` |
| `hello` | `HelloEvent` | config (all tunables), GPU name, workloads |
| `state` | `StateEvent` | running, policy, hog, elapsed |
| `placement` | `PlacementEvent` | latest decision per workload |
| `model` | `ModelEvent` | α, β, scale per workload × target |
| `hw` | `HwStatsEvent` | latest hardware sample |
| `summary` | `DemoSummaryEvent` | last finished demo |
| `errors` | `{t_ms, message}[]` | last 20 `error` events |
| `hogBands` | `{start_s, end_s \| null}[]` | from `mode_changed` (`what: "hog"`), engine seconds |
| `taskStats`, `hwHist`, `placementHist` | `Ring<…>` | last 60 s of events (60 × `telemetry_hz` entries) |
| `robot` | `RobotStatsEvent` | latest `robot_stats`: connected robot, its mode, engine decision with all T_d terms |
| `net` | `NetStatsEvent` | latest `net_stats`: RTT p50/p95, bandwidth, injected faults |
| `netHist` | `Ring<{net, offload_ms}>` | last 60 s of `net_stats`, each with the robot's offload latency at that tick (`null` if no robot) |
| `robotLog` | `{t_ms, message}[]` | last 30 `robot_log` events |
| `feed` | `FeedItem[]` (`{t_ms, kind: 'ok'\|'warn'\|'bad'\|'info', text}`) | last 100 notable changes: engine start/exit, errors, robot connects, hog/demo/policy changes, link faults (from `net_stats`), robot mode and placement changes |

`robot.policy` (protocol 3) is who places the robot's task: `quanta`, or the baselines `local` /
`offload` (set with the `policy` command).

## Selectors (`src/data/selectors.ts`)

| Selector | Returns |
| --- | --- |
| `selectWorkloads` | workload names, from `placement`, or from `hello` before a demo starts |
| `selectDeadline` | `{deadline_ms, margin_ms}` |
| `selectPipeline` | per target: `{target, queued_ms, busy, tasks_per_s}`; empty when no demo is running |
| `selectPlacements` | `placement.workloads` |
| `selectLatencySeries(s, workload)` | `{t[], lines: [{target, p50[], p95[]}], misses}`, aligned for uPlot; `null` = no tasks on that target in that tick |
| `selectCurves(s, workload)` | `{n[], demoSize, lines: [{target, predicted[], measured[], scale}]}`: predicted = scale·(α+β·n) on a log grid of n, measured = latest p50 at the demo size |
| `selectHw` | `{latest, t[], cpu[], gpu[], gpu_load_cap}` (percent) |
| `selectControls` | connection, engine, GPU, `state`, `summary`, `errors` |
| `selectHogBands` | `hogBands` |
| `selectRobot` | `{live, port, stats, log, deadline_ms, watchdog_ms}`; `port` null/0 = robot link off |
| `selectNet` | `{live, latest, t[], p50[], p95[], offload[]}` aligned for uPlot |
| `selectTopBar` | `{conn, engine, gpuName, hasHello, robot: {name, mode} \| null, robotPort, uptime_s}` |
| `selectOverview` | stat strip over the last 150 ticks (~10 s): `missPct`, `tasks`, `p95`, `deadline`, `rttP95`, `robot`, `gpuBusy`, `cpuBusy`, `gpu_load_cap`, each with a `…Spark` series |
| `selectFeed` | `feed`, newest first |
| `selectRoutes` | `{routes, deadline_ms, margin_ms}`: one route per demo workload plus the robot's `follow` task; each `{key, name, size, chosen, scheduler_pick, candidates, forcedBy}` (`forcedBy` = baseline policy name or null) |

Selectors that take arguments must be wrapped in `useCallback` before they are passed to
`useDash`. Otherwise the memo is rebuilt on every render.

## Adding a panel

1. Create `src/panels/<id>/index.tsx`. Read data only with `useDash(selector)`. Add a selector if
   one is missing. Use the theme (CSS variables `--q-*`, or `tokens` / `targetColor` for canvas
   colours); never hard-code a colour or size.
2. Add `<id>` to `src/panels/ids.ts` and to `src/panels/registry.ts` (title, component, default
   size).
3. Add it to `layouts/default.json`. `registry.test.ts` fails if the layout and the registry
   disagree.

Users can drag, resize, hide and restore panels. The layout is saved in `localStorage` under
`quanta.layout.v4` and can be exported and imported as JSON. A saved layout that predates a panel
gets that panel at its default size, below the rest; panels the user hid stay hidden.

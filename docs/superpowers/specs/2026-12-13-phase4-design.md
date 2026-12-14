# Phase 4 + dashboard design pass — design

Approved by the user 2026-12-13 ("yes go dark, run with it"). Order: dashboard redesign first,
then Phase 4. No mockup round; the user will refine the look later.

## Intent

1. Make the dashboard look clean, professional and modern, in a dark "fintech / tech" style,
   without touching the engine or the data contract (CLAUDE.md §10: redesign = theme + layout +
   panel markup).
2. Phase 4 (CLAUDE.md §12): measure QUANTA against the always-local and always-offload
   baselines under good and degraded links, and make the 60 s degradation demo one click.

## Approaches considered

- **Redesign:** (a) new theme + restyled panels on the existing registry/grid — chosen: the
  architecture was built for it; (b) a UI kit (shadcn/Tailwind) — rejected: new build tooling and
  dependencies for a 9-panel app; (c) fixed non-draggable layout — rejected: CLAUDE.md requires
  drag/resize/hide.
- **Baselines:** (a) engine forces the placement (`policy` command) — chosen: the robot library and
  its safety layer stay identical in all three runs, so only the decision differs; (b) a robot-side
  mode — rejected: would put baseline logic into safety-critical code.
- **Evaluation data:** (a) simulated robot logs every frame with ground truth — chosen: the sim
  knows the true ball position, so task quality is measurable; (b) engine-side logs — rejected:
  the engine cannot see what the robot applied or when.

## Dashboard (dark)

- Near-black navy background, hairline borders, faint grid; one electric-cyan accent; fixed target
  colours (CPU blue, GPU amber, robot violet); green/amber/red only for status. Tabular monospace
  for every number. System fonts (no new dependencies).
- Top bar: wordmark, relay/engine pill, GPU, robot mode pill, uptime, panels menu, layout actions.
- New `overview` panel: stat strip with sparklines — deadline misses %, latency p95, RTT p95,
  robot placement, GPU kernel busy, decision/processing time.
- New `events` panel: feed of mode changes, link faults, robot connects and errors, newest first.
- Placement: stacked bars send + queue + compute + return against the deadline − margin line.
- Robot: mode stepper Offload ⇄ Local ⇄ SafeStop with the current one lit.
- Charts: thin lines, soft area fills, live legend values on hover. Motion subtle; none under
  `prefers-reduced-motion`.
- Every number still comes from an engine event.

## Phase 4

- `policy` command (event protocol 3): `{"cmd":"policy","robot":"quanta"|"local"|"offload"}`.
  `local` = placement always robot; `offload` = always the best laptop target (CPU/GPU by the
  cost model), even when it misses the deadline. The robot's safety layer is unchanged in every
  policy (a cut link still sends any policy to Local via the watchdog). `robot_stats.policy`
  reports it.
- Robot library: `onApply(seq, from_engine, latency_ms)` observer (observation only, after the
  safety checks).
- Simulated robot `--csv <path>`: one row per frame — t, seq, mode, placement, answered,
  latency_ms (capture → command applied), from_engine, ball_visible, bearing_err_deg (true
  bearing of the ball from the robot heading).
- `bench/eval.py`: policies × conditions × runs (default 3), conditions: `good`; `wifi`
  (delay 2 ms + jitter 8 ms); `steps` (delay 0 → 50 → 150 → 300 → 0 ms, 6 s each); `cut`
  (8 s good, 4 s cut, 8 s good). Metrics: deadline miss % (frame without a command applied within
  `frame_deadline_ms` of capture counts as a miss), latency p50/p95/p99 over answered frames,
  mean |bearing error|, ball-visible %, reaction frames (QUANTA: fault change → placement change).
  Writes `bench/results/eval_summary.csv`, `eval_summary.md`, `eval_timeline.svg`.
- Dashboard `demo` panel: Run 60 s demo — 0 s clear faults, 15 s +150 ms delay, 30 s cut,
  40 s restore, 60 s done; progress bar; policy selector. Commands go through the CLI's validator.

## Non-goals

Real-hardware evaluation (needs the user's robot), light theme, fonts/branding assets, changing
any tunable (RTT recovery time stays a §13 idea), power measurement.

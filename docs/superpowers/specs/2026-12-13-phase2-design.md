# Phase 2 design: executors, online learning, hysteresis, GPU contention demo

Approved 2026-12-13.

## Intent

Move the engine from placing work by start-up benchmarks to adapting at run time, and show it:
a demo where a GPU hog appears and QUANTA visibly spills work to the CPU, then returns. This
feeds the dashboard's latency timeline (Dashboard track) and the Phase 4 evaluation.

## Goals

- CPU and GPU executors, each with a FIFO queue on its own worker thread, reporting queued work
  in ms so the scheduler can fill `T_queue,d`.
- Online learning after every task (EMA, `ema_alpha`).
- Hysteresis (`hysteresis_gain`, `hysteresis_frames`).
- GPU contention demo with an always-GPU baseline, CSV output and a timeline plot.
- Fix the Phase 1 fit error (≤15% median prediction error target, §6.6).

## Non-goals

- Network terms (`T_send`, `T_return` stay 0 until Phase 3), robot target.
- `gpu_load_cap` enforcement: needs NVML GPU-utilisation reading, which arrives with `hw_stats`
  in the Dashboard track.
- Dashboard / JSON events / protocol changes. Demo output is CSV.
- Task migration while running.

## Approaches considered (online update rule)

- **A. Scale both terms (chosen).** Keep, per (workload, target), an EMA of
  `measured / base_prediction`; predictions are `scale × (α + β·n)`. Simple, stable, models
  throttling/contention as a slowdown. Cannot fix a wrongly shaped fit, so the offline fit is
  fixed too.
- B. Recursive least squares with forgetting. Self-corrects α and β, but needs varied sizes,
  drifts on constant-size streams without a prior, more code, harder to show.

## Design

- **Offline fit:** least squares weighted by 1/median² (minimises relative error); α clamped ≥ 0
  (refit β through origin if α < 0). Formula `α + β·n` unchanged.
- **Online scale:** `scale ← (1−ema_alpha)·scale + ema_alpha·(measured/base)`, start 1.0, ratio
  clamped to [0.1, 10] so one outlier cannot wreck it. Updated by the executor on task finish.
  Thread-safe.
- **Executors:** one worker thread each. CPU executor runs OpenMP with `effective_omp_threads()`.
  Each task carries its predicted compute ms; `queued_ms()` = sum of predictions waiting +
  predicted remainder of the running task. Executors catch all exceptions and return a status
  in the task result (no exceptions across threads).
- **Scheduler:** `T_d = T_queue,d + scale·(α+β·n)`, pick earliest finish that meets
  deadline − margin, else Fallback (unchanged rule).
- **Hysteresis:** per workload stream. Stay on the current target unless a challenger wins by
  ≥ `hysteresis_gain` for `hysteresis_frames` consecutive decisions. Exception: if the current
  target is predicted to miss the deadline, switch immediately.
- **Demo:** `quanta-engine demo --seconds 30 --hog-start 10 --hog-end 20 --policy quanta|gpu`
  streams 30 fps frames of blur/voxel/matmul at sizes near their crossovers. GPU hog = a thread
  on its own CUDA stream launching short kernels (≤ 10 ms each, well under `max_kernel_ms`).
  Writes one CSV row per task to `bench/results/demo_<policy>.csv`. A plot script draws the
  placement/latency timeline. Report: deadline misses per policy, reaction frames after hog
  on/off, median prediction error, scheduler decision time (< 0.1 ms target).

## Left to the builder

Exact demo sizes, hog kernel shape, CSV columns (follow §6.4 style), file layout under
`engine/src/executors/`.

import type { DashState } from './store';
import type { Target } from './types';

const TARGETS: Target[] = ['cpu', 'gpu'];

export const selectWorkloads = (s: DashState): string[] =>
  s.placement?.workloads.map((w) => w.workload) ?? s.hello?.workloads.map((w) => w.name) ?? [];

export const selectDeadline = (s: DashState) => ({
  deadline_ms: s.hello?.config.frame_deadline_ms ?? null,
  margin_ms: s.hello?.config.safety_margin_ms ?? null,
});

/** Per target: queued work now and tasks/s finished over the last ~second. */
export function selectPipeline(s: DashState) {
  if (s.state && !s.state.running) return [];
  const last = s.taskStats.last();
  const recent = s.taskStats.toArray().slice(-Math.max(1, s.hello?.config.telemetry_hz ?? 15));
  const span_ms = recent.reduce((a, e) => a + e.window_ms, 0);
  return (last?.targets ?? []).map(({ target, queued_ms }) => {
    let n = 0;
    for (const e of recent) for (const g of e.groups) if (g.target === target) n += g.count;
    return { target, queued_ms, busy: queued_ms > 0, tasks_per_s: span_ms > 0 ? (n * 1000) / span_ms : 0 };
  });
}

export const selectPlacements = (s: DashState) => s.placement?.workloads ?? [];

/** Aligned arrays for one workload's latency chart: x in engine seconds, p50/p95 per target. */
export function selectLatencySeries(s: DashState, workload: string) {
  const ev = s.taskStats.toArray();
  const t = ev.map((e) => e.t_ms / 1000);
  const lines = TARGETS.map((target) => {
    const p50: (number | null)[] = [];
    const p95: (number | null)[] = [];
    for (const e of ev) {
      const g = e.groups.find((x) => x.workload === workload && x.target === target && x.count > 0);
      p50.push(g ? g.p50_ms : null);
      p95.push(g ? g.p95_ms : null);
    }
    return { target, p50, p95 };
  });
  const misses = ev.reduce(
    (a, e) => a + e.groups.filter((g) => g.workload === workload).reduce((b, g) => b + g.misses, 0), 0);
  return { t, lines, misses };
}

/**
 * Predicted compute curves scale·(α+β·n) per target on a log grid of n (1e3..1e7, plus the demo
 * size), and the latest measured p50 at the demo size.
 */
export function selectCurves(s: DashState, workload: string) {
  const demoSize = s.placement?.workloads.find((w) => w.workload === workload)?.size ?? null;
  const grid: number[] = [];
  for (let e = 3; e <= 7.0001; e += 0.25) grid.push(Math.round(10 ** e));
  if (demoSize && !grid.includes(demoSize)) grid.push(demoSize);
  grid.sort((a, b) => a - b);
  const last = s.taskStats.toArray().reverse();
  const lines = TARGETS.flatMap((target) => {
    const m = s.model?.entries.find((x) => x.workload === workload && x.target === target);
    if (!m) return [];
    const predicted = grid.map((n) => m.scale * (m.alpha_ms + m.beta_ms * n));
    const g = last
      .map((e) => e.groups.find((x) => x.workload === workload && x.target === target && x.count > 0))
      .find(Boolean);
    const measured = grid.map((n) => (n === demoSize && g ? g.p50_ms : null));
    return [{ target, predicted, measured, scale: m.scale }];
  });
  return { n: grid, demoSize, lines };
}

export function selectHw(s: DashState) {
  const h = s.hwHist.toArray();
  return {
    latest: s.hw,
    t: h.map((e) => e.t_ms / 1000),
    cpu: h.map((e) => (e.cpu_util === null ? null : e.cpu_util * 100)),
    gpu: h.map((e) => (e.gpu_util === null ? null : e.gpu_util * 100)),
    gpu_load_cap: s.hello?.config.gpu_load_cap ?? null,
  };
}

export const selectControls = (s: DashState) => ({
  conn: s.conn,
  engine: s.engine,
  exit: s.exit,
  hasGpu: s.hello?.has_gpu ?? false,
  gpuName: s.hello?.gpu_name ?? null,
  state: s.state,
  summary: s.summary,
  errors: s.errors,
});

export const selectHogBands = (s: DashState) => s.hogBands;

export const selectRobot = (s: DashState) => ({
  live: s.conn === 'open' && s.engine === 'running',
  port: s.hello?.robot_port ?? null,
  stats: s.robot,
  log: s.robotLog,
  deadline_ms: s.hello?.config.frame_deadline_ms ?? null,
  watchdog_ms: s.hello?.config.watchdog_ms ?? null,
});

/** Network panel: latest stats + aligned series (engine seconds) for RTT and offload latency. */
export function selectNet(s: DashState) {
  const h = s.netHist.toArray();
  return {
    live: s.conn === 'open' && s.engine === 'running' && (s.hello?.robot_port ?? 0) > 0,
    latest: s.net,
    t: h.map((e) => e.net.t_ms / 1000),
    p50: h.map((e) => e.net.rtt_p50_ms),
    p95: h.map((e) => e.net.rtt_p95_ms),
    offload: h.map((e) => e.offload_ms),
  };
}

/** Top bar: connection, engine, GPU, robot and engine uptime (from the latest event time). */
export const selectTopBar = (s: DashState) => ({
  conn: s.conn,
  engine: s.engine,
  gpuName: s.hello?.gpu_name ?? null,
  hasHello: !!s.hello,
  robot: s.robot?.connected ? { name: s.robot.name, mode: s.robot.mode } : null,
  robotPort: s.hello?.robot_port ?? 0,
  uptime_s: s.hw ? s.hw.t_ms / 1000 : null,
});

const OVERVIEW_TICKS = 150; // ~10 s at 15 Hz

/** Overview strip: headline numbers + sparkline series (oldest first). null = no data yet. */
export function selectOverview(s: DashState) {
  const ts = s.taskStats.toArray().slice(-OVERVIEW_TICKS);
  let tasks = 0, misses = 0;
  const missSpark: number[] = [];
  const p95Spark: number[] = [];
  for (const e of ts) {
    let n = 0, m = 0, p95 = 0;
    for (const g of e.groups) {
      n += g.count;
      m += g.misses;
      if (g.count > 0) p95 = Math.max(p95, g.p95_ms);
    }
    tasks += n;
    misses += m;
    if (n > 0) {
      missSpark.push((100 * m) / n);
      p95Spark.push(p95);
    }
  }
  const net = s.netHist.toArray().slice(-OVERVIEW_TICKS);
  const hw = s.hwHist.toArray().slice(-OVERVIEW_TICKS);
  const nums = (xs: (number | null | undefined)[]) => xs.filter((x): x is number => x != null);
  return {
    missPct: tasks > 0 ? (100 * misses) / tasks : null,
    tasks,
    missSpark,
    p95: p95Spark.length ? p95Spark[p95Spark.length - 1] : null,
    p95Spark,
    deadline_ms: s.hello?.config.frame_deadline_ms ?? null,
    rttP95: s.net?.rtt_p95_ms ?? null,
    rttSpark: nums(net.map((e) => e.net.rtt_p95_ms)),
    robot: s.robot?.connected ? s.robot : null,
    offloadSpark: nums(net.map((e) => e.offload_ms)),
    gpuBusy: s.hw?.gpu_util != null ? s.hw.gpu_util * 100 : null,
    gpuSpark: nums(hw.map((e) => (e.gpu_util == null ? null : e.gpu_util * 100))),
    gpu_load_cap: s.hello?.config.gpu_load_cap ?? null,
    cpuBusy: s.hw?.cpu_util != null ? s.hw.cpu_util * 100 : null,
  };
}

export const selectFeed = (s: DashState) => s.feed;

/** Placement route board: demo workloads plus the connected robot's task, newest decision each. */
export function selectRoutes(s: DashState) {
  const routes = (s.placement?.workloads ?? []).map((w) => ({
    key: w.workload, name: w.workload, size: w.size as number | null, chosen: w.chosen,
    scheduler_pick: w.scheduler_pick, candidates: w.candidates, forcedBy: null as string | null,
  }));
  const r = s.robot;
  if (r?.connected && r.decision && r.placement) {
    routes.unshift({
      key: 'robot', name: `follow on ${r.name ?? 'robot'}`, size: null, chosen: r.placement,
      scheduler_pick: r.decision.scheduler_pick, candidates: r.decision.candidates,
      forcedBy: r.policy === 'local' ? 'always robot' : r.policy === 'offload' ? 'always offload' : null,
    });
  }
  return {
    routes,
    deadline_ms: s.hello?.config.frame_deadline_ms ?? null,
    margin_ms: s.hello?.config.safety_margin_ms ?? null,
  };
}

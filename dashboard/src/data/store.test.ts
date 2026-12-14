import { describe, expect, it } from 'vitest';
import { Ring } from './ring';
import { apply, initialState } from './store';
import { selectLatencySeries, selectPlacements, selectHw, selectCurves, selectPipeline, selectRobot, selectNet, selectOverview } from './selectors';
import type { EngineEvent } from './types';

const hello: EngineEvent = {
  type: 'hello', t_ms: 0, protocol: 3, robot_port: 7879, commit: 'x', has_gpu: true, gpu_name: 'RTX',
  omp_threads: 14,
  config: { frame_deadline_ms: 100, safety_margin_ms: 10, telemetry_hz: 10, gpu_load_cap: 0.85 } as never,
  workloads: [{ name: 'blur', unit: 'pixels', size: null }],
};

const stats = (t: number, p95: number): EngineEvent => ({
  type: 'task_stats', t_ms: t, window_ms: 100,
  groups: [{ workload: 'blur', target: 'cpu', count: 3, misses: 0, fallbacks: 0, errors: 0, probes: 0,
    p50_ms: p95 / 2, p95_ms: p95, max_ms: p95, predicted_mean_ms: 1 }],
  targets: [{ target: 'cpu', queued_ms: 4 }, { target: 'gpu', queued_ms: 0 }],
});

describe('Ring', () => {
  it('ring buffer is bounded', () => {
    const r = new Ring<number>(900);
    for (let i = 0; i < 1000; i++) r.push(i);
    expect(r.length).toBe(900);
    const a = r.toArray();
    expect(a[0]).toBe(100);
    expect(a[899]).toBe(999);
  });
});

describe('apply', () => {
  it('hello sets config and history capacity', () => {
    const s = apply(initialState(), hello);
    expect(s.hello?.config.frame_deadline_ms).toBe(100);
    expect(s.engine).toBe('running');
    expect(s.taskStats.capacity).toBe(600); // 60 s x 10 Hz
  });

  it('task_stats appends history and feeds latency series', () => {
    let s = apply(initialState(), hello);
    s = apply(s, stats(100, 8));
    s = apply(s, stats(200, 12));
    expect(s.taskStats.length).toBe(2);
    const series = selectLatencySeries(s, 'blur');
    expect(series.t).toEqual([0.1, 0.2]);
    expect(series.lines.find((l) => l.target === 'cpu')?.p95).toEqual([8, 12]);
    expect(selectPipeline(s).find((p) => p.target === 'cpu')?.queued_ms).toBe(4);
    expect(selectPipeline(s).find((p) => p.target === 'cpu')?.tasks_per_s).toBeCloseTo(30);
    s = apply(s, { type: 'state', t_ms: 300, running: false, policy: null, hog: false, elapsed_s: 0 });
    expect(selectPipeline(s)).toEqual([]); // stopped: no stale queue numbers
  });

  it('every apply returns a new object (store change detection)', () => {
    const a = initialState();
    expect(apply(a, stats(1, 1))).not.toBe(a);
  });

  it('engine_exit marks the engine exited', () => {
    const s = apply(apply(initialState(), hello), { type: 'engine_exit', t_ms: null, code: 3, signal: null });
    expect(s.engine).toBe('exited');
    expect(s.exit?.code).toBe(3);
  });

  it('hog mode_changed builds bands; errors are kept, bounded', () => {
    let s = apply(initialState(), hello);
    s = apply(s, { type: 'mode_changed', t_ms: 1000, what: 'hog', on: true, reason: 'command' });
    s = apply(s, { type: 'mode_changed', t_ms: 3000, what: 'hog', on: false, reason: 'command' });
    s = apply(s, { type: 'mode_changed', t_ms: 4000, what: 'hog', on: true, reason: 'command' });
    expect(s.hogBands).toEqual([{ start_s: 1, end_s: 3 }, { start_s: 4, end_s: null }]);
    for (let i = 0; i < 30; i++) s = apply(s, { type: 'error', t_ms: i, message: `e${i}` });
    expect(s.errors.length).toBe(20);
    expect(s.errors.at(-1)?.message).toBe('e29');
  });

  it('placement, model and hw selectors read the latest events', () => {
    let s = apply(initialState(), hello);
    s = apply(s, {
      type: 'placement', t_ms: 5, deadline_ms: 100, margin_ms: 10,
      workloads: [{ workload: 'blur', size: 1000, scheduler_pick: 'gpu', chosen: 'cpu',
        candidates: [{ target: 'cpu', t_send_ms: 0, t_queue_ms: 0, t_compute_ms: 2, t_return_ms: 0, t_total_ms: 2, meets_deadline: true, overloaded: false }] }],
    });
    s = apply(s, { type: 'model', t_ms: 5, entries: [
      { workload: 'blur', target: 'cpu', alpha_ms: 1, beta_ms: 0.001, scale: 2 },
    ] });
    s = apply(s, { type: 'hw_stats', t_ms: 5, cpu_util: 0.5, gpu_util: null, gpu_temp_c: null,
      gpu_sm_clock_mhz: null, gpu_mem_used_mb: null, gpu_mem_total_mb: null, gpu_throttle: null });
    expect(selectPlacements(s)[0].chosen).toBe('cpu');
    const c = selectCurves(s, 'blur');
    expect(c.demoSize).toBe(1000);
    const cpu = c.lines.find((l) => l.target === 'cpu')!;
    const i = c.n.indexOf(1000);
    expect(i).toBeGreaterThanOrEqual(0);
    expect(cpu.predicted[i]).toBeCloseTo(2 * (1 + 0.001 * 1000));
    expect(selectHw(s).latest?.cpu_util).toBe(0.5);
  });
});

describe('robot link', () => {
  const robot = (t: number, mode: 'Offload' | 'Local' | 'SafeStop' | null): EngineEvent => ({
    type: 'robot_stats', t_ms: t, enabled: true, port: 7879, connected: mode !== null, policy: 'quanta',
    name: mode ? 'sim' : null, peer: mode ? '127.0.0.1' : null, mode, obstacle: mode ? false : null,
    robot_placement: mode ? 'cpu' : null, placement: mode ? 'cpu' : null, local_ms: 20,
    last_offload_ms: 0.5, frames: 10, probes: 2, sensors: 0, commands: 10, bad_frames: 0,
    frames_replaced: 0, refused: 0, decode_errors: 0, proc_ms_p50: 0.05, proc_ms_max: 0.1,
    decision: mode ? { deadline_ms: 100, scheduler_pick: 'cpu', candidates: [
      { target: 'robot', t_send_ms: 0, t_queue_ms: 0, t_compute_ms: 20, t_return_ms: 0, t_total_ms: 20, meets_deadline: true, overloaded: false },
      { target: 'cpu', t_send_ms: null, t_queue_ms: 0, t_compute_ms: 0.03, t_return_ms: null, t_total_ms: null, meets_deadline: false, overloaded: false },
    ] } : null,
  });
  const net = (t: number, p95: number | null): EngineEvent => ({
    type: 'net_stats', t_ms: t, connected: true, rtt_p50_ms: p95, rtt_p95_ms: p95, rtt_samples: 5,
    bandwidth_mb_s: 200, bandwidth_measured: true, pings: 5, pongs: 5, dropped_in: 0, dropped_out: 0,
    fault: { delay_ms: 0, jitter_ms: 0, drop: 0, cut: false },
  });

  it('robot_stats, net_stats and robot_log land in the store', () => {
    let s = apply(initialState(), hello);
    s = apply(s, robot(100, 'Offload'));
    s = apply(s, net(100, 0.3));
    s = apply(s, net(200, 150));
    s = apply(s, { type: 'robot_log', t_ms: 150, message: "robot 'sim' connected" });
    const r = selectRobot(s);
    expect(r.port).toBe(7879);
    expect(r.stats?.mode).toBe('Offload');
    expect(r.stats?.decision?.candidates[1].t_total_ms).toBeNull(); // unmeasured link -> null
    expect(r.log.at(-1)?.message).toContain('connected');
    const n = selectNet(s);
    expect(n.latest?.rtt_p95_ms).toBe(150);
    expect(n.t).toEqual([0.1, 0.2]);
    expect(n.p95).toEqual([0.3, 150]);
    expect(n.offload).toEqual([0.5, 0.5]);
  });

  it('robot log is bounded', () => {
    let s = apply(initialState(), hello);
    for (let i = 0; i < 100; i++) s = apply(s, { type: 'robot_log', t_ms: i, message: `m${i}` });
    expect(selectRobot(s).log.length).toBe(30);
    expect(selectRobot(s).log.at(-1)?.message).toBe('m99');
  });

  it('a robot disconnect clears the decision', () => {
    let s = apply(initialState(), hello);
    s = apply(s, robot(100, 'Offload'));
    s = apply(s, robot(200, null));
    expect(selectRobot(s).stats?.connected).toBe(false);
    expect(selectRobot(s).stats?.decision).toBeNull();
  });
});

describe('event feed + overview', () => {
  const robot = (t: number, mode: 'Offload' | 'Local' | 'SafeStop', placement: 'cpu' | 'robot'): EngineEvent => ({
    type: 'robot_stats', t_ms: t, enabled: true, port: 7879, connected: true, policy: 'quanta', name: 'sim', peer: 'x',
    mode, obstacle: false, robot_placement: placement, placement, local_ms: 20, last_offload_ms: 0.5,
    frames: 1, probes: 0, sensors: 0, commands: 1, bad_frames: 0, frames_replaced: 0, refused: 0,
    decode_errors: 0, proc_ms_p50: 0.05, proc_ms_max: 0.1, decision: null,
  });

  it('feed records robot mode and placement changes, faults and errors, newest last', () => {
    let s = apply(initialState(), hello);
    s = apply(s, robot(100, 'Offload', 'cpu'));
    s = apply(s, robot(200, 'Offload', 'cpu')); // no change: no entry
    s = apply(s, robot(300, 'Local', 'robot'));
    const net = (t: number, delay: number): EngineEvent => ({
      type: 'net_stats', t_ms: t, connected: true, rtt_p50_ms: 1, rtt_p95_ms: 1, rtt_samples: 5,
      bandwidth_mb_s: 100, bandwidth_measured: true, pings: 5, pongs: 5, dropped_in: 0, dropped_out: 0,
      fault: { delay_ms: delay, jitter_ms: 0, drop: 0, cut: false },
    });
    s = apply(s, net(320, 0));
    s = apply(s, net(350, 150));
    s = apply(s, net(360, 150)); // unchanged fault: no entry
    s = apply(s, { type: 'error', t_ms: 400, message: 'boom' });
    const texts = s.feed.map((f) => f.text);
    expect(texts.some((t) => t.includes('Offload → Local'))).toBe(true);
    expect(texts.some((t) => t.includes('robot'))).toBe(true);
    expect(s.feed.filter((f) => f.text.includes('Offload → Local')).length).toBe(1);
    expect(s.feed.at(-2)).toMatchObject({ kind: 'warn', text: 'Link fault: +150 ms delay' });
    expect(s.feed.filter((f) => f.text.startsWith('Link')).length).toBe(1);
    expect(s.feed.at(-1)).toMatchObject({ kind: 'bad', text: 'boom', t_ms: 400 });
  });

  it('feed is bounded', () => {
    let s = apply(initialState(), hello);
    for (let i = 0; i < 300; i++) s = apply(s, { type: 'error', t_ms: i, message: `e${i}` });
    expect(s.feed.length).toBe(100);
  });

  it('overview: miss rate over recent task_stats, latest p95, nulls when no data', () => {
    let s = apply(initialState(), hello);
    let o = selectOverview(s);
    expect(o.missPct).toBeNull();
    expect(o.rttP95).toBeNull();
    s = apply(s, stats(100, 8));
    s = apply(s, { ...(stats(200, 12) as object), groups: [{ workload: 'blur', target: 'cpu', count: 1, misses: 1,
      fallbacks: 0, errors: 0, probes: 0, p50_ms: 5, p95_ms: 12, max_ms: 12, predicted_mean_ms: 1 }] } as EngineEvent);
    o = selectOverview(s);
    expect(o.missPct).toBeCloseTo(25); // 1 miss of 4 tasks
    expect(o.p95).toBe(12);
    expect(o.p95Spark).toEqual([8, 12]);
  });
});

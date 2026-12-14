import { useMemo, useSyncExternalStore } from 'react';
import { Ring } from './ring';
import type {
  DemoSummaryEvent, EngineEvent, HelloEvent, HwStatsEvent, ModelEvent, NetStatsEvent,
  PlacementEvent, RobotStatsEvent, StateEvent, TaskStatsEvent,
} from './types';

const HISTORY_S = 60;
const MAX_ERRORS = 20;
const MAX_ROBOT_LOG = 30;
const MAX_FEED = 100;

export interface FeedItem { t_ms: number; kind: 'ok' | 'warn' | 'bad' | 'info'; text: string }

/** Everything the dashboard knows. Shape documented in dashboard/DATA.md. */
export interface DashState {
  conn: 'connecting' | 'open' | 'closed';
  engine: 'unknown' | 'running' | 'exited';
  exit?: { code: number | null; signal: string | null };
  hello?: HelloEvent;
  state?: StateEvent;
  placement?: PlacementEvent;
  model?: ModelEvent;
  hw?: HwStatsEvent;
  summary?: DemoSummaryEvent;
  errors: { t_ms: number | null; message: string }[];
  /** GPU hog intervals in engine seconds; end_s null = still on. */
  hogBands: { start_s: number; end_s: number | null }[];
  /** Last HISTORY_S seconds of events (rings are mutated in place; the state object is not). */
  taskStats: Ring<TaskStatsEvent>;
  hwHist: Ring<HwStatsEvent>;
  placementHist: Ring<PlacementEvent>;
  /** Robot link (protocol 2): latest stats, history for the network chart, connection log. */
  robot?: RobotStatsEvent;
  net?: NetStatsEvent;
  netHist: Ring<{ net: NetStatsEvent; offload_ms: number | null }>;
  robotLog: { t_ms: number; message: string }[];
  /** Event feed (newest last): robot mode/placement changes, link faults, connects, errors. */
  feed: FeedItem[];
}

const rings = (hz: number) => {
  const cap = Math.max(1, Math.round(HISTORY_S * hz));
  return {
    taskStats: new Ring<TaskStatsEvent>(cap),
    hwHist: new Ring<HwStatsEvent>(cap),
    placementHist: new Ring<PlacementEvent>(cap),
    netHist: new Ring<{ net: NetStatsEvent; offload_ms: number | null }>(cap),
  };
};

export function initialState(): DashState {
  return { conn: 'connecting', engine: 'unknown', errors: [], hogBands: [], robotLog: [], feed: [], ...rings(15) };
}

const MODE_KIND = { Offload: 'ok', Local: 'warn', SafeStop: 'bad' } as const;

export function describeFault(f: NetStatsEvent['fault']): string | null {
  if (f.cut) return 'link cut';
  const parts: string[] = [];
  if (f.delay_ms > 0) parts.push(`+${f.delay_ms} ms delay`);
  if (f.jitter_ms > 0) parts.push(`± ${f.jitter_ms} ms jitter`);
  if (f.drop > 0) parts.push(`${Math.round(f.drop * 100)}% loss`);
  return parts.length ? parts.join(', ') : null;
}

/** What changed, in words, for the event feed (null = nothing worth a line). */
function feedItem(prev: DashState, ev: EngineEvent): FeedItem | FeedItem[] | null {
  const t = ev.t_ms ?? prev.hw?.t_ms ?? 0;
  switch (ev.type) {
    case 'hello':
      return { t_ms: t, kind: 'info', text: `Engine started${ev.has_gpu ? ` on ${ev.gpu_name}` : ' (CPU only)'}` };
    case 'engine_exit':
      return { t_ms: t, kind: 'bad', text: `Engine exited (code ${ev.code ?? '–'})` };
    case 'error':
      return { t_ms: t, kind: 'bad', text: ev.message };
    case 'robot_log':
      return { t_ms: t, kind: /refused|disconnected|BYE|follow/.test(ev.message) ? 'warn' : 'info', text: ev.message };
    case 'mode_changed':
      if (ev.what === 'demo') return { t_ms: t, kind: 'info', text: ev.on ? 'Demo started' : `Demo stopped (${ev.reason})` };
      if (ev.what === 'hog') return { t_ms: t, kind: ev.on ? 'warn' : 'info', text: ev.on ? 'GPU hog on' : 'GPU hog off' };
      if (ev.what === 'policy') {
        const names = { quanta: 'QUANTA', local: 'always on the robot', offload: 'always offload' } as Record<string, string>;
        return { t_ms: t, kind: ev.on ? 'warn' : 'info', text: `Robot placement: ${names[ev.reason] ?? ev.reason}` };
      }
      return null; // net: described from net_stats, which carries the values
    case 'net_stats': {
      const before = prev.net ? describeFault(prev.net.fault) : null;
      const now = describeFault(ev.fault);
      if (before === now) return null;
      return now ? { t_ms: t, kind: 'warn', text: `Link fault: ${now}` } : { t_ms: t, kind: 'ok', text: 'Link faults cleared' };
    }
    case 'robot_stats': {
      const p = prev.robot;
      if (!p?.connected || !ev.connected) return null;
      const out: FeedItem[] = [];
      if (ev.mode && p.mode !== ev.mode) out.push({ t_ms: t, kind: MODE_KIND[ev.mode], text: `Robot mode ${p.mode} → ${ev.mode}` });
      if (ev.placement && p.placement !== ev.placement) out.push({ t_ms: t, kind: 'info', text: `Robot task moved to ${ev.placement}` });
      return out;
    }
    default:
      return null;
  }
}

/** Folds one event into the state. Returns a new top-level object every time. */
export function apply(prev: DashState, ev: EngineEvent): DashState {
  const s: DashState = { ...prev };
  const item = feedItem(prev, ev);
  const items = item === null ? [] : Array.isArray(item) ? item : [item];
  if (items.length) s.feed = [...prev.feed, ...items].slice(-MAX_FEED);
  switch (ev.type) {
    case 'hello': {
      s.hello = ev;
      s.engine = 'running';
      s.exit = undefined;
      const r = rings(ev.config.telemetry_hz || 15);
      if (r.taskStats.capacity !== s.taskStats.capacity) Object.assign(s, r);
      break;
    }
    case 'state':
      s.state = ev;
      break;
    case 'hw_stats':
      s.hw = ev;
      s.hwHist.push(ev);
      break;
    case 'placement':
      s.placement = ev;
      s.placementHist.push(ev);
      break;
    case 'task_stats':
      s.taskStats.push(ev);
      break;
    case 'model':
      s.model = ev;
      break;
    case 'mode_changed':
      if (ev.what === 'hog') {
        const bands = s.hogBands.slice(-50);
        const open = bands.at(-1);
        if (ev.on && !(open && open.end_s === null)) bands.push({ start_s: ev.t_ms / 1000, end_s: null });
        if (!ev.on && open && open.end_s === null) bands[bands.length - 1] = { ...open, end_s: ev.t_ms / 1000 };
        s.hogBands = bands;
      }
      break;
    case 'demo_summary':
      s.summary = ev;
      break;
    case 'robot_stats':
      s.robot = ev;
      break;
    case 'net_stats':
      s.net = ev;
      s.netHist.push({ net: ev, offload_ms: s.robot?.connected ? s.robot.last_offload_ms : null });
      break;
    case 'robot_log':
      s.robotLog = [...s.robotLog, { t_ms: ev.t_ms, message: ev.message }].slice(-MAX_ROBOT_LOG);
      break;
    case 'error':
      s.errors = [...s.errors, { t_ms: ev.t_ms, message: ev.message }].slice(-MAX_ERRORS);
      break;
    case 'engine_exit':
      s.engine = 'exited';
      s.exit = { code: ev.code, signal: ev.signal };
      break;
  }
  return s;
}

// --- the one store instance ---
let current = initialState();
const listeners = new Set<() => void>();

export function dispatch(ev: EngineEvent): void {
  current = apply(current, ev);
  for (const l of listeners) l();
}
export function setConn(conn: DashState['conn']): void {
  current = { ...current, conn };
  for (const l of listeners) l();
}
const subscribe = (l: () => void) => {
  listeners.add(l);
  return () => listeners.delete(l);
};

/** Read store data in a panel: `const x = useDash(selectFoo)`. */
export function useDash<T>(selector: (s: DashState) => T): T {
  const s = useSyncExternalStore(subscribe, () => current);
  return useMemo(() => selector(s), [s, selector]);
}

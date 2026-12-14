import { selectRoutes } from '../../data/selectors';
import { useDash } from '../../data/store';
import type { Candidate } from '../../data/types';
import { alpha, targetColor, tokens } from '../../theme/tokens';

// Cost-model terms, drawn left to right in the order they happen.
const TERMS = [
  { key: 't_send_ms', label: 'send', a: 0.35 },
  { key: 't_queue_ms', label: 'queue', a: 0.6 },
  { key: 't_compute_ms', label: 'compute', a: 1 },
  { key: 't_return_ms', label: 'return', a: 0.35 },
] as const;

const fmt = (v: number | null) => (v == null ? '∞' : v < 10 ? `${v.toFixed(2)} ms` : `${v.toFixed(1)} ms`);

function Bar({ c, max, limit, chosen }: { c: Candidate; max: number; limit: number | null; chosen: boolean }) {
  const color = targetColor(c.target);
  const title = TERMS.map((t) => `${t.label} ${fmt(c[t.key])}`).join(' + ');
  return (
    <div className={`q-bar-row${chosen ? ' is-chosen' : ''}`} title={title}>
      <span className="q-bar-label" style={chosen ? { color } : undefined}>{c.target}</span>
      <span className="q-bar-track">
        {c.t_total_ms == null ? (
          <span className="q-bar" style={{ width: '100%', background: alpha(color, 0.12) }} />
        ) : (
          TERMS.map((t) => (
            <span key={t.key} className="q-bar" style={{ width: `${(100 * (c[t.key] ?? 0)) / max}%`, background: alpha(color, chosen ? t.a : t.a * 0.5) }} />
          ))
        )}
        {limit !== null && <span className="q-bar-limit" style={{ left: `${Math.min(100, (100 * limit) / max)}%` }} />}
      </span>
      <span className={`q-bar-value${c.meets_deadline ? '' : ' q-bad'}`}>{fmt(c.t_total_ms)}</span>
    </div>
  );
}

/** Where each task runs and why: predicted T_d = send + queue + compute + return per target. */
export function PlacementPanel() {
  const { routes, deadline_ms, margin_ms } = useDash(selectRoutes);
  if (!routes.length) {
    return <div className="q-empty"><b>No decisions yet</b>Start a demo or connect a robot to see where each task runs.</div>;
  }
  const limit = deadline_ms !== null && margin_ms !== null ? deadline_ms - margin_ms : null;
  return (
    <div className="q-stack">
      {routes.map((r) => {
        const totals = r.candidates.map((c) => c.t_total_ms ?? 0);
        const max = Math.max(limit ?? 0, ...totals) * 1.05 || 1;
        return (
          <div key={r.key} className="q-route">
            <div className="q-route-head">
              <b>{r.name}</b>
              {r.size != null && <span className="q-muted q-mono">n = {r.size.toLocaleString()}</span>}
              <span className="q-spacer" />
              <span className="q-target" style={{ color: targetColor(r.chosen) }}>{r.chosen}</span>
            </div>
            {r.candidates.map((c) => <Bar key={c.target} c={c} max={max} limit={limit} chosen={c.target === r.chosen} />)}
            {r.forcedBy && <span className="q-muted q-warn">Baseline policy “{r.forcedBy}” sets the placement; the cost model prefers {r.scheduler_pick}.</span>}
            {!r.forcedBy && r.scheduler_pick !== r.chosen && (
              <span className="q-muted">Scheduler prefers {r.scheduler_pick}; hysteresis holds {r.chosen} until it wins 5 frames in a row.</span>
            )}
            {r.candidates.some((c) => c.overloaded) && (
              <span className="q-muted q-warn">Overloaded: {r.candidates.filter((c) => c.overloaded).map((c) => c.target).join(', ')}</span>
            )}
          </div>
        );
      })}
      <div className="q-legend">
        {TERMS.map((t) => <span key={t.key}><i style={{ background: alpha(tokens.text, t.a * 0.8) }} />{t.label}</span>)}
        {limit !== null && <span><i style={{ background: tokens.bad, width: 2 }} />deadline − margin ({limit} ms)</span>}
      </div>
    </div>
  );
}

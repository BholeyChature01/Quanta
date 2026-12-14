import { useState } from 'react';
import { selectControls } from '../../data/selectors';
import { send } from '../../data/socket';
import { useDash } from '../../data/store';

const fmt = (v: number, d = 1) => v.toFixed(d);

/** Laptop-only GPU contention demo (Phase 2): start/stop, policy, GPU hog. */
export function ControlsPanel() {
  const c = useDash(selectControls);
  const [policy, setPolicy] = useState<'quanta' | 'gpu'>('quanta');
  const running = c.state?.running ?? false;
  const live = c.conn === 'open' && c.engine === 'running';
  return (
    <div className="q-stack">
      <div className="q-row">
        <div className="q-seg" role="group" aria-label="Scheduling policy">
          <button aria-pressed={policy === 'quanta'} disabled={running} onClick={() => setPolicy('quanta')}>QUANTA</button>
          <button aria-pressed={policy === 'gpu'} disabled={running || !c.hasGpu} onClick={() => setPolicy('gpu')}>Always GPU</button>
        </div>
        {running ? (
          <button className="q-btn-danger" onClick={() => send({ cmd: 'stop' })} disabled={!live}>Stop demo</button>
        ) : (
          <button className="q-btn-primary" onClick={() => send({ cmd: 'start', policy })} disabled={!live}>Start demo</button>
        )}
      </div>
      <label className="q-row">
        <input type="checkbox" checked={c.state?.hog ?? false} disabled={!live || !running || !c.hasGpu}
          onChange={(e) => send({ cmd: 'hog', on: e.target.checked })} />
        GPU hog (contention)
      </label>
      <div className="q-muted">
        {running ? `Running ${c.state?.policy}, ${fmt(c.state?.elapsed_s ?? 0)} s${c.state?.hog ? ', hog on' : ''}` : 'Three workloads at 30 fps on the laptop.'}
      </div>
      {c.summary && (
        <div className="q-kv">
          <span>Last demo</span><span>{c.summary.policy}</span>
          <span>Deadline misses</span><span className={c.summary.misses ? 'q-bad' : 'q-ok'}>{c.summary.misses} of {c.summary.tasks.toLocaleString()} ({fmt((100 * c.summary.misses) / Math.max(1, c.summary.tasks), 2)}%)</span>
          <span>Latency p50 / p95 / p99</span><span>{fmt(c.summary.latency_p50_ms)} / {fmt(c.summary.latency_p95_ms)} / {fmt(c.summary.latency_p99_ms)} ms</span>
          <span>Decision p50 / p99</span><span>{fmt(c.summary.decision_us_p50)} / {fmt(c.summary.decision_us_p99)} µs</span>
        </div>
      )}
    </div>
  );
}

import { useCallback, useState } from 'react';
import type uPlot from 'uplot';
import { UPlotChart } from '../../charts/UPlotChart';
import { selectNet } from '../../data/selectors';
import { send } from '../../data/socket';
import { useDash } from '../../data/store';
import { axis, filled, line } from '../../charts/axes';
import { describeFault } from '../../data/store';
import { tokens } from '../../theme/tokens';

const ms = (v: number | null | undefined, d = 2) => (v == null ? '–' : `${v.toFixed(d)} ms`);

/** Robot link: RTT (percentile used by the cost model), bandwidth, and the fault injector. */
export function NetworkPanel() {
  const n = useDash(selectNet);
  const l = n.latest;
  const [delay, setDelay] = useState(100);
  const [jitter, setJitter] = useState(0);
  const [drop, setDrop] = useState(0);
  const opts = useCallback(
    (width: number, height: number): uPlot.Options => ({
      width, height, legend: { show: true },
      scales: { x: { time: false } },
      axes: [axis(), axis('ms', 44)],
      series: [{ label: 't (s)' }, line('RTT p50', tokens.textMuted), filled('RTT p95', tokens.textMuted),
        line('Offload latency', tokens.targetRobot, { width: 1.6 })],
    }),
    [],
  );
  if (!n.live && !l) return <div className="q-empty"><b>Robot link off</b>Start the engine with a robot port to see the link.</div>;
  const f = l?.fault;
  const faulty = !!f && (f.cut || f.delay_ms > 0 || f.jitter_ms > 0 || f.drop > 0);
  const num = (v: string) => Math.max(0, Number(v) || 0);
  return (
    <div className="q-stack q-fill">
      <div className="q-kv">
        <span>RTT p50 / p95</span><span>{ms(l?.rtt_p50_ms)} / {ms(l?.rtt_p95_ms)}</span>
        <span>Bandwidth</span><span>{l?.bandwidth_mb_s == null ? '–' : `${l.bandwidth_mb_s.toFixed(1)} MB/s`}{l && !l.bandwidth_measured && ' (assumed)'}</span>
        <span>Pings answered</span><span>{l ? `${l.pongs.toLocaleString()} of ${l.pings.toLocaleString()}` : '–'}</span>
        <span>Dropped in / out</span><span>{l ? `${l.dropped_in} / ${l.dropped_out}` : '–'}</span>
      </div>
      <div className="q-row">
        <label>delay <input type="number" min={0} max={60000} value={delay} onChange={(e) => setDelay(num(e.target.value))} style={{ width: 64 }} /> ms</label>
        <label>jitter <input type="number" min={0} max={60000} value={jitter} onChange={(e) => setJitter(num(e.target.value))} style={{ width: 56 }} /> ms</label>
        <label>drop <input type="number" min={0} max={100} value={drop} onChange={(e) => setDrop(Math.min(100, num(e.target.value)))} style={{ width: 48 }} /> %</label>
      </div>
      <div className="q-row">
        <button className="q-btn-primary" disabled={!n.live} onClick={() => send({ cmd: 'net', delay_ms: delay, jitter_ms: jitter, drop: drop / 100 })}>Apply fault</button>
        <button className={f?.cut ? '' : 'q-btn-danger'} disabled={!n.live} onClick={() => send({ cmd: 'net', cut: !(f?.cut ?? false) })}>{f?.cut ? 'Restore link' : 'Cut link'}</button>
        <button className="q-btn-ghost" disabled={!n.live || !faulty} onClick={() => send({ cmd: 'net' })}>Clear</button>
      </div>
      {faulty && f && <div className="q-pill q-pill-warn">Injected: {describeFault(f)}</div>}
      <UPlotChart configKey="net" options={opts} data={[n.t, n.p50, n.p95, n.offload]} />
    </div>
  );
}

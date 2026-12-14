import { useCallback, useState } from 'react';
import type uPlot from 'uplot';
import { UPlotChart } from '../../charts/UPlotChart';
import { selectCurves, selectWorkloads } from '../../data/selectors';
import { useDash, type DashState } from '../../data/store';
import { axis, line } from '../../charts/axes';
import { targetColor } from '../../theme/tokens';

/** Predicted compute time vs input size per target (live scale·(α+β·n)) + measured p50. */
export function CrossoverPanel() {
  const workloads = useDash(selectWorkloads);
  const [picked, setPicked] = useState<string | null>(null);
  const workload = picked ?? workloads[0] ?? '';
  const sel = useCallback((s: DashState) => selectCurves(s, workload), [workload]);
  const c = useDash(sel);
  const targets = c.lines.map((l) => l.target);
  const opts = useCallback(
    (width: number, height: number): uPlot.Options => ({
      width, height, legend: { show: false },
      scales: { x: { time: false, distr: 3 }, y: { distr: 3 } },
      axes: [axis('input size n'), axis('ms', 48)],
      series: [
        {},
        ...targets.flatMap((t) => [
          line(`${t} predicted`, targetColor(t), { width: 1.8 }),
          { label: `${t} measured p50`, stroke: targetColor(t), paths: () => null, points: { show: true, size: 9, fill: targetColor(t) } },
        ]),
      ],
    }),
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [targets.join()],
  );
  if (!workloads.length) return <div className="q-empty"><b>Waiting for the engine</b></div>;
  const data: uPlot.AlignedData = [c.n, ...c.lines.flatMap((l) => [l.predicted, l.measured])];
  return (
    <div className="q-stack q-fill">
      <div className="q-row">
        <select value={workload} onChange={(e) => setPicked(e.target.value)}>
          {workloads.map((w) => <option key={w}>{w}</option>)}
        </select>
        {c.lines.map((l) => (
          <span key={l.target} className="q-target" style={{ color: targetColor(l.target) }}>{l.target} <span className="q-muted q-mono">scale {l.scale.toFixed(2)}</span></span>
        ))}
      </div>
      {c.lines.length === 0 ? (
        <div className="q-empty"><b>No cost model yet</b>Curves appear once a demo runs.</div>
      ) : (
        <UPlotChart configKey={`${workload}|${targets.join()}`} options={opts} data={data} />
      )}
      <div className="q-muted">Lines: predicted compute scale·(α + β·n), log–log. Dots: measured p50 at the demo size{c.demoSize ? ` (n = ${c.demoSize.toLocaleString()})` : ''}.</div>
    </div>
  );
}

import { useCallback } from 'react';
import type uPlot from 'uplot';
import { UPlotChart } from '../../charts/UPlotChart';
import { selectDeadline, selectHogBands, selectLatencySeries, selectWorkloads } from '../../data/selectors';
import { useDash, type DashState } from '../../data/store';
import { axis, filled, line } from '../../charts/axes';
import { targetColor, tokens } from '../../theme/tokens';

// Latest hog bands for the charts' draw hook (charts are not re-created when bands change).
const hogBands: { current: DashState['hogBands'] } = { current: [] };

const drawBands = (u: uPlot) => {
  const { ctx, bbox } = u;
  ctx.save();
  ctx.fillStyle = tokens.hogBand;
  for (const b of hogBands.current) {
    const x0 = u.valToPos(b.start_s, 'x', true);
    const x1 = u.valToPos(b.end_s ?? u.scales.x.max ?? b.start_s, 'x', true);
    const l = Math.max(bbox.left, x0);
    const r = Math.min(bbox.left + bbox.width, x1);
    if (r > l) ctx.fillRect(l, bbox.top, r - l, bbox.height);
  }
  ctx.restore();
};

function WorkloadChart({ workload }: { workload: string }) {
  const sel = useCallback((s: DashState) => selectLatencySeries(s, workload), [workload]);
  const series = useDash(sel);
  const { deadline_ms } = useDash(selectDeadline);
  const targets = series.lines.map((l) => l.target);
  const opts = useCallback(
    (width: number, height: number): uPlot.Options => ({
      width, height, legend: { show: false },
      scales: { x: { time: false }, y: { range: (_u, _min, max) => [0, Math.max(max ?? 0, deadline_ms ?? 0) * 1.05] } },
      axes: [axis(), axis('ms', 44)],
      series: [
        {},
        ...targets.flatMap((t) => [
          filled(`${t} p95`, targetColor(t)),
          line(`${t} p50`, targetColor(t), { dash: [3, 3] }),
        ]),
        line('deadline', tokens.bad, { dash: [6, 4] }),
      ],
      hooks: { drawClear: [drawBands] },
    }),
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [targets.join(), deadline_ms],
  );
  const data: uPlot.AlignedData = [
    series.t,
    ...series.lines.flatMap((l) => [l.p95, l.p50]),
    series.t.map(() => deadline_ms),
  ];
  return (
    <div className="q-latency-row">
      <div className="q-row">
        <b>{workload}</b>
        {targets.map((t) => <span key={t} className="q-target" style={{ color: targetColor(t) }}>{t}</span>)}
        {series.misses > 0 && <span className="q-flag q-bad">{series.misses} misses (last 60 s)</span>}
      </div>
      <UPlotChart configKey={`${workload}|${targets.join()}|${deadline_ms}`} options={opts} data={data} />
    </div>
  );
}

export function LatencyPanel() {
  const workloads = useDash(selectWorkloads);
  hogBands.current = useDash(selectHogBands);
  if (!workloads.length) return <div className="q-empty"><b>Waiting for the engine</b></div>;
  return (
    <div className="q-stack q-fill">
      <div className="q-muted">Submit → finish. Filled line p95, dashed p50, red dashed deadline, shaded band GPU hog on.</div>
      {workloads.map((w) => <WorkloadChart key={w} workload={w} />)}
    </div>
  );
}

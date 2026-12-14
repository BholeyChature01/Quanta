import { Spark } from '../../charts/Spark';
import { selectOverview } from '../../data/selectors';
import { useDash } from '../../data/store';
import { tokens } from '../../theme/tokens';

const num = (v: number | null, d: number, unit = '') => (v == null ? '–' : `${v.toFixed(d)}${unit}`);
const WHERE: Record<string, string> = { cpu: 'laptop CPU', gpu: 'laptop GPU', robot: 'robot' };

function Stat({ label, value, sub, tone, children }: {
  label: string; value: string; sub?: string; tone?: 'ok' | 'warn' | 'bad'; children?: React.ReactNode;
}) {
  return (
    <div className="q-stat">
      <span className="q-stat-label">{label}</span>
      <span className={`q-big${tone ? ` q-${tone}` : ''}`}>{value}</span>
      {sub && <span className="q-stat-sub">{sub}</span>}
      {children}
    </div>
  );
}

/** Headline numbers across demo, robot link and hardware, last ~10 s. */
export function OverviewPanel() {
  const o = useDash(selectOverview);
  const missTone = o.missPct == null ? undefined : o.missPct < 1 ? 'ok' : o.missPct < 5 ? 'warn' : 'bad';
  const p95Tone = o.p95 == null || o.deadline_ms == null ? undefined : o.p95 <= o.deadline_ms ? undefined : 'bad';
  const r = o.robot;
  return (
    <div className="q-stats">
      <Stat label="Deadline misses" value={num(o.missPct, 2, '%')} tone={missTone}
        sub={o.tasks ? `${o.tasks.toLocaleString()} demo tasks, last 10 s` : 'Start a demo to measure'}>
        <Spark values={o.missSpark} color={tokens.textFaint} max={5} />
      </Stat>
      <Stat label="Task latency p95" value={num(o.p95, 1, ' ms')} tone={p95Tone}
        sub={o.deadline_ms != null ? `deadline ${o.deadline_ms} ms` : 'Start a demo to measure'}>
        <Spark values={o.p95Spark} color={tokens.textFaint} />
      </Stat>
      <Stat label="Robot task runs on" value={r ? (r.placement ? WHERE[r.placement] ?? r.placement : '–') : 'No robot'}
        sub={r ? `${r.mode ?? '–'} mode, ${num(r.last_offload_ms, 1, ' ms')} via the laptop` : 'Try npx quanta-robotics robot --sim'}>
        <Spark values={o.offloadSpark} color={tokens.textFaint} />
      </Stat>
      <Stat label="Link round trip p95" value={num(o.rttP95, 2, ' ms')} sub="robot to laptop and back">
        <Spark values={o.rttSpark} color={tokens.textFaint} />
      </Stat>
      <Stat label="GPU kernel busy" value={num(o.gpuBusy, 0, '%')}
        tone={o.gpuBusy != null && o.gpu_load_cap != null && o.gpuBusy > o.gpu_load_cap * 100 ? 'warn' : undefined}
        sub={o.cpuBusy != null ? `laptop CPU ${o.cpuBusy.toFixed(0)}% busy` : undefined}>
        <Spark values={o.gpuSpark} color={tokens.textFaint} max={100} />
      </Stat>
    </div>
  );
}

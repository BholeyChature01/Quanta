import { selectPipeline } from '../../data/selectors';
import { useDash } from '../../data/store';
import { targetColor } from '../../theme/tokens';

/** Work queued on each laptop target and its throughput. */
export function PipelinePanel() {
  const rows = useDash(selectPipeline);
  if (!rows.length) return <div className="q-empty"><b>Idle</b>Queues show while a demo runs.</div>;
  return (
    <table className="q-table">
      <thead><tr><th>Target</th><th>Queued</th><th>Tasks/s</th></tr></thead>
      <tbody>
        {rows.map((r) => (
          <tr key={r.target}>
            <td><span className="q-target" style={{ color: targetColor(r.target) }}>{r.target}</span></td>
            <td className="q-mono">{r.queued_ms.toFixed(1)} ms</td>
            <td className="q-mono">{r.tasks_per_s.toFixed(0)}</td>
          </tr>
        ))}
      </tbody>
    </table>
  );
}

import { Fragment } from 'react';
import { selectRobot } from '../../data/selectors';
import { useDash } from '../../data/store';
import type { RobotMode } from '../../data/types';
import { targetColor } from '../../theme/tokens';

const ms = (v: number | null | undefined, d = 1) => (v == null ? '–' : `${v.toFixed(d)} ms`);
const STEPS: { mode: RobotMode; tone: string; hint: string }[] = [
  { mode: 'Offload', tone: 'is-ok', hint: 'laptop computes' },
  { mode: 'Local', tone: 'is-warn', hint: 'onboard model' },
  { mode: 'SafeStop', tone: 'is-bad', hint: 'motors off' },
];

/** The robot's own safety-layer mode (Offload ⇄ Local ⇄ SafeStop) and its link numbers. */
export function RobotPanel() {
  const r = useDash(selectRobot);
  const s = r.stats;
  if (!r.port) return <div className="q-empty"><b>Robot link off</b>The engine was started with --robot-port 0.</div>;
  if (!s?.connected) {
    return (
      <div className="q-stack">
        <div className="q-empty">
          <b>No robot connected</b>
          <span>Robots connect to <span className="q-code">ws://&lt;this laptop&gt;:{r.port}/</span>; the CLI prints the address.</span>
          <span>No hardware? Run <span className="q-code">npx quanta-robotics robot --sim</span>.</span>
        </div>
        {s && s.refused > 0 && <div className="q-warn">{s.refused} connection(s) refused: a second robot or a wrong token.</div>}
        <Log log={r.log} />
      </div>
    );
  }
  return (
    <div className="q-stack">
      <div className="q-row">
        <span className="q-dot q-dot-ok" /><b>{s.name}</b><span className="q-muted">{s.peer}</span>
        {s.obstacle && <span className="q-pill q-pill-bad">Obstacle</span>}
      </div>
      <div className="q-stepper" role="list" aria-label="Robot mode">
        {STEPS.map((st, i) => (
          <Fragment key={st.mode}>
            {i > 0 && <span className="q-step-link" aria-hidden>⇄</span>}
            <div role="listitem" aria-current={s.mode === st.mode} className={`q-step${s.mode === st.mode ? ` ${st.tone}` : ''}`} title={st.hint}>
              {st.mode}
            </div>
          </Fragment>
        ))}
      </div>
      <div className="q-kv">
        <span>Engine placement</span><span className="q-target" style={{ color: targetColor(s.placement ?? '') }}>{s.placement ?? '–'}</span>
        <span>Robot follows</span><span className="q-target" style={{ color: targetColor(s.robot_placement ?? '') }}>{s.robot_placement ?? '–'}</span>
        <span>Offload latency</span><span>{ms(s.last_offload_ms)}</span>
        <span>Onboard compute</span><span>{ms(s.local_ms)}</span>
        <span>Laptop time per frame, p50 / max</span><span>{ms(s.proc_ms_p50, 2)} / {ms(s.proc_ms_max, 2)}</span>
        <span>Frames / probes / commands</span><span>{s.frames.toLocaleString()} / {s.probes} / {s.commands.toLocaleString()}</span>
        {(s.bad_frames > 0 || s.decode_errors > 0) && (<><span>Bad frames / decode errors</span><span className="q-warn">{s.bad_frames} / {s.decode_errors}</span></>)}
      </div>
      <div className="q-muted">The robot's safety layer sets its mode (watchdog {r.watchdog_ms ?? '–'} ms). The laptop only advises where to compute.</div>
      <Log log={r.log} />
    </div>
  );
}

function Log({ log }: { log: { t_ms: number; message: string }[] }) {
  if (!log.length) return null;
  return (
    <div className="q-muted">
      {log.slice(-3).map((l, i) => <div key={i}><span className="q-mono q-faint">{(l.t_ms / 1000).toFixed(1)} s</span> {l.message}</div>)}
    </div>
  );
}

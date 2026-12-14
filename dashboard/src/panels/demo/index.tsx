import { useEffect, useRef, useState } from 'react';
import { send } from '../../data/socket';
import { useDash } from '../../data/store';
import type { RobotPolicy } from '../../data/types';
import { DEMO_SECONDS, DEMO_STEPS, dueCount } from './script';

const POLICIES: { id: RobotPolicy; label: string }[] = [
  { id: 'quanta', label: 'QUANTA' },
  { id: 'local', label: 'Always robot' },
  { id: 'offload', label: 'Always offload' },
];

/** 60 s robot demo: who places the robot's task, and a scripted run of link faults. */
export function DemoPanel() {
  const conn = useDash((s) => s.conn);
  const robot = useDash((s) => (s.robot?.enabled ? s.robot : null));
  const [start, setStart] = useState<number | null>(null);
  const [elapsed, setElapsed] = useState(0);
  const [note, setNote] = useState<string | null>(null);
  const fired = useRef(0);

  useEffect(() => {
    if (start === null) return;
    if (conn !== 'open') {  // commands would be lost: stop rather than run half a script
      setStart(null);
      setNote('Stopped: the relay went offline. Clear the link faults in Network once it is back.');
      return;
    }
    const tick = () => {
      const e = (performance.now() - start) / 1000;
      setElapsed(e);
      const due = dueCount(e);
      for (; fired.current < due; ++fired.current) {
        const c = DEMO_STEPS[fired.current].cmd;
        if (c) send(c);
      }
      if (e >= DEMO_SECONDS) {
        setStart(null);
        setNote('Demo finished.');
      }
    };
    tick();
    const id = setInterval(tick, 200);
    return () => clearInterval(id);
  }, [start, conn]);

  if (!robot) return <div className="q-empty"><b>Robot link off</b>The engine was started with --robot-port 0.</div>;
  const live = conn === 'open';
  const running = start !== null;
  const run = () => {
    fired.current = 0;
    setElapsed(0);
    setNote(null);
    setStart(performance.now());
  };
  const stop = () => {
    setStart(null);
    send({ cmd: 'net' });
    setNote('Stopped. Link faults cleared.');
  };
  const now = running ? dueCount(elapsed) - 1 : -1;
  return (
    <div className="q-stack">
      <div className="q-seg" role="group" aria-label="Robot placement policy">
        {POLICIES.map((p) => (
          <button key={p.id} aria-pressed={robot.policy === p.id} disabled={!live}
            onClick={() => send({ cmd: 'policy', robot: p.id })}>{p.label}</button>
        ))}
      </div>
      <div className="q-row">
        {running
          ? <button className="q-btn-danger" onClick={stop}>Stop demo</button>
          : <button className="q-btn-primary" disabled={!live || !robot.connected} onClick={run}>Run 60 s demo</button>}
        <span className="q-muted q-mono">{running ? `${Math.floor(elapsed)} s of ${DEMO_SECONDS}` : robot.connected ? '' : 'Connect a robot first'}</span>
      </div>
      <div className="q-progress" role="progressbar" aria-valuemin={0} aria-valuemax={DEMO_SECONDS} aria-valuenow={Math.floor(elapsed)}>
        <span style={{ width: `${Math.min(100, (100 * elapsed) / DEMO_SECONDS)}%` }} />
      </div>
      <div className="q-timeline">
        {DEMO_STEPS.map((s, i) => (
          <div key={s.at_s} className={`q-timeline-step${i === now ? ' is-now' : running && i < now ? ' is-done' : ''}`}>
            <span className="q-mono">{s.at_s} s</span><span>{s.label}</span>
          </div>
        ))}
      </div>
      {note && <div className="q-muted">{note}</div>}
    </div>
  );
}

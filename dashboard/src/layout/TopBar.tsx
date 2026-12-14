import { useEffect, useRef, useState } from 'react';
import { selectTopBar } from '../data/selectors';
import { useDash } from '../data/store';
import type { PanelId } from '../panels/ids';
import { registry } from '../panels/registry';

const MODE_PILL = { Offload: 'q-pill-ok', Local: 'q-pill-warn', SafeStop: 'q-pill-bad' } as const;

const uptime = (s: number) => {
  const m = Math.floor(s / 60);
  return m >= 60 ? `${Math.floor(m / 60)} h ${m % 60} min` : m > 0 ? `${m} min ${Math.floor(s % 60)} s` : `${Math.floor(s)} s`;
};

/** Mark: one source routed to three targets. */
function Mark() {
  return (
    <svg className="q-brand-mark" viewBox="0 0 18 18" fill="none" stroke="currentColor" strokeWidth="1.6" aria-hidden>
      <circle cx="3.5" cy="9" r="2" fill="currentColor" stroke="none" />
      <path d="M5.5 9h3M8.5 9 14 3.5M8.5 9H14M8.5 9 14 14.5" strokeLinecap="round" />
      <circle cx="15" cy="3.5" r="1.4" /><circle cx="15" cy="9" r="1.4" /><circle cx="15" cy="14.5" r="1.4" />
    </svg>
  );
}

function Menu({ label, children }: { label: string; children: (close: () => void) => React.ReactNode }) {
  const [open, setOpen] = useState(false);
  const box = useRef<HTMLDivElement>(null);
  useEffect(() => {
    if (!open) return;
    const off = (e: MouseEvent) => !box.current?.contains(e.target as Node) && setOpen(false);
    const esc = (e: KeyboardEvent) => e.key === 'Escape' && setOpen(false);
    document.addEventListener('mousedown', off);
    document.addEventListener('keydown', esc);
    return () => {
      document.removeEventListener('mousedown', off);
      document.removeEventListener('keydown', esc);
    };
  }, [open]);
  return (
    <div className="q-menu" ref={box}>
      <button className="q-btn-ghost" aria-expanded={open} onClick={() => setOpen(!open)}>{label} ▾</button>
      {open && <div className="q-menu-list" role="menu">{children(() => setOpen(false))}</div>}
    </div>
  );
}

interface Props {
  hidden: PanelId[];
  onShow: (id: PanelId) => void;
  onExport: () => void;
  onImport: () => void;
  onReset: () => void;
}

export function TopBar({ hidden, onShow, onExport, onImport, onReset }: Props) {
  const t = useDash(selectTopBar);
  const live = t.conn === 'open' && t.engine === 'running';
  const link =
    t.conn !== 'open' ? { cls: 'q-pill-bad', text: t.conn === 'connecting' ? 'Connecting to relay…' : 'Relay offline' }
    : t.engine === 'exited' ? { cls: 'q-pill-bad', text: 'Engine stopped' }
    : t.engine === 'unknown' ? { cls: 'q-pill-warn', text: 'Waiting for engine' }
    : { cls: 'q-pill-ok', text: 'Live' };
  return (
    <header className="q-topbar">
      <div className="q-topbar-status">
        <span className={`q-pill ${link.cls}`}><span className={`q-dot ${live ? 'q-dot-ok' : 'q-dot-bad'}`} />{link.text}</span>
        {t.hasHello && <span className="q-pill">{t.gpuName ?? 'CPU only'}</span>}
        {t.robot?.mode ? (
          <span className={`q-pill ${MODE_PILL[t.robot.mode]}`}>{t.robot.name}, {t.robot.mode}</span>
        ) : (
          t.robotPort > 0 && <span className="q-pill">No robot connected</span>
        )}
      </div>
      <div className="q-brand"><Mark /><span className="q-brand-name">QUANTA</span></div>
      <div className="q-topbar-end">
        {t.uptime_s !== null && <span className="q-muted q-mono">up {uptime(t.uptime_s)}</span>}
        <Menu label="Panels">
          {(close) => (
            <>
              {hidden.length === 0 && <div className="q-menu-note">All panels are shown. Hide one with ×.</div>}
              {hidden.map((id) => (
                <button key={id} onClick={() => { onShow(id); close(); }}>Show {registry[id].title}</button>
              ))}
            </>
          )}
        </Menu>
        <Menu label="Layout">
          {(close) => (
            <>
              <button onClick={() => { onExport(); close(); }}>Export layout</button>
              <button onClick={() => { onImport(); close(); }}>Import layout</button>
              <div className="q-menu-sep" />
              <button onClick={() => { onReset(); close(); }}>Reset to default</button>
            </>
          )}
        </Menu>
      </div>
    </header>
  );
}

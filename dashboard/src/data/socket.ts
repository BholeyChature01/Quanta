import { dispatch, setConn } from './store';
import type { Command, EngineEvent } from './types';

let ws: WebSocket | null = null;

/** Connects to the CLI relay (same origin, /ws) and reconnects every second when dropped. */
export function connect(): void {
  const proto = location.protocol === 'https:' ? 'wss' : 'ws';
  ws = new WebSocket(`${proto}://${location.host}/ws`);
  setConn('connecting');
  ws.onopen = () => setConn('open');
  ws.onmessage = (m) => {
    try {
      dispatch(JSON.parse(m.data as string) as EngineEvent);
    } catch {
      console.warn('quanta: dropped a non-JSON message');
    }
  };
  ws.onclose = () => {
    setConn('closed');
    setTimeout(connect, 1000);
  };
}

export function send(cmd: Command): void {
  if (ws?.readyState === WebSocket.OPEN) ws.send(JSON.stringify(cmd));
}

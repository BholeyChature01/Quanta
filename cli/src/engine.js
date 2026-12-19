import { spawn } from 'node:child_process';

export function lineSplitter(onLine) {
  let buf = '';
  return (chunk) => {
    buf += chunk;
    let i;
    while ((i = buf.indexOf('\n')) >= 0) {
      let line = buf.slice(0, i);
      buf = buf.slice(i + 1);
      if (line.endsWith('\r')) line = line.slice(0, -1);
      if (line.length) onLine(line);
    }
  };
}

export const engineEnv = () => ({ OMP_WAIT_POLICY: 'PASSIVE', ...process.env });

export function spawnEngine(cmd, { onEvent, onExit }) {
  const child = spawn(cmd[0], cmd.slice(1), { stdio: ['pipe', 'pipe', 'inherit'], env: engineEnv() });
  let alive = true;
  child.stdout.setEncoding('utf8');
  child.stdout.on(
    'data',
    lineSplitter((line) => {
      try {
        onEvent(JSON.parse(line));
      } catch {
        process.stderr.write(`[quanta] engine wrote a non-JSON line: ${line.slice(0, 200)}\n`);
      }
    }),
  );
  child.stdin.on('error', () => {});
  const finish = (code, signal) => {
    if (!alive) return;
    alive = false;
    onExit({ code, signal });
  };
  child.on('exit', (code, signal) => finish(code, signal ?? null));
  child.on('error', (err) => {
    process.stderr.write(`[quanta] cannot run engine ${cmd[0]}: ${err.message}\n`);
    finish(null, null);
  });
  const exited = new Promise((r) => child.once('close', r));
  return {
    running: () => alive,
    write: (line) => {
      if (alive) child.stdin.write(line + '\n');
      return alive;
    },
    stop: async () => {
      if (alive) {
        child.stdin.end();
        const t = setTimeout(() => child.kill(), 3000);
        await exited;
        clearTimeout(t);
      }
    },
  };
}

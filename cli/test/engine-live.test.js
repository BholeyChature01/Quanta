// End-to-end with the real engine (skipped when it has not been built).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import WebSocket from 'ws';
import { startServer } from '../src/server.js';
import { spawn } from 'node:child_process';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const exe = path.join(root, 'build', process.platform === 'win32' ? 'quanta-engine.exe' : 'quanta-engine');
const fits = path.join(root, 'bench', 'results', 'fits.json');
const sim = path.join(root, 'build', 'robot', process.platform === 'win32' ? 'quanta-sim-robot.exe' : 'quanta-sim-robot');

test('real engine: start -> hw_stats -> stop -> demo_summary', { skip: !fs.existsSync(exe) || !fs.existsSync(fits), timeout: 30000 }, async () => {
  const srv = await startServer({ engineCmd: [exe, 'live', '--fits', fits, '--robot-port', '0'], port: 0, staticDir: root });
  try {
    const ws = new WebSocket(srv.url.replace('http', 'ws') + '/ws', { origin: srv.url });
    const seen = [];
    let resolveSummary;
    const summary = new Promise((r) => { resolveSummary = r; });
    ws.on('message', (d) => {
      const m = JSON.parse(d.toString());
      seen.push(m);
      if (m.type === 'demo_summary') resolveSummary(m);
    });
    await new Promise((r, j) => { ws.on('open', r); ws.on('error', j); });
    ws.send(JSON.stringify({ cmd: 'start' }));
    await new Promise((r) => setTimeout(r, 1500));
    assert.ok(seen.some((m) => m.type === 'hw_stats'));
    assert.ok(seen.some((m) => m.type === 'placement'));
    ws.send(JSON.stringify({ cmd: 'stop' }));
    const s = await summary;
    assert.equal(s.errors, 0);
    assert.ok(s.tasks > 0);
    ws.close();
  } finally {
    await srv.close();
  }
});

test('real engine + simulated robot: offload, link cut -> robot Local, restore', { skip: !fs.existsSync(exe) || !fs.existsSync(fits) || !fs.existsSync(sim), timeout: 40000 }, async () => {
  const port = 17892;
  const srv = await startServer({ engineCmd: [exe, 'live', '--fits', fits, '--robot-port', String(port), '--robot-host', '127.0.0.1'], port: 0, staticDir: root });
  const robot = spawn(sim, ['--server', `ws://127.0.0.1:${port}/`, '--seconds', '12'], { stdio: 'ignore' });
  try {
    const ws = new WebSocket(srv.url.replace('http', 'ws') + '/ws', { origin: srv.url });
    let latest = {};
    const seen = new Set();
    ws.on('message', (d) => {
      const m = JSON.parse(d.toString());
      latest[m.type] = m;
      if (m.type === 'robot_stats' && m.connected) seen.add(`mode:${m.mode}`);
    });
    await new Promise((r, j) => { ws.on('open', r); ws.on('error', j); });
    const until = async (pred, ms) => {
      const end = Date.now() + ms;
      while (Date.now() < end) {
        if (pred()) return true;
        await new Promise((r) => setTimeout(r, 50));
      }
      return false;
    };
    assert.ok(await until(() => latest.hello, 5000));
    assert.equal(latest.hello.robot_port, port);
    assert.ok(await until(() => latest.robot_stats?.mode === 'Offload' && latest.robot_stats?.placement === 'cpu', 5000), 'robot offloads to the laptop');
    assert.equal(latest.robot_stats.name, 'sim-robot');
    assert.ok(latest.net_stats.rtt_p95_ms < 20);
    ws.send(JSON.stringify({ cmd: 'net', cut: true }));
    assert.ok(await until(() => latest.net_stats?.fault?.cut === true, 2000));
    await new Promise((r) => setTimeout(r, 600));  // > watchdog_ms: the robot must notice
    // The engine no longer hears the robot while cut; the robot reports Local once restored.
    ws.send(JSON.stringify({ cmd: 'net' }));
    assert.ok(await until(() => seen.has('mode:Local') || latest.robot_stats?.mode === 'Local', 3000), 'robot went Local during the cut');
    assert.ok(await until(() => latest.robot_stats?.mode === 'Offload', 5000), 'robot back to Offload');
    ws.close();
  } finally {
    robot.kill();
    await srv.close();
  }
});

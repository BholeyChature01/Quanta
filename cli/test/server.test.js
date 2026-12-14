import { test } from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import WebSocket from 'ws';
import { startServer } from '../src/server.js';

const here = path.dirname(fileURLToPath(import.meta.url));
const fake = [process.execPath, path.join(here, 'fake-engine.js')];

// Opens a client and collects parsed messages; `until(pred)` resolves with the first match.
function client(url, origin) {
  const ws = new WebSocket(url.replace('http', 'ws') + '/ws', { origin: origin ?? url });
  const msgs = [];
  const waiters = [];
  ws.on('message', (d) => {
    const m = JSON.parse(d.toString());
    msgs.push(m);
    for (const w of [...waiters]) if (w.pred(m)) { waiters.splice(waiters.indexOf(w), 1); w.res(m); }
  });
  const until = (pred, ms = 3000) => {
    const hit = msgs.find(pred);
    if (hit) return Promise.resolve(hit);
    return new Promise((res, rej) => {
      waiters.push({ pred, res });
      setTimeout(() => rej(new Error('timeout waiting for message')), ms);
    });
  };
  const opened = new Promise((res, rej) => { ws.on('open', res); ws.on('error', rej); });
  return { ws, msgs, until, opened };
}

test('snapshot on connect, command reaches engine, engine exit is relayed', async () => {
  const srv = await startServer({ engineCmd: fake, port: 0, staticDir: here });
  try {
    await new Promise((r) => setTimeout(r, 300)); // engine has printed hello + state
    const c = client(srv.url);
    await c.opened;
    await c.until((m) => m.type === 'hello');
    await c.until((m) => m.type === 'state');
    assert.equal(c.msgs[0].type, 'hello');

    c.ws.send(JSON.stringify({ cmd: 'hog', on: true }));
    const echo = await c.until((m) => m.type === 'echo');
    assert.deepEqual(echo.cmd, { cmd: 'hog', on: true });

    c.ws.send(JSON.stringify({ cmd: 'rm' }));
    const err = await c.until((m) => m.type === 'error');
    assert.match(err.message, /cmd/);

    c.ws.send('not json');
    await c.until((m) => m.type === 'error' && /JSON/.test(m.message));

    // The fake engine treats "crash" as a fatal error; it bypasses validation via the test hook.
    srv.writeEngine('{"cmd":"crash"}');
    const exit = await c.until((m) => m.type === 'engine_exit');
    assert.equal(exit.code, 3);
    // Still serving: a new tab gets the exit in its snapshot.
    const c2 = client(srv.url);
    await c2.opened;
    await c2.until((m) => m.type === 'engine_exit');
    c2.ws.send(JSON.stringify({ cmd: 'stop' }));
    await c2.until((m) => m.type === 'error' && /not running/.test(m.message));
    c.ws.close();
    c2.ws.close();
  } finally {
    await srv.close();
  }
});

test('rejects foreign origin', async () => {
  const srv = await startServer({ engineCmd: fake, port: 0, staticDir: here });
  try {
    const c = client(srv.url, 'http://evil.example');
    await assert.rejects(c.opened, /403/);
    const ok = client(srv.url, 'http://localhost:5173');
    await assert.rejects(ok.opened, /403/);
  } finally {
    await srv.close();
  }
  const dev = await startServer({
    engineCmd: fake, port: 0, staticDir: here, devOrigins: ['http://localhost:5173'],
  });
  try {
    const ok = client(dev.url, 'http://localhost:5173');
    await ok.opened;
    ok.ws.close();
  } finally {
    await dev.close();
  }
});

test('serves static files and refuses path traversal', async () => {
  const srv = await startServer({ engineCmd: fake, port: 0, staticDir: here });
  try {
    const r = await fetch(srv.url + '/units.test.js');
    assert.equal(r.status, 200);
    assert.match(r.headers.get('content-type'), /javascript/);
    const t = await fetch(srv.url + '/..%2Fpackage.json');
    assert.equal(t.status, 404);
  } finally {
    await srv.close();
  }
});

import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { WebSocketServer } from 'ws';
import { validateCommand } from './commands.js';
import { spawnEngine } from './engine.js';

const TYPES = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
  '.ico': 'image/x-icon',
  '.map': 'application/json',
};

function serveStatic(staticDir, req, res) {
  let rel;
  try {
    rel = decodeURIComponent(new URL(req.url, 'http://x').pathname);
  } catch {
    rel = null;
  }
  const root = path.resolve(staticDir);
  const file = rel && path.resolve(root, '.' + (rel === '/' ? '/index.html' : rel));
  if (!file || (file !== root && !file.startsWith(root + path.sep))) {
    res.writeHead(404).end('not found');
    return;
  }
  fs.readFile(file, (err, data) => {
    if (err) {
      const hint = rel === '/' ? 'dashboard not built: run `npm run build` in the repo root\n' : 'not found';
      res.writeHead(404, { 'content-type': 'text/plain' }).end(hint);
      return;
    }
    res.writeHead(200, { 'content-type': TYPES[path.extname(file)] ?? 'application/octet-stream' });
    res.end(data);
  });
}

/**
 * Starts the engine and the dashboard server on 127.0.0.1.
 * @param {{engineCmd: string[], port?: number, staticDir: string, devOrigins?: string[]}} opts
 * @returns {Promise<{url: string, close: () => Promise<void>, writeEngine: (line: string) => boolean}>}
 */
export async function startServer({ engineCmd, port = 7878, staticDir, devOrigins = [] }) {
  const latest = new Map(); // type -> last event, for tabs opened later
  const wss = new WebSocketServer({ noServer: true });
  const broadcast = (ev) => {
    const s = JSON.stringify(ev);
    for (const c of wss.clients) if (c.readyState === 1) c.send(s);
  };
  const remember = (ev) => {
    latest.delete(ev.type); // keep insertion order = recency
    latest.set(ev.type, ev);
  };

  const engine = spawnEngine(engineCmd, {
    onEvent: (ev) => {
      remember(ev);
      broadcast(ev);
    },
    onExit: ({ code, signal }) => {
      const ev = { type: 'engine_exit', t_ms: null, code, signal };
      process.stderr.write(`[quanta] engine exited (code ${code}, signal ${signal})\n`);
      remember(ev);
      broadcast(ev);
    },
  });

  const server = http.createServer((req, res) => serveStatic(staticDir, req, res));
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(port, '127.0.0.1', resolve);
  });
  const actualPort = server.address().port;
  const url = `http://127.0.0.1:${actualPort}`;
  // Only our own pages may drive the engine (the GPU hog); blocks cross-site WebSocket use.
  const allowed = new Set([url, `http://localhost:${actualPort}`, ...devOrigins]);

  server.on('upgrade', (req, socket, head) => {
    const pathname = new URL(req.url, 'http://x').pathname;
    if (pathname !== '/ws' || !allowed.has(req.headers.origin)) {
      socket.end('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');
      return;
    }
    wss.handleUpgrade(req, socket, head, (ws) => wss.emit('connection', ws));
  });

  wss.on('connection', (ws) => {
    const order = ['hello', 'state'];
    for (const t of order) if (latest.has(t)) ws.send(JSON.stringify(latest.get(t)));
    for (const [t, ev] of latest) if (!order.includes(t)) ws.send(JSON.stringify(ev));
    ws.on('message', (data) => {
      const reply = (message) => ws.send(JSON.stringify({ type: 'error', t_ms: null, message }));
      let obj;
      try {
        obj = JSON.parse(data.toString());
      } catch {
        return reply('command is not valid JSON');
      }
      const v = validateCommand(obj);
      if (!v.ok) return reply(v.error);
      if (!engine.write(v.line)) reply('engine not running');
    });
  });

  return {
    url,
    writeEngine: (line) => engine.write(line), // raw write, for tests
    close: async () => {
      await engine.stop();
      for (const c of wss.clients) c.terminate();
      wss.close();
      await new Promise((r) => server.close(r));
    },
  };
}

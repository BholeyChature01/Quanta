#!/usr/bin/env node
// quanta start: launches the engine (`quanta-engine live`), relays its events to the dashboard
// and serves the dashboard. quanta robot --sim: runs the simulated robot (robot library example).
// Never does compute (CLAUDE.md §10).
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { robotUrls } from '../src/net.js';
import { startServer } from '../src/server.js';

const usage = `Usage: quanta start [--engine <path>] [--fits <fits.json>] [--port 7878] [--no-open]
                    [--robot-port 7879] [--robot-token <t>] [--dev-origin <url>]
       quanta robot --sim [--server ws://127.0.0.1:7879/] [--sim-bin <path>] [--token <t>]
                    [--seconds S] [--onboard-ms 20] [--hide-ball A-B]

start:
  --engine      quanta-engine binary (default: ./build/quanta-engine[.exe])
  --fits        cost model fits (default: bench/results/fits.json)
  --port        dashboard port on 127.0.0.1 (default 7878)
  --robot-port  port robots connect to, on all interfaces (default 7879, 0 = off)
  --robot-token only robots with this token may connect
  --no-open     do not open a browser
  --dev-origin  extra allowed WebSocket origin (Vite dev server)
robot:
  --sim         run the simulated robot (a virtual robot using the QUANTA robot library).
                Real robots add the library to their own program: see robot/README.md.`;

const SIM_FLAGS = { '--server': 'server', '--token': 'token', '--seconds': 'seconds', '--onboard-ms': 'onboardMs', '--hide-ball': 'hideBall', '--name': 'name' };

function parseArgs(argv) {
  const o = { cmd: argv[0], port: 7878, robotPort: 7879, open: true, devOrigins: [], sim: false };
  for (let i = 1; i < argv.length; i++) {
    const a = argv[i];
    const next = () => {
      if (i + 1 >= argv.length) throw new Error(`${a} needs a value`);
      return argv[++i];
    };
    if (a === '--engine') o.engine = next();
    else if (a === '--fits') o.fits = next();
    else if (a === '--port') o.port = Number(next());
    else if (a === '--no-open') o.open = false;
    else if (a === '--dev-origin') o.devOrigins.push(next());
    else if (a === '--robot-port') o.robotPort = Number(next());
    else if (a === '--robot-token') o.robotToken = next();
    else if (a === '--sim') o.sim = true;
    else if (a === '--sim-bin') o.simBin = next();
    else if (o.cmd === 'robot' && SIM_FLAGS[a]) o[SIM_FLAGS[a]] = next();
    else throw new Error(`unknown option ${a}`);
  }
  if (!Number.isInteger(o.port) || o.port < 0 || o.port > 65535) throw new Error('bad --port');
  if (!Number.isInteger(o.robotPort) || o.robotPort < 0 || o.robotPort > 65535) throw new Error('bad --robot-port');
  return o;
}

function openBrowser(url) {
  const [cmd, args] =
    process.platform === 'win32' ? ['cmd', ['/c', 'start', '', url]]
    : process.platform === 'darwin' ? ['open', [url]]
    : ['xdg-open', [url]];
  spawn(cmd, args, { stdio: 'ignore', detached: true }).on('error', () => {}).unref();
}

async function main() {
  let o;
  try {
    o = parseArgs(process.argv.slice(2));
  } catch (e) {
    console.error(`quanta: ${e.message}\n\n${usage}`);
    return 1;
  }
  if (o.cmd === 'robot') return runSim(o);
  if (o.cmd !== 'start') {
    console.error(usage);
    return o.cmd ? 1 : 0;
  }
  const exeName = process.platform === 'win32' ? 'quanta-engine.exe' : 'quanta-engine';
  const engine = path.resolve(o.engine ?? path.join('build', exeName));
  if (!fs.existsSync(engine)) {
    console.error(`quanta: engine not found at ${engine}. Build it (see CLAUDE.md §9) or pass --engine <path>.`);
    return 1;
  }
  const fits = path.resolve(o.fits ?? path.join('bench', 'results', 'fits.json'));
  if (!fs.existsSync(fits)) {
    console.error(`quanta: fits not found at ${fits}. Run quanta-engine bench + fit, or pass --fits <path>.`);
    return 1;
  }
  const staticDir = path.join(path.dirname(fileURLToPath(import.meta.url)), '..', 'dashboard-dist');
  let srv;
  try {
    srv = await startServer({
      engineCmd: [engine, 'live', '--fits', fits, '--robot-port', String(o.robotPort),
        ...(o.robotToken ? ['--robot-token', o.robotToken] : [])],
      port: o.port,
      staticDir,
      devOrigins: o.devOrigins,
    });
  } catch (e) {
    console.error(`quanta: cannot start server on port ${o.port}: ${e.message}`);
    return 1;
  }
  console.log(`quanta: dashboard at ${srv.url}  (Ctrl+C to stop)`);
  if (o.robotPort > 0) {
    console.log(`quanta: robots connect to ${robotUrls(o.robotPort).join('  or  ')}`);
    if (!o.robotToken) console.log('quanta: no --robot-token set: any robot on this network may connect');
  }
  if (o.open) openBrowser(srv.url);
  await new Promise((resolve) => {
    process.once('SIGINT', resolve);
    process.once('SIGTERM', resolve);
  });
  await srv.close();
  return 0;
}

/** quanta robot --sim: the simulated robot, stdio passed through; exits with it. */
async function runSim(o) {
  if (!o.sim) {
    console.error('quanta robot: QUANTA runs inside your robot program as a library (see robot/README.md).\n' +
      'To try it without hardware: quanta robot --sim');
    return 1;
  }
  const exeName = process.platform === 'win32' ? 'quanta-sim-robot.exe' : 'quanta-sim-robot';
  const bin = path.resolve(o.simBin ?? path.join('build', 'robot', exeName));
  if (!fs.existsSync(bin)) {
    console.error(`quanta: simulated robot not found at ${bin}. Build the engine (CLAUDE.md §9) or pass --sim-bin.`);
    return 1;
  }
  const args = ['--server', o.server ?? 'ws://127.0.0.1:7879/'];
  for (const [flag, key] of Object.entries(SIM_FLAGS)) if (key !== 'server' && o[key] != null) args.push(flag, o[key]);
  const child = spawn(bin, args, { stdio: 'inherit' });
  const stop = () => child.kill();
  process.once('SIGINT', stop);
  process.once('SIGTERM', stop);
  return await new Promise((resolve) => {
    child.on('exit', (code) => resolve(code ?? 1));
    child.on('error', (e) => {
      console.error(`quanta: ${e.message}`);
      resolve(1);
    });
  });
}

process.exitCode = await main();

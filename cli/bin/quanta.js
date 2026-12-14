#!/usr/bin/env node
// quanta start: launches the engine (`quanta-engine live`), relays its events to the dashboard
// and serves the dashboard. quanta robot --sim: runs the simulated robot (robot library example).
// Never does compute (CLAUDE.md §10).
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { findBinary, notFoundMessage } from '../src/binaries.js';
import { cacheDir, calibrate, findFits, fitsCacheFile } from '../src/fits.js';
import { robotUrls } from '../src/net.js';
import { startServer } from '../src/server.js';

const VERSION = JSON.parse(fs.readFileSync(new URL('../package.json', import.meta.url), 'utf8')).version;

const usage = `Usage: quanta start [--engine <path>] [--fits <fits.json>] [--port 7878] [--no-open]
                    [--robot-port 7879] [--robot-token <t>] [--dev-origin <url>]
       quanta calibrate [--engine <path>]
       quanta robot --sim [--server ws://127.0.0.1:7879/] [--sim-bin <path>] [--token <t>]
                    [--seconds S] [--onboard-ms 20] [--hide-ball A-B]

start:
  --engine      quanta-engine binary (default: from the quanta-robotics-<platform> package,
                else ./build/quanta-engine[.exe])
  --fits        cost model fits (default: ./bench/results/fits.json if present, else
                measured on first start and cached in ${cacheDir()})
  --port        dashboard port on 127.0.0.1 (default 7878)
  --robot-port  port robots connect to, on all interfaces (default 7879, 0 = off)
  --robot-token only robots with this token may connect
  --no-open     do not open a browser
  --dev-origin  extra allowed WebSocket origin (Vite dev server)
calibrate:      measure this machine again for the cost model (new GPU, new driver)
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
  if (o.cmd !== 'start' && o.cmd !== 'calibrate') {
    console.error(usage);
    return o.cmd ? 1 : 0;
  }
  const { path: engine, tried } = findBinary('quanta-engine', { flag: o.engine });
  if (!engine || !fs.existsSync(engine)) {
    console.error(notFoundMessage('quanta-engine', engine ? [engine] : tried, '--engine <path>'));
    return 1;
  }
  const cacheFile = fitsCacheFile(VERSION);
  let fits = o.cmd === 'calibrate' ? null : findFits({ flag: o.fits, cacheFile });
  if (fits && !fs.existsSync(fits)) {
    console.error(`quanta: fits not found at ${fits}. Pass another --fits <path>, or leave it out to measure this machine.`);
    return 1;
  }
  if (!fits) {
    console.log(o.cmd === 'calibrate'
      ? 'quanta: measuring CPU/GPU speed for the cost model (about 15 s)...'
      : 'quanta: first start on this machine: measuring CPU/GPU speed for the cost model (about 15 s)...');
    try {
      await calibrate(engine, cacheFile);
    } catch (e) {
      console.error(`quanta: calibration failed: ${e.message}`);
      return 1;
    }
    console.log(`quanta: cost model saved to ${cacheFile}`);
    if (o.cmd === 'calibrate') return 0;
    fits = cacheFile;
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
  const { path: bin, tried } = findBinary('quanta-sim-robot', { flag: o.simBin });
  if (!bin || !fs.existsSync(bin)) {
    console.error(notFoundMessage('quanta-sim-robot', bin ? [bin] : tried, '--sim-bin <path>'));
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

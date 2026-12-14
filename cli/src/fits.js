// Cost model fits: --fits, then the repo's bench/results/fits.json, then a per-user cache that
// the first start fills by measuring this machine (quanta-engine bench + fit).
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { engineEnv } from './engine.js';

export function cacheDir(env = process.env, platform = process.platform, home = os.homedir()) {
  if (platform === 'win32') {
    return path.win32.join(env.LOCALAPPDATA || path.win32.join(home, 'AppData', 'Local'), 'quanta-robotics');
  }
  return path.posix.join(env.XDG_CACHE_HOME || path.posix.join(home, '.cache'), 'quanta-robotics');
}

export const fitsCacheFile = (version, dir = cacheDir()) => path.join(dir, `fits-${version}.json`);

export function findFits({ flag, cwd = process.cwd(), cacheFile }) {
  if (flag) return path.resolve(cwd, flag);
  for (const p of [path.join(cwd, 'bench', 'results', 'fits.json'), cacheFile]) if (p && fs.existsSync(p)) return p;
  return null;
}

function run(engine, args) {
  return new Promise((resolve, reject) => {
    let err = '';
    const child = spawn(engine, args, { stdio: ['ignore', 'ignore', 'pipe'], env: engineEnv() });
    child.stderr.on('data', (d) => (err = (err + d).slice(-2000)));
    child.on('error', reject);
    child.on('exit', (code) => {
      if (code === 0) return resolve();
      const tail = err.trim().split(/\r?\n/).slice(-5).join('\n');
      reject(new Error(`quanta-engine ${args[0]} failed (exit ${code}):\n${tail}`));
    });
  });
}

/** Measure this machine into outFile. Written to a temp dir, then moved, so a crash or
 *  Ctrl+C never leaves a half-written fits file (and two first starts don't mix). */
export async function calibrate(engine, outFile, { log = console.log, workloads = ['blur', 'voxel', 'matmul', 'follow'] } = {}) {
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'quanta-calibrate-'));
  try {
    for (const w of workloads) {
      const t0 = Date.now();
      await run(engine, ['bench', '--workload', w, '--out', path.join(tmp, `${w}.csv`), '--target', 'both']);
      log(`quanta:   ${w} measured (${((Date.now() - t0) / 1000).toFixed(1)} s)`);
    }
    const fitsTmp = path.join(tmp, 'fits.json');
    await run(engine, ['fit', '--in', tmp, '--out', fitsTmp]);
    fs.mkdirSync(path.dirname(outFile), { recursive: true });
    const staged = `${outFile}.${process.pid}.tmp`; // same folder as outFile, so the rename is atomic
    fs.copyFileSync(fitsTmp, staged);
    fs.renameSync(staged, outFile);
  } finally {
    fs.rmSync(tmp, { recursive: true, force: true });
  }
}

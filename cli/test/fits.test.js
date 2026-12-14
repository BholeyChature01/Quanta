import { test } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { cacheDir, fitsCacheFile, findFits, calibrate } from '../src/fits.js';

const repo = path.resolve(import.meta.dirname, '..', '..');
const exe = process.platform === 'win32' ? '.exe' : '';
const gpuEngine = path.join(repo, 'build', 'quanta-engine' + exe);
const cpuEngine = path.join(repo, 'build-cpu', 'quanta-engine' + exe);
// GPU fits are expected only from a CUDA build (CI's build/ is CPU-only: runners have no GPU).
function builtWithCuda(engine) {
  const cache = path.join(path.dirname(engine), 'CMakeCache.txt');
  if (!fs.existsSync(cache)) return false;
  const c = fs.readFileSync(cache, 'utf8');
  return /^QUANTA_CUDA:BOOL=ON$/m.test(c) && /^CMAKE_CUDA_COMPILER:[A-Z]+=.*nvcc/m.test(c);
}
const tmp = (prefix) => fs.mkdtempSync(path.join(os.tmpdir(), prefix));
const calibTmpDirs = () => fs.readdirSync(os.tmpdir()).filter((d) => d.startsWith('quanta-calibrate-'));

test('cacheDir follows LOCALAPPDATA, XDG_CACHE_HOME, then ~/.cache', () => {
  assert.equal(cacheDir({ LOCALAPPDATA: 'C:\\L' }, 'win32', 'C:\\H'), path.win32.join('C:\\L', 'quanta-robotics'));
  assert.equal(cacheDir({}, 'win32', 'C:\\H'), path.win32.join('C:\\H', 'AppData', 'Local', 'quanta-robotics'));
  assert.equal(cacheDir({ XDG_CACHE_HOME: '/x' }, 'linux', '/h'), '/x/quanta-robotics');
  assert.equal(cacheDir({}, 'linux', '/h'), '/h/.cache/quanta-robotics');
  assert.equal(fitsCacheFile('0.1.0', 'D'), path.join('D', 'fits-0.1.0.json'));
});

test('findFits: flag, then the repo file, then the cache, else null', () => {
  const d = tmp('quanta fits ');
  try {
    const cache = path.join(d, 'cache', 'fits-0.1.0.json');
    assert.equal(findFits({ cwd: d, cacheFile: cache }), null);
    fs.mkdirSync(path.dirname(cache), { recursive: true });
    fs.writeFileSync(cache, '{}');
    assert.equal(findFits({ cwd: d, cacheFile: cache }), cache);
    const repoFits = path.join(d, 'bench', 'results', 'fits.json');
    fs.mkdirSync(path.dirname(repoFits), { recursive: true });
    fs.writeFileSync(repoFits, '{}');
    assert.equal(findFits({ cwd: d, cacheFile: cache }), repoFits);
    assert.equal(findFits({ flag: 'x.json', cwd: d, cacheFile: cache }), path.resolve(d, 'x.json'));
  } finally {
    fs.rmSync(d, { recursive: true, force: true });
  }
});

async function realCalibration(engine, targets) {
  const d = tmp('quanta calib ');
  const before = calibTmpDirs();
  try {
    const out = path.join(d, 'c', 'fits-test.json');
    const lines = [];
    const t0 = Date.now();
    await calibrate(engine, out, { log: (l) => lines.push(l) });
    console.log(`calibration (${path.basename(path.dirname(engine))}) took ${((Date.now() - t0) / 1000).toFixed(1)} s`);
    const fits = JSON.parse(fs.readFileSync(out, 'utf8')).fits;
    for (const w of ['blur', 'voxel', 'matmul', 'follow'])
      for (const t of ['cpu', 'gpu'])
        assert.equal(fits.some((f) => f.workload === w && f.target === t), targets.includes(t), `${w}/${t}`);
    assert.equal(lines.length >= 4, true);
    assert.deepEqual(calibTmpDirs().filter((x) => !before.includes(x)), []);
  } finally {
    fs.rmSync(d, { recursive: true, force: true });
  }
}

test('calibrate with build/ writes cpu fits, and gpu fits if it is a CUDA build', { skip: !fs.existsSync(gpuEngine), timeout: 180000 }, () =>
  realCalibration(gpuEngine, builtWithCuda(gpuEngine) ? ['cpu', 'gpu'] : ['cpu']));

// The CPU-only build stands in for a laptop without an NVIDIA GPU (Review Focus 1).
test('calibrate with the CPU-only engine writes cpu fits only', { skip: !fs.existsSync(cpuEngine), timeout: 180000 }, () =>
  realCalibration(cpuEngine, ['cpu']));

test('a failing engine rejects and leaves no fits file (Review Focus 2)', async () => {
  const d = tmp('quanta fail ');
  const before = calibTmpDirs();
  try {
    // A stand-in engine that fails: node itself, which exits 1 on `node bench ...` (no such script).
    const out = path.join(d, 'fits.json');
    await assert.rejects(calibrate(process.execPath, out, { log: () => {} }), /bench failed \(exit 1\):\n.+/);
    assert.equal(fs.existsSync(out), false);
    assert.deepEqual(calibTmpDirs().filter((x) => !before.includes(x)), []);
  } finally {
    fs.rmSync(d, { recursive: true, force: true });
  }
});

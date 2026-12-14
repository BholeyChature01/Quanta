import { test } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { findBinary, platformPackage } from '../src/binaries.js';

// A folder with a space in its name (Review Focus 4), holding a fake installed platform package
// and a fake dev build.
function fixture() {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'quanta bin test '));
  const pkg = path.join(root, 'node_modules', 'quanta-robotics-win32-x64');
  const touch = (p) => {
    fs.mkdirSync(path.dirname(p), { recursive: true });
    fs.writeFileSync(p, '');
  };
  touch(path.join(pkg, 'bin', 'quanta-engine.exe'));
  touch(path.join(pkg, 'bin', 'quanta-sim-robot.exe'));
  touch(path.join(root, 'build', 'quanta-engine.exe'));
  touch(path.join(root, 'build', 'robot', 'quanta-sim-robot.exe'));
  return { root, pkg, cleanup: () => fs.rmSync(root, { recursive: true, force: true }) };
}
const win = { platform: 'win32', arch: 'x64' };
const missing = () => {
  throw new Error('Cannot find module');
};

test('platformPackage names the supported platforms only', () => {
  assert.equal(platformPackage('win32', 'x64'), 'quanta-robotics-win32-x64');
  assert.equal(platformPackage('linux', 'x64'), 'quanta-robotics-linux-x64');
  assert.equal(platformPackage('darwin', 'arm64'), null);
  assert.equal(platformPackage('linux', 'arm64'), null);
});

test('the installed platform package wins over ./build (Review Focus 3)', () => {
  const f = fixture();
  try {
    const opts = { ...win, cwd: f.root, resolvePkgDir: () => f.pkg };
    assert.equal(findBinary('quanta-engine', opts).path, path.join(f.pkg, 'bin', 'quanta-engine.exe'));
    assert.equal(findBinary('quanta-sim-robot', opts).path, path.join(f.pkg, 'bin', 'quanta-sim-robot.exe'));
  } finally {
    f.cleanup();
  }
});

test('without the platform package, the dev build is used', () => {
  const f = fixture();
  try {
    const opts = { ...win, cwd: f.root, resolvePkgDir: missing };
    assert.equal(findBinary('quanta-engine', opts).path, path.join(f.root, 'build', 'quanta-engine.exe'));
    assert.equal(findBinary('quanta-sim-robot', opts).path, path.join(f.root, 'build', 'robot', 'quanta-sim-robot.exe'));
  } finally {
    f.cleanup();
  }
});

test('nothing found: null path, and every place tried is listed', () => {
  const empty = fs.mkdtempSync(path.join(os.tmpdir(), 'quanta empty '));
  try {
    const r = findBinary('quanta-engine', { platform: 'linux', arch: 'x64', cwd: empty, resolvePkgDir: missing });
    assert.equal(r.path, null);
    assert.deepEqual(r.tried, ['quanta-robotics-linux-x64 (not installed)', path.join(empty, 'build', 'quanta-engine')]);
    const mac = findBinary('quanta-engine', { platform: 'darwin', arch: 'arm64', cwd: empty, resolvePkgDir: missing });
    assert.equal(mac.path, null);
    assert.deepEqual(mac.tried, [path.join(empty, 'build', 'quanta-engine')]);
  } finally {
    fs.rmSync(empty, { recursive: true, force: true });
  }
});

test('an explicit flag is returned as given, even if it does not exist', () => {
  const r = findBinary('quanta-engine', { ...win, flag: 'C:\\nope\\quanta-engine.exe', resolvePkgDir: missing });
  assert.equal(r.path, path.resolve('C:\\nope\\quanta-engine.exe'));
});

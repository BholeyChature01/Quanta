import { test } from 'node:test';
import assert from 'node:assert/strict';
import { lineSplitter } from '../src/engine.js';
import { validateCommand } from '../src/commands.js';
import { robotUrls } from '../src/net.js';

test('splits lines across chunks', () => {
  const lines = [];
  const feed = lineSplitter((l) => lines.push(l));
  feed('{"a":1}\r\n{"b');
  feed('":2}\n');
  feed('{"c":3}\n{"d"');
  assert.deepEqual(lines, ['{"a":1}', '{"b":2}', '{"c":3}']);
  feed(':4}\n');
  assert.equal(lines.at(-1), '{"d":4}');
});

test('validateCommand accepts the four commands', () => {
  for (const c of [
    { cmd: 'start' },
    { cmd: 'start', policy: 'gpu', seconds: 10 },
    { cmd: 'stop' },
    { cmd: 'hog', on: true },
    { cmd: 'quit' },
    { cmd: 'net' },
    { cmd: 'net', delay_ms: 150, jitter_ms: 20, drop: 0.1, cut: false },
    { cmd: 'net', cut: true },
    { cmd: 'policy', robot: 'local' },
    { cmd: 'policy', robot: 'offload' },
  ]) {
    const r = validateCommand(c);
    assert.equal(r.ok, true, JSON.stringify(c));
    assert.deepEqual(JSON.parse(r.line), c);
    assert.ok(!r.line.includes('\n'));
  }
});

test('validateCommand rejects anything else', () => {
  for (const c of [
    null, 'start', [], { cmd: 'rm' }, { cmd: 'start', policy: 'cpu' },
    { cmd: 'start', seconds: -1 }, { cmd: 'start', seconds: '5' }, { cmd: 'hog' },
    { cmd: 'hog', on: 1 }, { cmd: 'stop', extra: 1 }, { cmd: 'start', seconds: Infinity },
    { cmd: 'net', drop: 2 }, { cmd: 'net', delay_ms: -5 }, { cmd: 'net', delay_ms: 60001 },
    { cmd: 'net', cut: 'yes' }, { cmd: 'net', jitter_ms: NaN },
    { cmd: 'policy' }, { cmd: 'policy', robot: 'gpu' },
  ]) {
    assert.equal(validateCommand(c).ok, false, JSON.stringify(c));
  }
});

test('robotUrls lists LAN IPv4 addresses, loopback last', () => {
  const ifs = {
    lo: [{ family: 'IPv4', address: '127.0.0.1', internal: true }],
    wlan0: [{ family: 'IPv6', address: 'fe80::1', internal: false }, { family: 'IPv4', address: '192.168.1.20', internal: false }],
    eth0: [{ family: 4, address: '10.0.0.5', internal: false }],
  };
  assert.deepEqual(robotUrls(7879, ifs), ['ws://192.168.1.20:7879/', 'ws://10.0.0.5:7879/', 'ws://127.0.0.1:7879/']);
  assert.deepEqual(robotUrls(7879, {}), ['ws://127.0.0.1:7879/']);
});

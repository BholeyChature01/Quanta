// Browser -> engine commands (protocol/PROTOCOL.md). Only these shapes reach the engine's stdin.
const SPEC = {
  start: { policy: (v) => v === 'quanta' || v === 'gpu', seconds: (v) => Number.isFinite(v) && v >= 0 },
  stop: {},
  hog: { on: (v) => typeof v === 'boolean' },
  net: {
    delay_ms: (v) => Number.isFinite(v) && v >= 0 && v <= 60000,
    jitter_ms: (v) => Number.isFinite(v) && v >= 0 && v <= 60000,
    drop: (v) => Number.isFinite(v) && v >= 0 && v <= 1,
    cut: (v) => typeof v === 'boolean',
  },
  policy: { robot: (v) => v === 'quanta' || v === 'local' || v === 'offload' },
  quit: {},
};
const REQUIRED = { hog: ['on'], policy: ['robot'] };

/** @returns {{ok: true, line: string} | {ok: false, error: string}} */
export function validateCommand(obj) {
  if (obj === null || typeof obj !== 'object' || Array.isArray(obj)) {
    return { ok: false, error: 'command must be a JSON object' };
  }
  const fields = SPEC[obj.cmd];
  if (!fields) return { ok: false, error: `unknown cmd ${JSON.stringify(obj.cmd)}` };
  const clean = { cmd: obj.cmd };
  for (const [k, v] of Object.entries(obj)) {
    if (k === 'cmd') continue;
    if (!fields[k]) return { ok: false, error: `unexpected key '${k}' for cmd ${obj.cmd}` };
    if (!fields[k](v)) return { ok: false, error: `bad value for '${k}'` };
    clean[k] = v;
  }
  for (const k of REQUIRED[obj.cmd] ?? []) {
    if (!(k in clean)) return { ok: false, error: `cmd ${obj.cmd} needs '${k}'` };
  }
  return { ok: true, line: JSON.stringify(clean) };
}

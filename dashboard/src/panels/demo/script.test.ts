import { describe, expect, it } from 'vitest';
// @ts-expect-error plain JS module (cli has no build step, no types)
import { validateCommand } from '../../../../cli/src/commands.js';
import { DEMO_SECONDS, DEMO_STEPS, dueCount } from './script';

describe('demo script', () => {
  it('fires steps in time order and ends at 60 s', () => {
    expect(dueCount(0)).toBe(1);
    expect(dueCount(14.9)).toBe(1);
    expect(dueCount(15)).toBe(2);
    expect(dueCount(35)).toBe(3);
    expect(dueCount(DEMO_SECONDS)).toBe(DEMO_STEPS.length);
    expect(DEMO_STEPS.map((s) => s.at_s)).toEqual([0, 15, 30, 40, 60]);
  });
  it('sends only commands the CLI relay accepts', () => {
    for (const s of DEMO_STEPS) if (s.cmd) expect(validateCommand(s.cmd).ok).toBe(true);
  });
});

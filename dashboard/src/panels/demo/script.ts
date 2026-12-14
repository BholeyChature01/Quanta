import type { Command } from '../../data/types';

/** The 60 s robot demo (CLAUDE.md §12): link faults on a timeline, sent from the dashboard. */
export interface DemoStep {
  at_s: number;
  label: string;
  cmd: Command | null;
}

export const DEMO_SECONDS = 60;
export const DEMO_STEPS: DemoStep[] = [
  { at_s: 0, label: 'Clear link faults', cmd: { cmd: 'net' } },
  { at_s: 15, label: 'Add 150 ms delay', cmd: { cmd: 'net', delay_ms: 150 } },
  { at_s: 30, label: 'Cut the link', cmd: { cmd: 'net', cut: true } },
  { at_s: 40, label: 'Restore the link', cmd: { cmd: 'net' } },
  { at_s: DEMO_SECONDS, label: 'Done', cmd: null },
];

/** Number of steps due at `elapsed_s`: steps [already fired, dueCount) are sent now. */
export const dueCount = (elapsed_s: number): number => DEMO_STEPS.filter((s) => s.at_s <= elapsed_s).length;

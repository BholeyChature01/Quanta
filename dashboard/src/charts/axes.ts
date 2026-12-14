import type uPlot from 'uplot';
import { alpha, tokens } from '../theme/tokens';

/** One axis style for every chart. */
export const axis = (label?: string, size?: number): uPlot.Axis => ({
  stroke: tokens.textMuted,
  font: `11px ${tokens.fontBody}`,
  labelFont: `11px ${tokens.fontBody}`,
  labelSize: label ? 16 : 0,
  label,
  size,
  grid: { stroke: tokens.grid, width: 1 },
  ticks: { stroke: tokens.grid, width: 1, size: 4 },
});

/** A line with a soft gradient-free area fill under it. */
export const filled = (label: string, color: string, extra: Partial<uPlot.Series> = {}): uPlot.Series => ({
  label, stroke: color, width: 1.6, fill: alpha(color, 0.1), points: { show: false }, ...extra,
});

export const line = (label: string, color: string, extra: Partial<uPlot.Series> = {}): uPlot.Series => ({
  label, stroke: color, width: 1.2, points: { show: false }, ...extra,
});

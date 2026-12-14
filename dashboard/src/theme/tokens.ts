// All colours, fonts, spacing and radii (CLAUDE.md §10). Dark "routing desk" theme (design pass
// 2026-12-13): change values here, never inside panels. Exposed as CSS variables --q-<name>.
export const tokens = {
  // surfaces: ink-navy, not neutral black
  bg: '#0a1020',
  panelBg: '#0f1729',
  raised: '#141e33',
  panelBorder: '#22304a',
  grid: '#1a2540',
  // text
  text: '#e6ecf5',
  textMuted: '#8494ad',
  textFaint: '#56647d',
  // the one accent: "signal" cyan
  accent: '#3dd9eb',
  accentSoft: 'rgba(61, 217, 235, 0.14)',
  // status: only where it means something
  ok: '#34d399',
  warn: '#fbbf24',
  bad: '#f8717a',
  okSoft: 'rgba(52, 211, 153, 0.14)',
  warnSoft: 'rgba(251, 191, 36, 0.14)',
  badSoft: 'rgba(248, 113, 122, 0.14)',
  hogBand: 'rgba(248, 113, 122, 0.10)',
  // compute targets: fixed everywhere
  targetCpu: '#5b8cff',
  targetGpu: '#f5a524',
  targetRobot: '#a78bfa',
  targetFallback: '#6b7a90',
  // type
  fontBody: '"Segoe UI Variable Text", "Segoe UI", system-ui, -apple-system, "SF Pro Text", Roboto, sans-serif',
  fontMono: '"Cascadia Code", "SF Mono", ui-monospace, Consolas, monospace',
  fontSize: '13px',
  fontSizeSmall: '12px',
  fontSizeLarge: '15px',
  fontSizeStat: '22px',
  // space + shape
  space1: '4px',
  space2: '8px',
  space3: '12px',
  space4: '16px',
  radius: '8px',
  radiusSmall: '4px',
  gridRowHeight: 30, // px per layout row
} as const;

export const targetColor = (t: string): string =>
  t === 'cpu' ? tokens.targetCpu
  : t === 'gpu' ? tokens.targetGpu
  : t === 'robot' ? tokens.targetRobot
  : tokens.targetFallback;

/** Same colour at a given opacity (for chart area fills). */
export const alpha = (hex: string, a: number): string => {
  const n = parseInt(hex.slice(1), 16);
  return `rgba(${(n >> 16) & 255}, ${(n >> 8) & 255}, ${n & 255}, ${a})`;
};

const kebab = (s: string) => s.replace(/[A-Z0-9]+/g, (m) => '-' + m.toLowerCase());

/** Writes every token as a CSS variable on :root. */
export function applyTokens(root: HTMLElement = document.documentElement): void {
  for (const [k, v] of Object.entries(tokens)) {
    root.style.setProperty(`--q-${kebab(k)}`, typeof v === 'number' ? `${v}px` : v);
  }
}

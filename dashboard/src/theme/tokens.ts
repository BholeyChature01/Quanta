export const tokens = {
  bg: '#111844',
  panelBg: '#171e4c',
  raised: '#1e2656',
  slate: '#4b5694',
  panelBorder: 'rgba(234, 224, 207, 0.11)',
  grid: 'rgba(234, 224, 207, 0.06)',
  text: '#eae0cf',
  textMuted: '#aeb4c4',
  textFaint: '#7b8fb4',
  accent: '#eae0cf',
  accentSoft: 'rgba(234, 224, 207, 0.10)',
  ok: '#86c29b',
  warn: '#ee9f6e',
  bad: '#e8867f',
  okSoft: 'rgba(134, 194, 155, 0.13)',
  warnSoft: 'rgba(238, 159, 110, 0.13)',
  badSoft: 'rgba(232, 134, 127, 0.13)',
  hogBand: 'rgba(75, 86, 148, 0.30)',
  targetCpu: '#8da2c8',
  targetGpu: '#e2c27a',
  targetRobot: '#eae0cf',
  targetFallback: '#6e7799',
  fontBody: '"Segoe UI Variable Text", "Segoe UI", system-ui, -apple-system, "SF Pro Text", Roboto, sans-serif',
  fontMono: '"Cascadia Code", "SF Mono", ui-monospace, Consolas, monospace',
  fontSize: '13px',
  fontSizeSmall: '12px',
  fontSizeLarge: '15px',
  fontSizeStat: '30px',
  space1: '4px',
  space2: '8px',
  space3: '12px',
  space4: '16px',
  radius: '4px',
  radiusSmall: '2px',
  gridRowHeight: 30,
} as const;

export const targetColor = (t: string): string =>
  t === 'cpu' ? tokens.targetCpu
  : t === 'gpu' ? tokens.targetGpu
  : t === 'robot' ? tokens.targetRobot
  : tokens.targetFallback;

export const alpha = (hex: string, a: number): string => {
  const n = parseInt(hex.slice(1), 16);
  return `rgba(${(n >> 16) & 255}, ${(n >> 8) & 255}, ${n & 255}, ${a})`;
};

const kebab = (s: string) => s.replace(/[A-Z0-9]+/g, (m) => '-' + m.toLowerCase());

export function applyTokens(root: HTMLElement = document.documentElement): void {
  for (const [k, v] of Object.entries(tokens)) {
    root.style.setProperty(`--q-${kebab(k)}`, typeof v === 'number' ? `${v}px` : v);
  }
}

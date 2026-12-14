import { alpha } from '../theme/tokens';

/** Tiny trend line with a soft area fill (SVG; for a few hundred points per update). */
export function Spark({ values, color, min = 0, max }: { values: number[]; color: string; min?: number; max?: number }) {
  if (values.length < 2) return <svg className="q-spark" aria-hidden />;
  const hi = Math.max(max ?? -Infinity, ...values);
  const span = hi - min || 1;
  const pts = values.map((v, i) => `${((i / (values.length - 1)) * 100).toFixed(2)},${(25 - ((v - min) / span) * 23).toFixed(2)}`);
  return (
    <svg className="q-spark" viewBox="0 0 100 26" preserveAspectRatio="none" aria-hidden>
      <path d={`M0,26 L${pts.join(' L')} L100,26 Z`} fill={alpha(color, 0.16)} />
      <polyline points={pts.join(' ')} fill="none" stroke={color} strokeWidth="1.4" vectorEffect="non-scaling-stroke" />
    </svg>
  );
}

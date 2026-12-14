import defaults from '../../layouts/default.json';
import { PANEL_IDS } from '../panels/ids';

export interface LayoutCell { i: string; x: number; y: number; w: number; h: number }
export interface SavedLayout { items: LayoutCell[]; hidden: string[] }
interface KV { getItem(k: string): string | null; setItem(k: string, v: string): void }

// v3: default layout changed (v2: dark redesign, v3: taller Controls); older saved layouts are ignored once.
export const LAYOUT_KEY = 'quanta.layout.v3';

export const defaultLayout = (): SavedLayout => structuredClone(defaults as SavedLayout);

/** Validates layout JSON (export/import, localStorage). Returns null if anything is off. */
export function parseLayoutJson(text: string, ids: readonly string[] = PANEL_IDS): SavedLayout | null {
  let o: unknown;
  try {
    o = JSON.parse(text);
  } catch {
    return null;
  }
  if (!o || typeof o !== 'object' || Array.isArray(o)) return null;
  const { items, hidden } = o as Partial<SavedLayout>;
  if (!Array.isArray(items) || !Array.isArray(hidden)) return null;
  const num = (v: unknown) => typeof v === 'number' && Number.isFinite(v) && v >= 0 && v < 1000;
  const cells: LayoutCell[] = [];
  for (const c of items) {
    if (!c || !ids.includes(c.i) || ![c.x, c.y, c.w, c.h].every(num)) return null;
    cells.push({ i: c.i, x: c.x, y: c.y, w: c.w, h: c.h });
  }
  if (!hidden.every((h) => typeof h === 'string' && ids.includes(h))) return null;
  return { items: cells, hidden: [...hidden] };
}

/** Panels added to the app after a layout was saved get their default cell (below the rest). */
function withNewPanels(l: SavedLayout): SavedLayout {
  const known = new Set([...l.items.map((c) => c.i), ...l.hidden]);
  const bottom = l.items.reduce((m, c) => Math.max(m, c.y + c.h), 0);
  const added = defaultLayout().items.filter((c) => !known.has(c.i));
  const top = added.reduce((m, c) => Math.min(m, c.y), Infinity);
  return { items: [...l.items, ...added.map((c) => ({ ...c, y: c.y - top + bottom }))], hidden: l.hidden };
}

export function loadLayout(storage: KV): SavedLayout {
  const raw = storage.getItem(LAYOUT_KEY);
  const saved = raw && parseLayoutJson(raw);
  return saved ? withNewPanels(saved) : defaultLayout();
}

export function saveLayout(storage: KV, l: SavedLayout): void {
  storage.setItem(LAYOUT_KEY, JSON.stringify(l));
}

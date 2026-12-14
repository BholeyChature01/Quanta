import { describe, expect, it } from 'vitest';
import layout from '../../layouts/default.json';
import { registry } from './registry';
import { LAYOUT_KEY, loadLayout, parseLayoutJson, stackLayout, type SavedLayout } from '../layout/layoutStore';

describe('panel registry', () => {
  it('layout ids and registry ids match', () => {
    const inLayout = layout.items.map((i) => i.i).sort();
    expect(inLayout).toEqual(Object.keys(registry).sort());
  });
});

describe('layout store', () => {
  const mem = new Map<string, string>();
  const storage = {
    getItem: (k: string) => mem.get(k) ?? null,
    setItem: (k: string, v: string) => void mem.set(k, v),
  };
  it('falls back to the default layout when nothing or garbage is saved', () => {
    expect(loadLayout(storage).items.length).toBe(layout.items.length);
    mem.set(LAYOUT_KEY, '{nope');
    expect(loadLayout(storage).items.length).toBe(layout.items.length);
  });
  it('panels added after a layout was saved still appear (at their default place)', () => {
    const old: SavedLayout = { items: [{ i: 'controls', x: 0, y: 0, w: 3, h: 9 }], hidden: ['pipeline'] };
    mem.set(LAYOUT_KEY, JSON.stringify(old));
    const l = loadLayout(storage);
    expect(l.items.map((c) => c.i)).toContain('robot');
    expect(l.items.map((c) => c.i)).toContain('network');
    expect(l.items.map((c) => c.i)).not.toContain('pipeline'); // still hidden as the user chose
    expect(l.hidden).toEqual(['pipeline']);
  });
  it('import rejects unknown panel ids and bad shapes', () => {
    expect(parseLayoutJson('{"items":[{"i":"bogus","x":0,"y":0,"w":1,"h":1}],"hidden":[]}')).toBeNull();
    expect(parseLayoutJson('[]')).toBeNull();
    const good: SavedLayout = { items: [{ i: 'controls', x: 0, y: 0, w: 3, h: 4 }], hidden: ['pipeline'] };
    expect(parseLayoutJson(JSON.stringify(good))).toEqual(good);
  });
});

describe('narrow screens', () => {
  it('stacks panels full width in reading order (row, then column)', () => {
    const out = stackLayout([
      { i: 'b', x: 6, y: 0, w: 6, h: 3 },
      { i: 'c', x: 0, y: 5, w: 12, h: 2 },
      { i: 'a', x: 0, y: 0, w: 6, h: 4 },
    ]);
    expect(out).toEqual([
      { i: 'a', x: 0, y: 0, w: 12, h: 4 },
      { i: 'b', x: 0, y: 4, w: 12, h: 3 },
      { i: 'c', x: 0, y: 7, w: 12, h: 2 },
    ]);
  });

  it('puts the centre column first within a band of side-by-side panels', () => {
    const out = stackLayout([
      { i: 'left', x: 0, y: 0, w: 3, h: 10 },
      { i: 'mid', x: 3, y: 0, w: 6, h: 4 },
      { i: 'mid2', x: 3, y: 4, w: 6, h: 6 },
      { i: 'right', x: 9, y: 0, w: 3, h: 10 },
      { i: 'below', x: 0, y: 10, w: 12, h: 5 },
    ]);
    expect(out.map((c) => c.i)).toEqual(['mid', 'mid2', 'left', 'right', 'below']);
  });
});

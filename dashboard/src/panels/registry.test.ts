import { describe, expect, it } from 'vitest';
import layout from '../../layouts/default.json';
import { registry } from './registry';
import { LAYOUT_KEY, loadLayout, parseLayoutJson, type SavedLayout } from '../layout/layoutStore';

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

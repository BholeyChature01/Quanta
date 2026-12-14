import { useRef, useState } from 'react';
import ReactGridLayout, { useContainerWidth } from 'react-grid-layout';
import 'react-grid-layout/css/styles.css';
import 'react-resizable/css/styles.css';
import { PANEL_IDS, type PanelId } from '../panels/ids';
import { registry } from '../panels/registry';
import { tokens } from '../theme/tokens';
import { TopBar } from './TopBar';
import { defaultLayout, loadLayout, parseLayoutJson, saveLayout, stackLayout, type SavedLayout } from './layoutStore';

const NARROW_PX = 900; // below this the three columns stack into one

/** Draggable/resizable panel grid. Layout persists in localStorage and can be exported/imported. */
export function Grid() {
  const [layout, setLayoutState] = useState<SavedLayout>(() => loadLayout(localStorage));
  const { width, containerRef, mounted } = useContainerWidth();
  const file = useRef<HTMLInputElement>(null);
  const setLayout = (l: SavedLayout) => {
    setLayoutState(l);
    saveLayout(localStorage, l);
  };
  const visible = layout.items.filter((c) => !layout.hidden.includes(c.i));
  const narrow = width < NARROW_PX;
  const hidden = PANEL_IDS.filter((id) => layout.hidden.includes(id) || !layout.items.some((c) => c.i === id));

  const show = (id: PanelId) => {
    const items = layout.items.some((c) => c.i === id)
      ? layout.items
      : [...layout.items, { i: id, x: 0, y: 1000, ...registry[id].defaultSize }]; // y large = bottom
    setLayout({ items, hidden: layout.hidden.filter((h) => h !== id) });
  };
  const exportJson = () => {
    const blob = new Blob([JSON.stringify(layout, null, 2)], { type: 'application/json' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = 'quanta-layout.json';
    a.click();
    URL.revokeObjectURL(a.href);
  };
  const importJson = async (f: File | undefined) => {
    if (!f) return;
    const l = parseLayoutJson(await f.text());
    if (l) setLayout(l);
    else alert('Not a QUANTA layout file (unknown panel ids or bad shape).');
  };

  return (
    <div>
      <TopBar
        hidden={hidden}
        onShow={show}
        onExport={exportJson}
        onImport={() => file.current?.click()}
        onReset={() => setLayout(defaultLayout())}
      />
      <input ref={file} type="file" accept="application/json" hidden onChange={(e) => importJson(e.target.files?.[0])} />
      <main className="q-main">
        <div ref={containerRef}>
        {mounted && (
          <ReactGridLayout
            layout={narrow ? stackLayout(visible) : visible}
            width={width}
            gridConfig={{ cols: 12, rowHeight: tokens.gridRowHeight }}
            dragConfig={{ enabled: !narrow, handle: '.q-panel-head' }}
            onLayoutChange={(next) =>
              !narrow && setLayout({
                items: [
                  ...next.map(({ i, x, y, w, h }) => ({ i, x, y, w, h })),
                  ...layout.items.filter((c) => layout.hidden.includes(c.i)),
                ],
                hidden: layout.hidden,
              })
            }
          >
            {visible.map(({ i }) => {
              const def = registry[i as PanelId];
              const Panel = def.component;
              return (
                <section key={i} className="q-panel">
                  <header className="q-panel-head">
                    <span>{def.title}</span>
                    <button
                      className="q-panel-hide"
                      title="Hide panel"
                      onMouseDown={(e) => e.stopPropagation()}
                      onClick={() => setLayout({ ...layout, hidden: [...layout.hidden, i] })}
                    >
                      ×
                    </button>
                  </header>
                  <div className="q-panel-body">
                    <Panel />
                  </div>
                </section>
              );
            })}
          </ReactGridLayout>
        )}
        </div>
      </main>
    </div>
  );
}

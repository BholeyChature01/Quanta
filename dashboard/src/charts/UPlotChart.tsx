import { useEffect, useRef } from 'react';
import uPlot from 'uplot';
import 'uplot/dist/uPlot.min.css';

interface Props {
  /** Builds options for a given size; called again only when `configKey` changes. */
  options: (width: number, height: number) => uPlot.Options;
  data: uPlot.AlignedData;
  configKey: string;
}

/** Canvas chart that fills its parent; data updates use setData (no re-create). */
export function UPlotChart({ options, data, configKey }: Props) {
  const box = useRef<HTMLDivElement>(null);
  const plot = useRef<uPlot | null>(null);
  const latest = useRef(data);
  latest.current = data;

  useEffect(() => {
    const el = box.current;
    if (!el) return;
    // The legend (live values) sits under the canvas: give the canvas what is left.
    const fit = () => {
      const { width, height } = el.getBoundingClientRect();
      const legend = el.querySelector<HTMLElement>('.u-legend')?.offsetHeight ?? 0;
      plot.current?.setSize({ width: Math.max(50, width), height: Math.max(40, height - legend) });
    };
    const make = () => {
      plot.current?.destroy();
      const { width, height } = el.getBoundingClientRect();
      plot.current = new uPlot(options(Math.max(50, width), Math.max(50, height)), latest.current, el);
      fit();
    };
    make();
    const ro = new ResizeObserver(fit);
    ro.observe(el);
    return () => {
      ro.disconnect();
      plot.current?.destroy();
      plot.current = null;
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [configKey]);

  useEffect(() => {
    plot.current?.setData(data);
  }, [data]);

  return <div ref={box} className="q-chart" />;
}

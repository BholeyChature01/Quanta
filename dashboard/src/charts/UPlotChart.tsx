import { useEffect, useRef } from 'react';
import uPlot from 'uplot';
import 'uplot/dist/uPlot.min.css';

interface Props {
  options: (width: number, height: number) => uPlot.Options;
  data: uPlot.AlignedData;
  configKey: string;
}

export function UPlotChart({ options, data, configKey }: Props) {
  const box = useRef<HTMLDivElement>(null);
  const plot = useRef<uPlot | null>(null);
  const latest = useRef(data);
  latest.current = data;

  useEffect(() => {
    const el = box.current;
    if (!el) return;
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

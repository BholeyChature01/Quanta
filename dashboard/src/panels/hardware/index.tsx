import { useCallback } from 'react';
import type uPlot from 'uplot';
import { UPlotChart } from '../../charts/UPlotChart';
import { selectHw } from '../../data/selectors';
import { useDash } from '../../data/store';
import { axis, filled } from '../../charts/axes';
import { tokens } from '../../theme/tokens';

const show = (v: number | null | undefined, unit: string, d = 0) => (v == null ? '–' : `${v.toFixed(d)} ${unit}`);

export function HardwarePanel() {
  const hw = useDash(selectHw);
  const h = hw.latest;
  const opts = useCallback(
    (width: number, height: number): uPlot.Options => ({
      width, height, legend: { show: true },
      scales: { x: { time: false }, y: { range: [0, 100] } },
      axes: [axis(), axis('%', 40)],
      series: [{ label: 't (s)' }, filled('CPU', tokens.targetCpu), filled('GPU kernel busy', tokens.targetGpu)],
    }),
    [],
  );
  const throttled = h?.gpu_throttle?.length ? h.gpu_throttle : null;
  return (
    <div className="q-stack q-fill">
      <div className="q-kv">
        <span>CPU busy</span><span>{show(h?.cpu_util != null ? h.cpu_util * 100 : null, '%')}</span>
        <span>GPU kernel busy</span><span>{show(h?.gpu_util != null ? h.gpu_util * 100 : null, '%')}
          {hw.gpu_load_cap != null && h?.gpu_util != null && h.gpu_util > hw.gpu_load_cap && <span className="q-flag q-warn">over cap</span>}</span>
        <span>GPU temperature</span><span>{show(h?.gpu_temp_c, '°C')}</span>
        <span>SM clock</span><span>{show(h?.gpu_sm_clock_mhz, 'MHz')}</span>
        <span>GPU memory</span><span>{show(h?.gpu_mem_used_mb, '')}/ {show(h?.gpu_mem_total_mb, 'MB')}</span>
      </div>
      {throttled && <div className="q-pill q-pill-warn">GPU clocks limited: {throttled.join(', ')}</div>}
      <div className="q-muted">Kernel busy = share of time a kernel ran, not efficiency.</div>
      <UPlotChart configKey="hw" options={opts} data={[hw.t, hw.cpu, hw.gpu]} />
    </div>
  );
}

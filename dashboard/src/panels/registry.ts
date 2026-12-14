import type { FC } from 'react';
import { ControlsPanel } from './controls';
import { CrossoverPanel } from './crossover';
import { DemoPanel } from './demo';
import { EventsPanel } from './events';
import { HardwarePanel } from './hardware';
import type { PanelId } from './ids';
import { LatencyPanel } from './latency';
import { NetworkPanel } from './network';
import { OverviewPanel } from './overview';
import { PipelinePanel } from './pipeline';
import { PlacementPanel } from './placement';
import { RobotPanel } from './robot';

export interface PanelDef {
  title: string;
  component: FC;
  /** Grid units (12 columns, rows of tokens.gridRowHeight px) when re-added after hiding. */
  defaultSize: { w: number; h: number };
}

/** Every panel, by id. Adding a panel = one entry here + one in layouts/default.json. */
export const registry: Record<PanelId, PanelDef> = {
  overview: { title: 'Overview', component: OverviewPanel, defaultSize: { w: 12, h: 4 } },
  events: { title: 'Events', component: EventsPanel, defaultSize: { w: 4, h: 11 } },
  controls: { title: 'Controls', component: ControlsPanel, defaultSize: { w: 3, h: 9 } },
  placement: { title: 'Placement decision', component: PlacementPanel, defaultSize: { w: 5, h: 14 } },
  pipeline: { title: 'Pipeline', component: PipelinePanel, defaultSize: { w: 4, h: 4 } },
  hardware: { title: 'Hardware', component: HardwarePanel, defaultSize: { w: 4, h: 5 } },
  latency: { title: 'Latency timeline', component: LatencyPanel, defaultSize: { w: 7, h: 11 } },
  crossover: { title: 'Crossover curves', component: CrossoverPanel, defaultSize: { w: 5, h: 11 } },
  robot: { title: 'Robot', component: RobotPanel, defaultSize: { w: 6, h: 12 } },
  network: { title: 'Network', component: NetworkPanel, defaultSize: { w: 6, h: 12 } },
  demo: { title: 'Robot demo', component: DemoPanel, defaultSize: { w: 3, h: 10 } },
};

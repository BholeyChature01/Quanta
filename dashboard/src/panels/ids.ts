export const PANEL_IDS = ['overview', 'events', 'controls', 'placement', 'pipeline', 'hardware', 'latency', 'crossover', 'robot', 'network', 'demo'] as const;
export type PanelId = (typeof PANEL_IDS)[number];

// Engine -> dashboard events, mirroring protocol/PROTOCOL.md (protocol version 3).
export type Target = 'cpu' | 'gpu' | 'robot' | 'fallback';

export interface Config {
  frame_deadline_ms: number; safety_margin_ms: number; ema_alpha: number; rtt_window: number;
  rtt_percentile: number; hysteresis_gain: number; hysteresis_frames: number; watchdog_ms: number;
  gpu_load_cap: number; reserved_cpu_cores: number; max_kernel_ms: number; max_frame_kb: number;
  send_queue_depth: number; telemetry_hz: number;
}

export interface HelloEvent {
  type: 'hello'; t_ms: number; protocol: number; robot_port: number; commit: string; has_gpu: boolean;
  gpu_name: string | null; omp_threads: number; config: Config;
  workloads: { name: string; unit: string; size: number | null }[];
}
export interface StateEvent {
  type: 'state'; t_ms: number; running: boolean; policy: 'quanta' | 'gpu' | null; hog: boolean;
  elapsed_s: number;
}
export interface HwStatsEvent {
  type: 'hw_stats'; t_ms: number; cpu_util: number | null; gpu_util: number | null;
  gpu_temp_c: number | null; gpu_sm_clock_mhz: number | null; gpu_mem_used_mb: number | null;
  gpu_mem_total_mb: number | null; gpu_throttle: string[] | null;
}
/** null = not computable yet (e.g. link not measured: infinite network time). */
export interface Candidate {
  target: Target; t_send_ms: number | null; t_queue_ms: number; t_compute_ms: number;
  t_return_ms: number | null; t_total_ms: number | null; meets_deadline: boolean; overloaded: boolean;
}
export interface WorkloadPlacement {
  workload: string; size: number; scheduler_pick: Target; chosen: Target; candidates: Candidate[];
}
export interface PlacementEvent {
  type: 'placement'; t_ms: number; deadline_ms: number; margin_ms: number;
  workloads: WorkloadPlacement[];
}
export interface GroupStats {
  workload: string; target: Target; count: number; misses: number; fallbacks: number;
  errors: number; probes: number; p50_ms: number; p95_ms: number; max_ms: number;
  predicted_mean_ms: number;
}
export interface TaskStatsEvent {
  type: 'task_stats'; t_ms: number; window_ms: number; groups: GroupStats[];
  targets: { target: Target; queued_ms: number }[];
}
export interface ModelEvent {
  type: 'model'; t_ms: number;
  entries: { workload: string; target: Target; alpha_ms: number; beta_ms: number; scale: number }[];
}
export interface ModeChangedEvent {
  type: 'mode_changed'; t_ms: number; what: 'demo' | 'hog' | 'net' | 'policy'; on: boolean; reason: string;
}
export type RobotMode = 'Offload' | 'Local' | 'SafeStop';
/** Who places the robot's task: QUANTA, or a Phase 4 baseline. */
export type RobotPolicy = 'quanta' | 'local' | 'offload';
export interface RobotStatsEvent {
  type: 'robot_stats'; t_ms: number; enabled: boolean; port: number; connected: boolean;
  policy: RobotPolicy;
  name: string | null; peer: string | null; mode: RobotMode | null; obstacle: boolean | null;
  /** What the robot follows now / what the engine decided. */
  robot_placement: Target | null; placement: Target | null;
  local_ms: number | null; last_offload_ms: number | null;
  frames: number; probes: number; sensors: number; commands: number; bad_frames: number;
  frames_replaced: number; refused: number; decode_errors: number;
  proc_ms_p50: number | null; proc_ms_max: number | null;
  decision: { deadline_ms: number; scheduler_pick: Target; candidates: Candidate[] } | null;
}
export interface NetFault { delay_ms: number; jitter_ms: number; drop: number; cut: boolean }
export interface NetStatsEvent {
  type: 'net_stats'; t_ms: number; connected: boolean; rtt_p50_ms: number | null;
  rtt_p95_ms: number | null; rtt_samples: number; bandwidth_mb_s: number | null;
  bandwidth_measured: boolean; pings: number; pongs: number; dropped_in: number;
  dropped_out: number; fault: NetFault;
}
export interface RobotLogEvent { type: 'robot_log'; t_ms: number; message: string }
export interface DemoSummaryEvent {
  type: 'demo_summary'; t_ms: number; policy: string; tasks: number; misses: number;
  fallbacks: number; errors: number; latency_p50_ms: number; latency_p95_ms: number;
  latency_p99_ms: number; decision_us_p50: number; decision_us_p99: number;
  hog_max_kernel_ms: number;
}
export interface ErrorEvent { type: 'error'; t_ms: number | null; message: string }
export interface EngineExitEvent {
  type: 'engine_exit'; t_ms: null; code: number | null; signal: string | null;
}

export type EngineEvent =
  | HelloEvent | StateEvent | HwStatsEvent | PlacementEvent | TaskStatsEvent | ModelEvent
  | ModeChangedEvent | DemoSummaryEvent | ErrorEvent | EngineExitEvent | RobotStatsEvent
  | NetStatsEvent | RobotLogEvent;

/** Browser -> engine commands (validated again by the CLI). */
export type Command =
  | { cmd: 'start'; policy?: 'quanta' | 'gpu'; seconds?: number }
  | { cmd: 'stop' }
  | { cmd: 'hog'; on: boolean }
  | ({ cmd: 'net' } & Partial<NetFault>)
  | { cmd: 'policy'; robot: RobotPolicy };

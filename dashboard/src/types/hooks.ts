import type { TelemetryData } from './telemetry';

// ─── useTelemetry ────────────────────────────────────────────────────────────

export type ConnectionStatus = 'connecting' | 'connected' | 'disconnected';

export interface TelemetryState {
  data: TelemetryData;
  status: ConnectionStatus;
  lastUpdate: number | null;
  /** Frames received since last mount */
  frameCount: number;
  /** Bumped on the first frame after each (re)connect; 0 until connected. */
  connectionCount: number;
}

// ─── useConsoleLogs ──────────────────────────────────────────────────────────

export interface LogEntry {
  /** Device uptime in milliseconds when the line was flushed (from millis()). */
  ms: number;
  /** Unix epoch seconds (UTC).  0 until SNTP syncs. */
  epoch: number;
  /** Log message text (may include a trailing newline). */
  text: string;
  /** Number of the console command that logged the line; 0 = none. */
  cmd: number;
  /** Counts every line the board logged since boot, from 1. */
  seq: number;
  /** True when the board cut the line because it was too long. */
  cut: boolean;
  /** Lines the board dropped just before this one, when there were any. */
  lost?: number;
}

// ─── useCommandList ──────────────────────────────────────────────────────────

/** One console command the device accepts from the dashboard. */
export interface ConsoleCommand {
  /** Command as typed, e.g. 'set cooling fan'. */
  name: string;
  /** One-line description from the firmware command table. */
  help: string;
}

// ─── useFaultHistory ─────────────────────────────────────────────────────────

import type { FaultRecord } from './faultHistory';

export interface FaultHistoryState {
  faults:  FaultRecord[];
  loading: boolean;
}

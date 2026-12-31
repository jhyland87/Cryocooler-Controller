import type { ComponentChildren } from 'preact';
import type { DataPoint, TelemetryData } from './telemetry';
import type { FaultRecord } from './faultHistory';
import type { ConnectionStatus, ConsoleCommand, LogEntry } from './hooks';
import type { AxisScale } from '../utils/axisScale';

// ─── App ─────────────────────────────────────────────────────────────────────

/** The commanded value a tile shows under its reading. */
export interface TileTarget {
  key:  string;
  unit: string;
  dp:   number;
  /** Multiplier from the telemetry value to the shown one; default 1. */
  scale?: number;
  /** Field holding progress toward the target, 0-100; draws a bar when set. */
  progressKey?: string;
  /** Treat a value of 0 as "no target" (an output that is simply off). */
  zeroMeansNone?: boolean;
}

export interface TileConfig {
  label: string;
  key:   string;
  unit:  string;
  dp:    number;
  color: string;
  /** Y-axis rule for the tile's trend line. */
  scale?: AxisScale;
  /** Commanded value ("Set …") shown with the reading, when the tile has one. */
  target?: TileTarget;
  /** What the reading is and how to read it, shown from the tile's help button. */
  help: string;
}

/** A titled set of Quick Read tiles. */
export interface TileGroup {
  title: string;
  tiles: TileConfig[];
}

// ─── Charts and events ──────────────────────────────────────────────────────

/** A chart line fed from one history key. */
export interface SeriesSource {
  label: string;
  key:   string;
  color: string;
}

/** Lines sharing one unit, drawn on one chart. */
export interface ChartGroup {
  title:   string;
  unit:    string;
  sources: SeriesSource[];
  /** Y-axis rule for the chart. */
  scale?:  AxisScale;
}

/** An entry of the events list. */
export interface DashboardEvent {
  /** Epoch ms; null when the device clock and boot time are both unknown. */
  t:    number | null;
  kind: 'state' | 'fault' | 'cleared';
  text: string;
}

// ─── QuickRead ───────────────────────────────────────────────────────────────

export interface QuickReadProps {
  groups:   TileGroup[];
  data:     TelemetryData;
  /** History points for a tile key, drawn behind the value; empty = no trend. */
  trend:    (key: string) => DataPoint[];
  /** Trailing window the trend covers (ms); undefined = all the points given. */
  windowMs?: number;
  /** Current time (ms), the right edge of the trends. */
  nowMs:    number;
  loading?: boolean;
}

// ─── Header ──────────────────────────────────────────────────────────────────

export interface HeaderProps {
  connectionStatus:  ConnectionStatus;
  stateName:         string;
  statusText:        string;
  onDuration:        string;
  timeInState:       string;
  cooldownPct:       number | undefined;
  frameCount:        number;
  /** Network group of the latest frame, for the header network menu. */
  network:           TelemetryData['network'];
  loading?:          boolean;
  /** Ends the dashboard session; the button shows only when this is set. */
  onLogout?:         () => void;
  /** True when chart lines are drawn as smooth curves. */
  smoothCharts:      boolean;
  onToggleSmoothCharts: () => void;
}

// ─── HeaderNetwork ───────────────────────────────────────────────────────────

export interface HeaderNetworkProps {
  network: TelemetryData['network'];
}

// ─── CollapsiblePanel ────────────────────────────────────────────────────────

export interface CollapsiblePanelProps {
  title: string;
  defaultExpanded?: boolean;
  expanded?: boolean;
  /** Controls shown at the right of the title bar; clicking them does not collapse the panel. */
  actions?: ComponentChildren;
  children: ComponentChildren;
}

// ─── ErrorBoundary ───────────────────────────────────────────────────────────

export interface ErrorBoundaryProps {
  children: ComponentChildren;
}

export interface ErrorBoundaryState {
  hasError: boolean;
  error: Error | null;
  componentStack: string;
}

// ─── SparkCard ───────────────────────────────────────────────────────────────

export interface SparkCardProps {
  label: string;
  data:  DataPoint[];
  color: string;
  unit:  string;
  dp?:   number;
  /** Y-axis rule for the sparkline; none = fit the data. */
  scale?: AxisScale;
  gauge?: {
    max?:       number;
    warnAbove?: number;
  };
}

// ─── MultiSparkCard ──────────────────────────────────────────────────────────

export interface SeriesConfig {
  label: string;
  data:  DataPoint[];
  color: string;
}

export interface MultiSparkCardProps {
  label:  string;
  series: SeriesConfig[];
  unit:   string;
  dp?:    number;
  /** Y-axis rule applied to each sparkline; none = fit the data. */
  scale?: AxisScale;
}

// ─── TelemetryLineChart ──────────────────────────────────────────────────────

export interface ChartSeries {
  label:   string;
  data:    DataPoint[];
  color:   string;
  dashed?: boolean;
}

/** A horizontal time range to highlight on a TelemetryLineChart. */
export interface ChartOverlay {
  /** Period start, epoch ms. */
  start:  number;
  /** Period end, epoch ms. `null` = ongoing (clipped to current xMax). */
  end:    number | null;
  /** Short label rendered at the top of the band. */
  label:  string;
  /** Optional band tint. Defaults to a neutral gray. */
  color?: string;
  /** Draw a single line at `start` instead of a band. */
  marker?: boolean;
}

export interface TelemetryLineChartProps {
  title:     string;
  series:    ChartSeries[];
  yAxis?: {
    min?: number;
    max?: number;
  };
  overlays?: ChartOverlay[];
  /** Trailing window shown on the x-axis (ms); undefined = all the data given. */
  windowMs?: number;
  /** Current time (ms), the right edge of the x-axis. */
  nowMs: number;
  /** Unit of every series, shown on the y-axis. */
  unit: string;
  /** Zero and minimum-span rule for the y-axis; none = fit the data. */
  scale?: AxisScale;
  /** Plot height in px. */
  height?: number;
}

// ─── HistoryRangeToggle ──────────────────────────────────────────────────────

/** Chart time range: trailing 2 min, 30 min, 4 h, or the whole history. */
export type HistoryRangeId = '2m' | '30m' | '4h' | 'all';

export interface HistoryRangeToggleProps {
  value:    HistoryRangeId;
  onChange: (next: HistoryRangeId) => void;
  /** Time covered by the history held (ms); 0 hides the caption. */
  spanMs:   number;
}

// ─── VibrationWave ───────────────────────────────────────────────────────────

export interface VibrationWaveProps {
  accelMag: DataPoint[];
  freqHz: DataPoint[];
}

// ─── Chart wrappers ──────────────────────────────────────────────────────────

export interface TemperatureChartProps {
  actualC:   DataPoint[];
  ambientC:  DataPoint[];
  targetC:   DataPoint[];
  overlays?: ChartOverlay[];
  windowMs?: number;
  nowMs:     number;
  height?:   number;
}

export interface CoolingChartProps {
  fanSpeed:    DataPoint[];
  coolantTemp: DataPoint[];
  flowRate:    DataPoint[];
  overlays?:   ChartOverlay[];
  windowMs?:   number;
  nowMs:       number;
  /** Height of each of the three plots. */
  height?:     number;
}

// ─── Sparkline panels ────────────────────────────────────────────────────────

export interface AccelSparklinesProps {
  accelX:   DataPoint[];
  accelY:   DataPoint[];
  accelZ:   DataPoint[];
  accelMag: DataPoint[];
  freqHz:   DataPoint[];
  motion:   number | undefined;
}

export interface SystemSparklinesProps {
  cpuUsage:   DataPoint[];
  heapUsage:  DataPoint[];
  psramUsage: DataPoint[];
}

// ─── ConsoleLog ──────────────────────────────────────────────────────────────

export interface ConsoleLogProps {
  entries:  LogEntry[];
  onClear:  () => void;
  /** Stretch the terminal to the parent's height. */
  fill?:    boolean;
  loading?: boolean;
  /** Sends a command line to the device; returns false if it could not be sent. */
  onSend:   (line: string) => boolean;
  /** False while the device is unreachable, which disables the input. */
  connected: boolean;
  /** Commands offered by autocomplete, sorted by name. */
  commands: ConsoleCommand[];
}

// ─── CommandButtons ──────────────────────────────────────────────────────────

/** One button that sends a fixed console command. */
export interface CommandAction {
  label:     string;
  /** Command line as typed on the console, e.g. 'clear fault'. */
  command:   string;
  /** Ask for a second click before sending. */
  confirm?:  boolean;
  color?:    'inherit' | 'success' | 'warning' | 'error';
  disabled?: boolean;
}

export interface CommandButtonsProps {
  actions:   CommandAction[];
  /** Sends a command line to the device; returns false if it could not be sent. */
  onSend:    (line: string) => boolean;
  /** False while the device is unreachable, which disables the buttons. */
  connected: boolean;
}

// ─── FaultHistoryPanel ───────────────────────────────────────────────────────

export interface FaultHistoryPanelProps {
  faults:  FaultRecord[];
  loading: boolean;
}

// ─── Navigation and views ────────────────────────────────────────────────────

/** Page of the dashboard, named as in the URL hash. */
export type ViewId = 'overview' | 'thermal' | 'power' | 'cooling' | 'vibration' | 'system' | 'console';

export interface NavProps {
  view: ViewId;
}

/** What App hands to every view. */
export interface ViewProps {
  data:          TelemetryData;
  loading:       boolean;
  /** Line-chart points for a history key over the selected range. */
  series:        (key: string) => DataPoint[];
  /** Latest points for a sparkline. */
  recent:        (key: string) => DataPoint[];
  /** Range points at tile resolution. */
  tileTrend:     (key: string) => DataPoint[];
  windowMs:      number | undefined;
  /** Current time (ms); ticks every second, with or without data. */
  nowMs:         number;
  faultOverlays: ChartOverlay[];
  /** Fault bands plus state-change markers. */
  temperatureOverlays: ChartOverlay[];
  /** State changes and faults, newest first. */
  events:        DashboardEvent[];
  faults:        FaultRecord[];
  faultsLoading: boolean;
  logs:          LogEntry[];
  clearLogs:     () => void;
  /** Sends a console command line; returns false if it could not be sent. */
  sendCommand:   (line: string) => boolean;
  /** True while frames are arriving from the device. */
  connected:     boolean;
  /** Console commands the device accepts, for autocomplete. */
  commands:      ConsoleCommand[];
}

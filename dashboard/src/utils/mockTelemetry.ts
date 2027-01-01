/**
 * @file mockTelemetry.ts
 * @brief Generated telemetry, history, logs and faults for running with no board.
 *
 * Dev server only (`?mock`); loaded with a dynamic import behind __DEV_SERVER__
 * so it stays out of the firmware bundle. Times are device uptime (ms).
 */

import { cryocooler } from '../generated/telemetry';
import { HISTORY_KEYS, STATE_NAMES } from '../config/dashboard';
import { getField, type TelemetryData } from '../types/telemetry';
import type { FaultHistoryMessage } from '../types/faultHistory';
import type { LogEntry } from '../types/hooks';

// ─── Simulated run ────────────────────────────────────────────────────────────

/** Device uptime when the page loads: just before CoarseCooldown ends. */
export const MOCK_START_MS = 1_830_000;

/** Wall-clock time of the simulated boot. */
const BOOT_EPOCH_MS = Date.now() - MOCK_START_MS;

const AMBIENT_C = 21.85;
const SETPOINT_C = -195.15;

/** State id and the uptime (s) it starts at. */
const SCHEDULE: readonly [number, number][] = [
  [0, 0], [1, 10], [2, 60], [3, 1860], [4, 1920], [5, 1945], [6, 2005], [7, 2065],
];

/** The coolant temperature drops out for 20 s of every 3 min. */
const DROPOUT_PERIOD_S = 180;
const DROPOUT_FROM_S = 50;
const DROPOUT_TO_S = 70;

/** A log line besides the state changes, this often (s). */
const LOG_PERIOD_S = 15;

/** Slow sine with a period in seconds, in the range -1..1. */
function wave(seconds: number, periodS: number): number {
  return Math.sin(seconds * ((2 * Math.PI) / periodS));
}

/** Straight line from `from` to `to` as `s` goes from `start` to `end`. */
function ramp(s: number, start: number, end: number, from: number, to: number): number {
  return from + (to - from) * Math.min(1, Math.max(0, (s - start) / (end - start)));
}

/** Cold head temperature (°C) without noise. */
function temperature(s: number): number {
  if (s < 60) return AMBIENT_C;
  if (s < 1860) return -199 + (AMBIENT_C + 199) * Math.exp(-(s - 60) / 600);
  if (s < 1920) return ramp(s, 1860, 1920, -188, -198.5);
  return ramp(s, 1920, 1945, -198.5, SETPOINT_C) + 0.15 * wave(s, 23);
}

function stateAt(s: number): [number, number] {
  return SCHEDULE.reduce((current, entry) => (s >= entry[1] ? entry : current), SCHEDULE[0]);
}

function formatDuration(totalS: number): string {
  const pad = (value: number) => String(Math.floor(value)).padStart(2, '0');
  return `${pad(totalS / 3600)}:${pad((totalS / 60) % 60)}:${pad(totalS % 60)}`;
}

/**
 * Build one telemetry frame for the simulated cooldown.
 *
 * @param uptimeMs  Simulated device uptime.
 * @returns A frame with every group the dashboard displays.
 * @example
 * mockFrame(MOCK_START_MS).state?.name; // 'CoarseCooldown'
 */
export function mockFrame(uptimeMs: number): TelemetryData {
  const s = Math.floor(uptimeMs / 1000);
  const [stateId, sinceS] = stateAt(s);
  const tempC = temperature(s);
  const driving = stateId >= 2 && stateId <= 7;
  const coolantOnline = s % DROPOUT_PERIOD_S < DROPOUT_FROM_S || s % DROPOUT_PERIOD_S >= DROPOUT_TO_S;

  const drive = driving ? Math.min(1, (AMBIENT_C - tempC) / (AMBIENT_C - SETPOINT_C)) : 0;
  const volts = driving ? 6 + 16 * drive + 0.2 * wave(s, 40) : 0;
  const amps = driving ? 1.5 + 2 * drive + 0.05 * wave(s, 13) : 0;
  const powerFactor = 0.8 + 0.05 * wave(s, 29);
  const systemVolts = 12.05 + 0.03 * wave(s, 25);
  const systemAmps = 0.6 + drive + 0.1 * wave(s, 17);
  const logStep = Math.max(sinceS, Math.floor(s / LOG_PERIOD_S) * LOG_PERIOD_S);

  return {
    state: { id: stateId, name: STATE_NAMES[stateId], status_text: 'Simulated data, no board' },
    status: { on_duration_ms: uptimeMs, on_duration: formatDuration(s), time_in_state: formatDuration(s - sinceS), backoff_count: 0 },
    cold_head: {
      temp_c: tempC,
      ambient_temp_c: AMBIENT_C + 0.3 * wave(s, 90),
      cooling_rate: (temperature(s - 5) - temperature(s)) * 12,
      cooldown_pct: ((AMBIENT_C - tempC) / (AMBIENT_C - SETPOINT_C)) * 100,
      voltage_v: volts,
      current_a: amps,
      target_temp_c: SETPOINT_C,
    },
    amplifier: {
      voltage_v: volts,
      current_a: amps,
      power_w: volts * amps,
      active_power_w: volts * amps * powerFactor,
      power_factor: powerFactor,
      back_emf_v: volts * 0.85,
      commanded_voltage_v: volts,
    },
    system: {
      voltage_v: systemVolts,
      current_a: systemAmps,
      power_w: systemVolts * systemAmps,
      cpu_usage_percent: 28 + 10 * wave(s, 11),
      cpu_freq_mhz: 240,
      heap_usage_percent: 41 + 3 * wave(s, 31),
      psram_usage_percent: 12 + 2 * wave(s, 47),
      total_heap_bytes: 327_680,
      total_psram_bytes: 8_388_608,
      uptime_ms: uptimeMs,
      num_cores: 2,
    },
    imu: {
      roll_deg: 0.4,
      pitch_deg: -0.2,
      yaw_deg: 0,
      accel_mag: 9.81 + 0.4 * Math.abs(wave(s, 3)),
      motion: 0,
      temp_c: 31,
      x: 0.3 * wave(s, 7),
      y: 0.2 * wave(s, 5),
      z: 9.81 + 0.3 * wave(s, 4),
      freq_hz: driving ? 60 + 0.2 * wave(s, 9) : undefined,
      vib_x_rms: driving ? 0.6 + 0.1 * wave(s, 7) : 0.02,
      vib_y_rms: driving ? 0.4 + 0.1 * wave(s, 5) : 0.02,
      vib_z_rms: driving ? 2.5 + 0.3 * wave(s, 4) : 0.03,
    },
    cooling: {
      status: 1,
      pump_on: 1,
      temp_c: coolantOnline ? 26 + 2 * wave(s, 120) : undefined,
      flow_rate_lpm: 1.8 + 0.1 * wave(s, 19),
      fan_speed: 40 + 10 * wave(s, 60),
      fan_rpm: Math.round(1800 + 100 * wave(s, 60)),
      pump_speed: 70,
      pump_rpm: 3200,
    },
    compressor: { status: driving ? 1 : 0 },
    relay: { compressor_state: driving ? 1 : 0, amplifier_state: driving ? 1 : 0 },
    indicator: { fault: stateId >= 2 && stateId <= 5 ? 1 : 0, ready: stateId >= 3 ? 1 : 0 },
    faults: { count_10m: 0, count_30m: 0, count_60m: 1 },
    firmware: { version: 'mock', build_date: 'mock build' },
    network: { hostname: 'cryocooler', ip: '192.0.2.42', ssid: 'MockNet', rssi_dbm: -58, connected: true },
    score: { cooling: { fan_speed: 1, coolant_temp: 0.94, coolant_flow: 0.97, worst: 0.94 } },
    mod: Object.fromEntries(
      ['hardware', 'sysinfo', 'imu', 'cooling', 'dashboard', 'cold_head', 'indicator', 'state_machine', 'telemetry']
        .map((name) => [name, { init: 'success', service: name === 'indicator' ? 'skipped' : 'ok' }]),
    ),
    log_epoch: Math.floor((BOOT_EPOCH_MS + logStep * 1000) / 1000),
  };
}

// ─── HTTP endpoints ───────────────────────────────────────────────────────────

/** The GET /api/history body: everything before the page loaded. */
function historyBody(): Uint8Array {
  const count = MOCK_START_MS / 1000;
  const channels = HISTORY_KEYS.filter((key) => key !== 'state.id');
  const parts = [cryocooler.RunHistoryHeader.encodeDelimited({ bootId: 1, channels: [...channels], endSeq: count }).finish()];
  for (let seq = 0; seq < count; seq += 1) {
    const frame = mockFrame(seq * 1000);
    const values = channels.map((key) => {
      const value = getField(frame, key);
      return typeof value === 'number' ? value : NaN;
    });
    parts.push(cryocooler.HistorySample.encodeDelimited({ seq, uptimeMs: seq * 1000, stateId: frame.state?.id, values }).finish());
  }

  const body = new Uint8Array(parts.reduce((total, part) => total + part.length, 0));
  let offset = 0;
  for (const part of parts) {
    body.set(part, offset);
    offset += part.length;
  }
  return body;
}

/** Lines the mock board keeps, like logger::CAPACITY. */
const LOG_CAPACITY = 64;

/** When the mock commands were typed: shortly before the page loaded. */
const COMMANDS_S = Math.floor((Date.now() - BOOT_EPOCH_MS) / 1000) - 100;

/** The newest log lines: state changes, a periodic reading and two commands. */
function logs(): LogEntry[] {
  const nowS = Math.floor((Date.now() - BOOT_EPOCH_MS) / 1000);
  const line = (s: number, text: string, cmd = 0, cut = false) => ({ s, text, cmd, cut });
  const lines = SCHEDULE.map(([id, s]) => line(s, `State -> ${STATE_NAMES[id]}`));
  for (let s = 0; s <= nowS; s += LOG_PERIOD_S) {
    lines.push(line(s, `Cold head ${temperature(s).toFixed(2)} C`));
  }
  // Two commands with their replies, the second split by an unrelated line, and a line cut short.
  lines.push(
    line(COMMANDS_S - 100, '[commands] Received > set cooling fan 50%', 1),
    line(COMMANDS_S - 100, '[OK] Fan set to 50 %', 1),
    line(COMMANDS_S, '[commands] Received > show wifi status', 2),
    line(COMMANDS_S, 'WiFi: connected', 2),
    line(COMMANDS_S, '[dashboard] client connected'),
    line(COMMANDS_S, 'RSSI: -52 dBm', 2),
    line(COMMANDS_S + 50, `[cooling] LUT ${'ch0: row 3 duty=128 tempC=31.2; '.repeat(4)}`.slice(0, 127), 0, true),
  );
  // Numbered from boot, so a line keeps its number from one fetch to the next.
  return lines
    .filter((entry) => entry.s >= 0 && entry.s <= nowS)
    .sort((a, b) => a.s - b.s)
    .map((entry, index): LogEntry => ({
      ms: entry.s * 1000, epoch: Math.floor((BOOT_EPOCH_MS + entry.s * 1000) / 1000),
      text: entry.text, cmd: entry.cmd, seq: index + 1, cut: entry.cut,
    }))
    .slice(-LOG_CAPACITY);
}

/** One cleared fault from shortly after boot. */
function faultHistory(): FaultHistoryMessage {
  const epoch = (ms: number) => Math.floor((BOOT_EPOCH_MS + ms) / 1000);
  return {
    type: 'fault_history',
    version: 1,
    records: [{
      reason: 'LowSystemVoltage', reason_mask: 8,
      entered_ms: 20_000, entered_epoch: epoch(20_000),
      cleared_ms: 45_000, cleared_epoch: epoch(45_000),
      cleared_by: 'clearFault', active: false,
    }],
  };
}

/** Answer a device HTTP request from the simulation. */
/** A few commands so autocomplete has something to offer without a board. */
const MOCK_COMMANDS = [
  { name: 'help',            help: 'List available commands' },
  { name: 'start',           help: 'Begin the cooldown process (from Off or Idle)' },
  { name: 'stop',            help: 'Abort the process and return to Idle' },
  { name: 'show status',     help: 'Print current state and running flag' },
  { name: 'show summary',    help: 'Print a full snapshot of all system values' },
  { name: 'set cooling fan', help: 'Set cooling fan duty or speed' },
  { name: 'set cooling pump', help: 'Set cooling pump duty or speed' },
];

export function mockResponse(path: string): Response {
  if (path.startsWith('/api/history')) return new Response(historyBody().buffer as ArrayBuffer);
  if (path === '/api/fault-history') return Response.json(faultHistory());
  if (path === '/api/telemetry') return Response.json({ logs: logs() });
  if (path === '/api/session') return Response.json({ passwordSet: false });
  if (path === '/api/commands') return Response.json(MOCK_COMMANDS);
  return new Response(null, { status: 404 });
}

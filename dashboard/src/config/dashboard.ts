/**
 * @file dashboard.ts
 * @brief History keys, resolutions, Quick Read tiles and chart series.
 */

import { colors } from '../theme/theme';
import type { ChartGroup, TileGroup } from '../types/components';
import {
  AMPS_SCALE, COOL_RATE_SCALE, POWER_FACTOR_SCALE, RPM_SCALE, TEMPERATURE_SCALE, VOLTS_SCALE, WATTS_SCALE,
} from '../utils/axisScale';

// ─── History buffer keys ──────────────────────────────────────────────────────

export const HISTORY_KEYS = [
  'cold_head.temp_c',
  'cold_head.ambient_temp_c',
  'cold_head.target_temp_c',
  'cold_head.voltage_v',
  'cold_head.current_a',
  'amplifier.power_w',
  'amplifier.active_power_w',
  'amplifier.power_factor',
  'amplifier.back_emf_v',
  'system.voltage_v',
  'system.current_a',
  'cooling.fan_speed',
  'cooling.temp_c',
  'cooling.flow_rate_lpm',
  'imu.x',
  'imu.y',
  'imu.z',
  'imu.accel_mag',
  'imu.freq_hz',
  'system.cpu_usage_percent',
  'system.heap_usage_percent',
  'system.psram_usage_percent',
  'cold_head.cooling_rate',
  'cold_head.cooldown_pct',
  'cold_head.delta_below_ambient_c',
  'amplifier.voltage_v',
  'amplifier.current_a',
  'system.power_w',
  'imu.roll_deg',
  'imu.pitch_deg',
  'imu.yaw_deg',
  'imu.temp_c',
  'cooling.fan_rpm',
  'cooling.pump_speed',
  'cooling.pump_rpm',
  'network.rssi_dbm',
  'state.id',
] as const;

// ─── State machine ────────────────────────────────────────────────────────────

/** State names by id, from STATE_MACHINE_STATES in include/state_machine.h. */
export const STATE_NAMES: Readonly<Record<number, string>> = {
  [-1]: 'Off', 0: 'Initialize', 1: 'Idle', 2: 'CoarseCooldown', 3: 'FineCooldown', 4: 'Overshoot',
  5: 'Settle', 6: 'Baseline', 7: 'Operating', 8: 'Shutdown', 9: 'Delay', 127: 'Fault',
};

/** Normal cooldown path, in order. Overshoot can be skipped. */
export const STATE_PATH: readonly number[] = [0, 1, 2, 3, 4, 5, 6, 7];

export const FAULT_STATE_ID = 127;

/** cooling.fan_speed is the commanded PWM duty, 0-255. */
export const FAN_DUTY_TO_PERCENT = 100 / 255;

/** Bucket limit for line charts (≤ 2 points per bucket, about one per pixel). */
export const CHART_BUCKETS = 600;

/** Bucket limit for the Quick Read tile trends (tiles are about 100 px wide). */
export const TILE_BUCKETS = 60;

/** Time shown in sparklines. */
export const SPARK_WINDOW_MS = 100_000;

// ─── Quick-read tile data ─────────────────────────────────────────────────────

/** Line / tile colours shared by the Quick Read tiles and the power charts. */
const POWER_COLORS = {
  cryoVolts:       colors.chart.blue,
  cryoAmps:        colors.chart.orange,
  cryoWatts:       colors.chart.aqua,
  cryoVoltAmps:    colors.chart.yellow,
  cryoPowerFactor: colors.chart.violet,
  cryoBackEmf:     colors.chart.magenta,
  systemVolts:     colors.chart.blue,
  systemAmps:      colors.chart.orange,
  systemWatts:     colors.chart.aqua,
};

/** One chart per unit. */
export const CRYO_POWER_CHARTS: ChartGroup[] = [
  { title: 'Voltage', unit: 'V', scale: VOLTS_SCALE, sources: [
    { label: 'Volts',    key: 'cold_head.voltage_v',  color: POWER_COLORS.cryoVolts },
    { label: 'Back-EMF', key: 'amplifier.back_emf_v', color: POWER_COLORS.cryoBackEmf },
  ] },
  { title: 'Current', unit: 'A', scale: AMPS_SCALE, sources: [
    { label: 'Amps', key: 'cold_head.current_a', color: POWER_COLORS.cryoAmps },
  ] },
  { title: 'Power', unit: 'W / VA', scale: WATTS_SCALE, sources: [
    { label: 'Watts', key: 'amplifier.active_power_w', color: POWER_COLORS.cryoWatts },
    { label: 'VA',    key: 'amplifier.power_w',        color: POWER_COLORS.cryoVoltAmps },
  ] },
];

export const SYSTEM_POWER_CHARTS: ChartGroup[] = [
  { title: 'Voltage', unit: 'V', scale: VOLTS_SCALE, sources: [{ label: 'Volts', key: 'system.voltage_v', color: POWER_COLORS.systemVolts }] },
  { title: 'Current', unit: 'A', scale: AMPS_SCALE, sources: [{ label: 'Amps',  key: 'system.current_a', color: POWER_COLORS.systemAmps }] },
  { title: 'Power',   unit: 'W', scale: WATTS_SCALE, sources: [{ label: 'Watts', key: 'system.power_w',   color: POWER_COLORS.systemWatts }] },
];

export const TILE_GROUPS: TileGroup[] = [
  {
    title: 'Temperature',
    tiles: [
      {
        label: 'Cold Head', key: 'cold_head.temp_c', unit: '°C', dp: 2, color: colors.chart.blue, scale: TEMPERATURE_SCALE,
        target: { key: 'cold_head.target_temp_c', unit: '°C', dp: 1, progressKey: 'cold_head.cooldown_pct' },
      },
      { label: 'Ambient',   key: 'cold_head.ambient_temp_c', unit: '°C',     dp: 2, color: colors.chart.orange, scale: TEMPERATURE_SCALE },
      { label: 'Cool Rate', key: 'cold_head.cooling_rate',   unit: '°C/min', dp: 3, color: colors.chart.violet, scale: COOL_RATE_SCALE },
    ],
  },
  {
    title: 'Cryocooler',
    tiles: [
      {
        label: 'Volts', key: 'cold_head.voltage_v', unit: 'V', dp: 2, color: POWER_COLORS.cryoVolts, scale: VOLTS_SCALE,
        target: { key: 'amplifier.commanded_voltage_v', unit: 'V', dp: 1, zeroMeansNone: true },
      },
      { label: 'Amps',  key: 'cold_head.current_a', unit: 'A', dp: 3, color: POWER_COLORS.cryoAmps, scale: AMPS_SCALE },
      { label: 'Watts', key: 'amplifier.active_power_w', unit: 'W',  dp: 2, color: POWER_COLORS.cryoWatts, scale: WATTS_SCALE },
      { label: 'VA',    key: 'amplifier.power_w',        unit: 'VA', dp: 2, color: POWER_COLORS.cryoVoltAmps, scale: WATTS_SCALE },
      { label: 'PF',    key: 'amplifier.power_factor',   unit: '',   dp: 3, color: POWER_COLORS.cryoPowerFactor, scale: POWER_FACTOR_SCALE },
      { label: 'Back-EMF', key: 'amplifier.back_emf_v',  unit: 'V',  dp: 2, color: POWER_COLORS.cryoBackEmf, scale: VOLTS_SCALE },
    ],
  },
  {
    title: 'System',
    tiles: [
      { label: 'Volts',     key: 'system.voltage_v',  unit: 'V', dp: 2, color: POWER_COLORS.systemVolts, scale: VOLTS_SCALE },
      { label: 'Amps',      key: 'system.current_a',  unit: 'A', dp: 3, color: POWER_COLORS.systemAmps, scale: AMPS_SCALE },
      { label: 'Watts',     key: 'system.power_w',    unit: 'W', dp: 3, color: POWER_COLORS.systemWatts, scale: WATTS_SCALE },
      {
        label: 'Fan', key: 'cooling.fan_rpm', unit: 'RPM', dp: 0, color: colors.chart.aqua, scale: RPM_SCALE,
        target: { key: 'cooling.fan_speed', unit: '%', dp: 0, scale: FAN_DUTY_TO_PERCENT },
      },
      {
        label: 'Pump', key: 'cooling.pump_rpm', unit: 'RPM', dp: 0, color: colors.chart.green, scale: RPM_SCALE,
        target: { key: 'cooling.pump_speed', unit: '%', dp: 0 },
      },
    ],
  },
];

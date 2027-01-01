/**
 * @file axisScale.ts
 * @brief Y-axis limits for auto-scaled charts, so steady readings are not blown up.
 */

import type { DataPoint } from '../types/telemetry';

/** How a chart's y-axis may stretch beyond its data. */
export interface AxisScale {
  /** Always show zero. For readings that sit above zero (volts, amps, RPM). */
  includeZero?: boolean;
  /** Smallest span the axis may show, in the series' unit. */
  minSpan?: number;
  /** Range always shown, for a bounded reading; data outside it still widens the axis. */
  bounds?: AxisRange;
}

/** Lower and upper y-axis limit. */
export interface AxisRange {
  min: number;
  max: number;
}

// ─── Presets ──────────────────────────────────────────────────────────────────

export const VOLTS_SCALE: AxisScale = { includeZero: true, minSpan: 1 };
export const AMPS_SCALE: AxisScale = { includeZero: true, minSpan: 0.1 };
export const WATTS_SCALE: AxisScale = { includeZero: true, minSpan: 1 };
export const RPM_SCALE: AxisScale = { includeZero: true, minSpan: 100 };
export const PERCENT_SCALE: AxisScale = { includeZero: true, minSpan: 10 };
export const FLOW_SCALE: AxisScale = { includeZero: true, minSpan: 1 };
/** Power factor is bounded, so its axis is fixed and zero stays on the centre line. */
export const POWER_FACTOR_SCALE: AxisScale = { bounds: { min: -1, max: 1 } };
/** Temperatures go far below zero, so they only get a minimum span. */
export const TEMPERATURE_SCALE: AxisScale = { minSpan: 2 };
export const COOL_RATE_SCALE: AxisScale = { minSpan: 0.5 };
export const ACCEL_SCALE: AxisScale = { minSpan: 1 };
export const VIBRATION_RMS_SCALE: AxisScale = { includeZero: true, minSpan: 0.5 };
export const FREQUENCY_SCALE: AxisScale = { includeZero: true, minSpan: 10 };

// ─── Helpers ──────────────────────────────────────────────────────────────────

/**
 * Widen a data range to the limits a chart should show.
 *
 * @param dataMin Smallest value in the data.
 * @param dataMax Largest value in the data.
 * @param scale   Zero, bounds and minimum-span rules; none = the data range as given.
 * @returns The range to draw, before any padding.
 * @example
 * scaledRange(11.97, 11.99, { includeZero: true, minSpan: 1 }); // { min: 0, max: 11.99 }
 * scaledRange(-195.2, -195.1, { minSpan: 2 });                  // { min: -196.15, max: -194.15 }
 * scaledRange(-1, 0, { bounds: { min: -1, max: 1 } });            // { min: -1, max: 1 }
 * @source
 */
export function scaledRange(dataMin: number, dataMax: number, scale: AxisScale = {}): AxisRange {
  const floor = scale.bounds?.min ?? (scale.includeZero ? 0 : dataMin);
  const ceiling = scale.bounds?.max ?? (scale.includeZero ? 0 : dataMax);
  const min = Math.min(dataMin, floor);
  const max = Math.max(dataMax, ceiling);
  const shortfall = (scale.minSpan ?? 0) - (max - min);
  if (shortfall <= 0) return { min, max };

  // Grow away from zero when zero is an edge, otherwise evenly around the data.
  if (scale.includeZero && min === 0) return { min, max: max + shortfall };
  if (scale.includeZero && max === 0) return { min: min - shortfall, max };
  return { min: min - shortfall / 2, max: max + shortfall / 2 };
}

/**
 * Y-axis limits for one series of points.
 *
 * @param points Samples; null values are skipped.
 * @param scale  Zero and minimum-span rules.
 * @returns The range to draw, or undefined when there is no data or no rule.
 * @example
 * scaledPointRange([{ t: 0, v: 41 }, { t: 1, v: 42 }], { includeZero: true, minSpan: 10 }); // { min: 0, max: 42 }
 * @source
 */
export function scaledPointRange(points: DataPoint[], scale?: AxisScale): AxisRange | undefined {
  if (scale === undefined) return undefined;
  const values = points.flatMap((point) => (point.v === null ? [] : [point.v]));
  if (values.length === 0) return undefined;
  return scaledRange(Math.min(...values), Math.max(...values), scale);
}

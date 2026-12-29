/**
 * @file historyStore.ts
 * @brief Columnar chart history keyed by device uptime, with min/max decimation.
 *
 * One Float64Array time column (device uptime, ms) and one Float32Array per
 * channel (NaN = no valid reading). Holds up to a day at 1 Hz in about 7 MB,
 * where an array of {t, v} objects per channel would take ~75 MB.
 *
 * Times are stored as device uptime so samples recorded before NTP sync stay in
 * place; DataPoint.t adds the device's boot epoch (`clockOffsetMs`) when read.
 */

import type { DataPoint, TelemetryData } from '../types/telemetry';
import { getField } from '../types/telemetry';

// ─── Types ────────────────────────────────────────────────────────────────────

/** A block of samples, sorted by uptime, to merge into the store. */
export interface HistoryBatch {
  /** Device uptime (ms) of each sample, ascending; negative for samples from before the last soft reboot. */
  uptimeMs: Float64Array;
  /** One column per channel key, same length as `uptimeMs`; NaN = no reading. */
  columns: Record<string, Float32Array>;
}

// ─── Configuration ────────────────────────────────────────────────────────────

/** Firmware RUN_RECORDER_HOURS, injected by Vite (vite.config.ts). */
declare const __RUN_RECORDER_HOURS__: number;

/** Samples kept: the firmware's history length at 1 Hz, matching RUN_RECORDER_CAPACITY. */
export const HISTORY_CAPACITY = __RUN_RECORDER_HOURS__ * 3_600;

/** Extra slots so trimming happens once per SLACK pushes, not every push. */
const SLACK = 4_096;

/** A live frame's boot-epoch estimate must move this far to count as a clock step (NTP sync). */
const CLOCK_STEP_MS = 2_000;

/** Samples further apart than this (ms) have no data between them; frames come at 1 Hz. */
const GAP_MS = 2_500;

/** One state-machine transition seen in the history. */
export interface StateChange {
  t:    number;
  from: number;
  to:   number;
}

// ─── Store ────────────────────────────────────────────────────────────────────

/**
 * Fixed-capacity history for a set of telemetry keys.
 *
 * @example
 * const store = new HistoryStore(['cold_head.temp_c']);
 * store.push(frame, Date.now());
 * store.getSeries('cold_head.temp_c', 120_000, 600, Date.now());  // last 2 min
 */
export class HistoryStore {
  /** Wall-clock ms of device boot (wall time = uptime + offset); undefined until the first frame. */
  clockOffsetMs: number | undefined = undefined;

  private times: Float64Array;
  private readonly columns = new Map<string, Float32Array>();
  private length = 0;
  /** Samples dropped from the front so far; keeps bucket boundaries fixed as the store trims. */
  private dropped = 0;

  constructor(readonly keys: readonly string[], readonly capacity = HISTORY_CAPACITY) {
    this.times = new Float64Array(capacity + SLACK);
    for (const key of keys) {
      this.columns.set(key, new Float32Array(capacity + SLACK));
    }
  }

  /** Number of samples held. */
  get size(): number {
    return this.length;
  }

  /** Time from the oldest to the newest sample (ms). */
  get spanMs(): number {
    return this.length > 1 ? this.times[this.length - 1] - this.times[0] : 0;
  }

  /** Device uptime (ms) of the newest sample, or undefined when empty. */
  get latestUptimeMs(): number | undefined {
    return this.length > 0 ? this.times[this.length - 1] : undefined;
  }

  /** Drop every sample (e.g. after the device rebooted). */
  reset(): void {
    this.length = 0;
    this.dropped = 0;
  }

  /**
   * Append a live telemetry frame.
   *
   * Frames without `system.uptime_ms` are ignored. An uptime that goes
   * backwards means the device rebooted, so the store is cleared first.
   *
   * @param data    Decoded telemetry frame.
   * @param wallMs  Frame timestamp (ms since epoch), used to track the boot epoch.
   */
  push(data: TelemetryData, wallMs: number): void {
    const uptimeMs = data.system?.uptime_ms;
    if (typeof uptimeMs !== 'number') return;

    const offset = wallMs - uptimeMs;
    if (this.clockOffsetMs === undefined || Math.abs(offset - this.clockOffsetMs) > CLOCK_STEP_MS) {
      this.clockOffsetMs = offset;
    }

    const latest = this.latestUptimeMs;
    if (latest !== undefined && uptimeMs < latest) this.reset();
    if (latest !== undefined && uptimeMs === latest) return;

    if (this.length === this.times.length) this.trim();
    const index = this.length;
    this.times[index] = uptimeMs;
    for (const [key, column] of this.columns) {
      const value = getField(data, key);
      column[index] = typeof value === 'number' ? value : NaN;
    }
    this.length = index + 1;
  }

  /**
   * Merge recorded history. The batch replaces any samples inside its time
   * range; samples before and after it are kept.
   *
   * @param batch  Samples sorted by uptime.
   */
  merge(batch: HistoryBatch): void {
    const batchLength = batch.uptimeMs.length;
    if (batchLength === 0) return;
    const firstMs = batch.uptimeMs[0];
    const lastMs  = batch.uptimeMs[batchLength - 1];

    const before = this.lowerBound(firstMs);
    const after  = this.upperBound(lastMs);
    const tail   = this.length - after;
    const total  = before + batchLength + tail;
    const skip   = Math.max(0, total - this.capacity);  // oldest samples that no longer fit

    const times = new Float64Array(this.times.length);
    const merged = new Map<string, Float32Array>();
    for (const key of this.keys) merged.set(key, new Float32Array(this.times.length));

    // Write the three ranges, dropping the first `skip` samples overall.
    let out = 0;
    let dropRemaining = skip;
    const append = (source: Float64Array, columnFor: (key: string) => Float32Array | undefined,
                    start: number, end: number): void => {
      for (let index = start; index < end; index += 1) {
        if (dropRemaining > 0) { dropRemaining -= 1; continue; }
        times[out] = source[index];
        for (const key of this.keys) {
          const column = columnFor(key);
          const target = merged.get(key);
          if (target !== undefined) target[out] = column !== undefined ? column[index] : NaN;
        }
        out += 1;
      }
    };
    append(this.times, (key) => this.columns.get(key), 0, before);
    append(batch.uptimeMs, (key) => batch.columns[key], 0, batchLength);
    append(this.times, (key) => this.columns.get(key), after, this.length);

    this.times = times;
    for (const [key, column] of merged) this.columns.set(key, column);
    this.dropped += skip;
    this.length = out;
  }

  /**
   * Points for one channel over the window ending now, decimated to about
   * `2 * maxBuckets` points by keeping each bucket's min and max. Every key
   * gets the same timestamps for the same arguments, so series line up.
   * Stretches with no samples or no reading come back as null points.
   *
   * @param key         Channel key, e.g. 'cold_head.temp_c'.
   * @param windowMs    Trailing window in ms; undefined = everything held.
   * @param maxBuckets  Bucket limit (about the chart's width in pixels / 2).
   * @param nowMs       Wall-clock end of the window.
   * @returns Points with wall-clock `t` (ms since epoch); `v` null for gaps.
   */
  getSeries(key: string, windowMs: number | undefined, maxBuckets: number, nowMs: number): DataPoint[] {
    const column = this.columns.get(key);
    if (column === undefined || this.length === 0) return [];
    const offset = this.clockOffsetMs ?? 0;
    const start = windowMs === undefined ? 0 : this.lowerBound(nowMs - offset - windowMs);
    const count = this.length - start;
    // Bucket on absolute sample numbers so boundaries don't shift as the window slides.
    const bucketSize = count <= 2 * maxBuckets ? 1 : Math.ceil(count / maxBuckets);

    const points: DataPoint[] = [];
    let index = start;
    while (index < this.length) {
      const limit = bucketSize === 1
        ? index + 1
        : Math.min(this.length, index + bucketSize - ((index + this.dropped) % bucketSize));
      let end = index + 1;
      while (end < limit && !this.gapBefore(end)) end += 1;

      const firstT = this.times[index] + offset;
      const lastT  = this.times[end - 1] + offset;
      if (bucketSize === 1) points.push({ t: firstT, v: toNullable(column[index]) });
      else points.push(...bucketPoints(column, index, end, firstT, lastT));
      if (end < this.length && this.gapBefore(end)) points.push({ t: lastT + 1, v: null });
      index = end;
    }
    return points;
  }

  /**
   * Raw points for a sparkline covering the window ending now. Missing seconds
   * are filled with nulls so that position along the line follows time.
   *
   * @param key       Channel key.
   * @param windowMs  Trailing window in ms.
   * @param nowMs     Wall-clock end of the window.
   * @returns Points with wall-clock `t`; empty when nothing was ever recorded.
   */
  getRecent(key: string, windowMs: number, nowMs: number): DataPoint[] {
    const column = this.columns.get(key);
    if (column === undefined || this.length === 0) return [];
    const offset = this.clockOffsetMs ?? 0;
    const points: DataPoint[] = [];
    let previousT = nowMs - windowMs;

    const fillTo = (t: number) => {
      if (t - previousT <= GAP_MS) return;
      for (let slot = previousT + 1_000; slot < t; slot += 1_000) points.push({ t: slot, v: null });
    };
    for (let index = this.lowerBound(previousT - offset); index < this.length; index += 1) {
      const t = this.times[index] + offset;
      fillTo(t);
      points.push({ t, v: toNullable(column[index]) });
      previousT = t;
    }
    fillTo(nowMs);
    return points;
  }

  /** State transitions in the history, oldest first. Needs the 'state.id' key. */
  getStateChanges(): StateChange[] {
    const column = this.columns.get('state.id');
    if (column === undefined) return [];
    const offset = this.clockOffsetMs ?? 0;
    const changes: StateChange[] = [];
    let previous = NaN;
    for (let index = 0; index < this.length; index += 1) {
      const state = column[index];
      if (Number.isNaN(state) || state === previous) continue;
      if (!Number.isNaN(previous)) changes.push({ t: this.times[index] + offset, from: previous, to: state });
      previous = state;
    }
    return changes;
  }

  /** True when the sample at `index` follows a stretch with no samples. */
  private gapBefore(index: number): boolean {
    return index > 0 && this.times[index] - this.times[index - 1] > GAP_MS;
  }

  /** Keep the newest `capacity` samples, moving them to the front. */
  private trim(): void {
    const drop = this.length - this.capacity;
    if (drop <= 0) return;
    this.times.copyWithin(0, drop, this.length);
    for (const column of this.columns.values()) column.copyWithin(0, drop, this.length);
    this.length -= drop;
    this.dropped += drop;
  }

  /** First index whose time is >= `uptimeMs`. */
  private lowerBound(uptimeMs: number): number {
    let low = 0;
    let high = this.length;
    while (low < high) {
      const mid = (low + high) >>> 1;
      if (this.times[mid] < uptimeMs) low = mid + 1;
      else high = mid;
    }
    return low;
  }

  /** First index whose time is > `uptimeMs`. */
  private upperBound(uptimeMs: number): number {
    let low = 0;
    let high = this.length;
    while (low < high) {
      const mid = (low + high) >>> 1;
      if (this.times[mid] <= uptimeMs) low = mid + 1;
      else high = mid;
    }
    return low;
  }
}

// ─── Helpers ──────────────────────────────────────────────────────────────────

function toNullable(value: number): number | null {
  return Number.isNaN(value) ? null : value;
}

/**
 * Two points for samples [start, end): their min and max in time order. A bucket
 * with a missing reading shows one value and a null, so the gap stays visible.
 */
function bucketPoints(column: Float32Array, start: number, end: number,
                      firstT: number, lastT: number): [DataPoint, DataPoint] {
  let minIndex = -1;
  let maxIndex = -1;
  let missing = false;
  for (let index = start; index < end; index += 1) {
    const value = column[index];
    if (Number.isNaN(value)) {
      missing = true;
      continue;
    }
    if (minIndex < 0 || value < column[minIndex]) minIndex = index;
    if (maxIndex < 0 || value > column[maxIndex]) maxIndex = index;
  }
  if (minIndex < 0) return [{ t: firstT, v: null }, { t: lastT, v: null }];
  if (missing) {
    return Number.isNaN(column[start])
      ? [{ t: firstT, v: null }, { t: lastT, v: column[maxIndex] }]
      : [{ t: firstT, v: column[minIndex] }, { t: lastT, v: null }];
  }
  const [earlier, later] = minIndex <= maxIndex ? [minIndex, maxIndex] : [maxIndex, minIndex];
  return [{ t: firstT, v: column[earlier] }, { t: lastT, v: column[later] }];
}

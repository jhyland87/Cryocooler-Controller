/**
 * @file logBatch.ts
 * @brief Pick the new lines out of a fetched log batch, and count the ones that were lost.
 */

import type { LogEntry } from '../types/hooks';

/** The newest line already taken from the board. */
export interface LogPosition {
  seq: number;
  ms: number;
}

/**
 * Lines of a fetched batch that were not seen before, oldest first. When the
 * board logged more than it keeps between two fetches, the first new line
 * carries the number of lines that were lost before it.
 *
 * @param batch  Lines as the board sent them, oldest first.
 * @param last   Newest line taken so far; undefined on the first fetch.
 * @returns The new lines; empty when there are none.
 * @example
 * newLogEntries([line(4), line(5)], { seq: 4, ms: 900 });   // [line(5)]
 * newLogEntries([line(9), line(10)], { seq: 4, ms: 900 });  // [{ ...line(9), lost: 4 }, line(10)]
 * @source
 */
export function newLogEntries(batch: LogEntry[], last: LogPosition | undefined): LogEntry[] {
  if (batch.length === 0) return [];
  if (last === undefined) return batch;

  // Sequence and uptime both restart when the board reboots.
  const newest = batch[batch.length - 1];
  const rebooted = newest.seq < last.seq || newest.ms < last.ms;
  const fresh = rebooted ? batch : batch.filter((entry) => entry.seq > last.seq);
  if (fresh.length === 0) return [];

  const lost = fresh[0].seq - (rebooted ? 1 : last.seq + 1);
  if (lost <= 0) return fresh;
  return [{ ...fresh[0], lost }, ...fresh.slice(1)];
}

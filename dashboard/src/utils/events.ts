/**
 * @file events.ts
 * @brief Build the events list from state transitions and the fault history.
 */

import { FAULT_STATE_ID, STATE_NAMES } from '../config/dashboard';
import type { DashboardEvent } from '../types/components';
import type { FaultRecord } from '../types/faultHistory';
import type { StateChange } from './historyStore';

/** Entries kept in the list. */
const MAX_EVENTS = 50;

/** Display name of a state id. */
export function stateLabel(id: number): string {
  return STATE_NAMES[id] ?? `State ${id}`;
}

/**
 * Wall-clock ms of a fault time: the device epoch, or boot time plus uptime
 * when the device had no NTP time yet; null when neither is known.
 */
export function faultTimeMs(epochSec: number, bootRelMs: number, bootEpochMs: number | null): number | null {
  if (epochSec > 0) return epochSec * 1000;
  if (bootEpochMs && bootRelMs > 0) return bootEpochMs + bootRelMs;
  return null;
}

/** State changes and faults, newest first. */
export function buildEvents(changes: StateChange[], faults: FaultRecord[],
                            bootEpochMs: number | null): DashboardEvent[] {
  const events: DashboardEvent[] = changes
    // Entries into Fault come from the fault records, which carry the reason.
    .filter((change) => change.to !== FAULT_STATE_ID || faults.length === 0)
    .map((change) => ({
      t: change.t,
      kind: 'state',
      text: `${stateLabel(change.from)} → ${stateLabel(change.to)}`,
    }));

  for (const fault of faults) {
    const reason = fault.reason || 'Unknown';
    events.push({ t: faultTimeMs(fault.entered_epoch, fault.entered_ms, bootEpochMs), kind: 'fault', text: `Fault: ${reason}` });
    if (fault.active) continue;
    events.push({
      t: faultTimeMs(fault.cleared_epoch, fault.cleared_ms, bootEpochMs),
      kind: 'cleared',
      text: `Fault cleared: ${reason}`,
    });
  }

  return events.sort((a, b) => (b.t ?? 0) - (a.t ?? 0)).slice(0, MAX_EVENTS);
}

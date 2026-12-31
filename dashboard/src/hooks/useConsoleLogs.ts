import { useState, useEffect, useRef, useCallback } from 'preact/hooks';
import type { LogEntry } from '../types/hooks';
import { deviceFetch } from '../utils/esp32Host';
import { newLogEntries } from '../utils/logBatch';
import type { LogPosition } from '../utils/logBatch';

// Re-export for existing consumers
export type { LogEntry } from '../types/hooks';

// ─── Configuration ────────────────────────────────────────────────────────────

/** Maximum number of log entries retained in the browser. */
const MAX_ENTRIES = 500;

// ─── Hook ─────────────────────────────────────────────────────────────────────

/**
 * useConsoleLogs
 *
 * Event-driven console log fetcher.  Watches the `logEpoch` value from the
 * Protobuf WebSocket stream.  When `logEpoch` increases (meaning the server
 * has new log entries), it fetches /api/telemetry once to retrieve the latest
 * `logs` array.  No polling — HTTP is only called when the WebSocket signals
 * new logs are available.
 *
 * @param logEpoch  The `log_epoch` field from the latest telemetry WS frame.
 */
export function useConsoleLogs(logEpoch: number | undefined): { entries: LogEntry[]; clear: () => void } {
  const [entries, setEntries] = useState<LogEntry[]>([]);

  const mountedRef       = useRef(true);
  const lastFetchedEpoch = useRef<number>(0);
  /** Newest line taken from the board; kept across clear() so cleared lines stay gone. */
  const lastLineRef      = useRef<LogPosition | undefined>(undefined);

  const fetchLogs = useCallback(async () => {
    if (!mountedRef.current) return;
    try {
      const res = await deviceFetch('/api/telemetry');
      if (!res.ok) return;

      const raw = await res.json() as Record<string, unknown>;
      const logsRaw = raw['logs'];
      if (!Array.isArray(logsRaw) || logsRaw.length === 0) return;

      // Parse and validate each entry.
      const batch: LogEntry[] = logsRaw.flatMap((item: unknown) => {
        if (typeof item !== 'object' || item === null) return [];
        const e = item as Record<string, unknown>;
        const ms    = typeof e['ms']    === 'number' ? e['ms']    : 0;
        const epoch = typeof e['epoch'] === 'number' ? e['epoch'] : 0;
        const text  = typeof e['text']  === 'string' ? e['text']  : '';
        const cmd   = typeof e['cmd']   === 'number' ? e['cmd']   : 0;
        const seq   = typeof e['seq']   === 'number' ? e['seq']   : 0;
        return [{ ms, epoch, text, cmd, seq, cut: e['cut'] === true }];
      });

      const newEntries = newLogEntries(batch, lastLineRef.current);
      const newest = batch[batch.length - 1];
      lastLineRef.current = { seq: newest.seq, ms: newest.ms };

      if (newEntries.length === 0) return;

      setEntries(prev => {
        const combined = [...prev, ...newEntries];
        return combined.length > MAX_ENTRIES
          ? combined.slice(combined.length - MAX_ENTRIES)
          : combined;
      });
    } catch {
      // Silently swallow network / parse errors — the panel just stops updating.
    }
  }, []);

  // Only fetch when logEpoch increases (WS signals new logs are available)
  useEffect(() => {
    if (logEpoch === undefined || logEpoch === 0) return;
    if (logEpoch <= lastFetchedEpoch.current) return;
    lastFetchedEpoch.current = logEpoch;
    fetchLogs();
  }, [logEpoch, fetchLogs]);

  useEffect(() => {
    mountedRef.current = true;
    return () => { mountedRef.current = false; };
  }, []);

  const clear = useCallback(() => {
    setEntries([]);
  }, []);

  return { entries, clear };
}

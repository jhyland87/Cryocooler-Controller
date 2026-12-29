import { useState, useEffect, useRef, useCallback } from 'preact/hooks';
import type { TelemetryData } from '../types/telemetry';
import type { ConnectionStatus, TelemetryState } from '../types/hooks';
import { decodeTelemetryFrame } from '../utils/decodeTelemetry';
import type { FaultHistoryMessage } from '../types/faultHistory';
import { isFaultHistoryMessage } from '../types/faultHistory';
import { deviceFetch, deviceWsUrl, isMock } from '../utils/esp32Host';

// Re-export types so existing consumers don't break
export type { ConnectionStatus, TelemetryState } from '../types/hooks';

// ─── Configuration ────────────────────────────────────────────────────────────

/** WebSocket reconnect delay (ms) after an unexpected close. */
const WS_RECONNECT_MS = 3000;

/**
 * If no WS message arrives within this window, treat the connection as dead.
 * The ESP32 sends frames at 1 Hz, so 5 s of silence means the device is gone
 * (e.g. unplugged) even though the browser hasn't fired a 'close' event yet.
 */
const STALE_TIMEOUT_MS = 5000;

/** How often (ms) to check for staleness. */
const STALE_CHECK_MS = 2000;

/** Interval (ms) between generated frames in mock mode; matches the device's 1 Hz. */
const MOCK_FRAME_MS = 1000;

/** True under `vite dev`, false in the firmware bundle (vite.config.ts). */
declare const __DEV_SERVER__: boolean;

// ─── Helpers ──────────────────────────────────────────────────────────────────

function wsUrl(): string {
  return deviceWsUrl('/ws');
}

// A refused socket closes without saying why. Asking for the session tells a
// logged-out page (deviceFetch then goes to the login page) from a board that
// is simply unreachable.
async function checkSession(): Promise<void> {
  try {
    await deviceFetch('/api/session', { cache: 'no-store' });
  } catch {
    // Unreachable: the reconnect loop keeps trying.
  }
}

// ─── Hook ─────────────────────────────────────────────────────────────────────

/**
 * useTelemetry
 *
 * Connects to the ESP32 WebSocket endpoint (ws://<host>/ws) and maintains a
 * live TelemetryData object.  WebSocket is the only transport — no HTTP
 * polling.  When the WebSocket disconnects, the hook shows 'disconnected'
 * status and attempts to reconnect automatically.
 */
export function useTelemetry(): TelemetryState & {
  onData: (cb: (d: TelemetryData, ts: number) => void) => void;
  onFaultHistory: (cb: (msg: FaultHistoryMessage) => void) => void;
  sendCommand: (line: string) => boolean;
} {
  const [data, setData]             = useState<TelemetryData>({});
  const [status, setStatus]         = useState<ConnectionStatus>('connecting');
  const [lastUpdate, setLastUpdate] = useState<number | null>(null);
  const [frameCount, setFrameCount] = useState(0);
  const [connectionCount, setConnectionCount] = useState(0);

  const wsRef        = useRef<WebSocket | null>(null);
  const mountedRef   = useRef(true);
  const lastMsgRef   = useRef<number>(0);  // Date.now() of last WS message
  const statusRef    = useRef<ConnectionStatus>('connecting');
  const staleRef     = useRef<ReturnType<typeof setInterval> | null>(null);
  const reconnectRef = useRef<ReturnType<typeof setTimeout> | null>(null);
  /** True once we've been connected at least once — prevents reconnect
   *  attempts from briefly flashing 'connecting' and hiding the overlay. */
  const wasConnectedRef = useRef(false);
  const onDataCbRef         = useRef<((d: TelemetryData, ts: number) => void) | null>(null);
  const onFaultHistoryCbRef = useRef<((msg: FaultHistoryMessage) => void) | null>(null);

  /** Update both the ref (for use inside callbacks) and state (for render). */
  const updateStatus = useCallback((s: ConnectionStatus) => {
    statusRef.current = s;
    setStatus(s);
  }, []);

  /** Register a callback that fires on every new telemetry frame. */
  const onData = useCallback((cb: (d: TelemetryData, ts: number) => void) => {
    onDataCbRef.current = cb;
  }, []);

  /** Register a callback that fires on fault_history WS text frames. */
  const onFaultHistory = useCallback((cb: (msg: FaultHistoryMessage) => void) => {
    onFaultHistoryCbRef.current = cb;
  }, []);

  /**
   * Send a console command line to the device as a text frame.
   * @returns false when the socket is not open, so nothing was sent.
   */
  const sendCommand = useCallback((line: string): boolean => {
    const ws = wsRef.current;
    if (!ws || ws.readyState !== WebSocket.OPEN) return false;
    ws.send(line);
    return true;
  }, []);

  /** Apply a decoded TelemetryData frame to React state. */
  const applyFrame = useCallback((frame: TelemetryData) => {
    if (!mountedRef.current) return;
    // Browser time, so charts stay on the viewer's clock even before the device syncs NTP.
    const now = Date.now();
    setData(frame);
    setLastUpdate(now);
    setFrameCount((c) => c + 1);
    onDataCbRef.current?.(frame, now);
  }, []);

  /** Handle a Protobuf binary frame (used by WebSocket). */
  const handleProtobufFrame = useCallback((buf: ArrayBuffer) => {
    try {
      const frame = decodeTelemetryFrame(new Uint8Array(buf));
      applyFrame(frame);
    } catch {
      // Silently drop malformed frames.
    }
  }, [applyFrame]);

  // ── WebSocket connection ───────────────────────────────────────────────────

  const connect = useCallback(() => {
    if (!mountedRef.current) return;

    // Clean up any previous socket that hasn't fully closed yet.
    if (wsRef.current) {
      wsRef.current.close();
      wsRef.current = null;
    }

    // Only show 'connecting' on the very first attempt.  After we've been
    // connected once, stay in 'disconnected' until a message actually arrives
    // so the overlay doesn't flicker away during failed reconnect attempts.
    if (!wasConnectedRef.current) {
      updateStatus('connecting');
    }

    const ws = new WebSocket(wsUrl());
    ws.binaryType = 'arraybuffer'; // Receive Protobuf binary frames
    wsRef.current = ws;

    ws.addEventListener('open', () => {
      if (!mountedRef.current) { ws.close(); return; }
      lastMsgRef.current = Date.now();
      // Don't set 'connected' here — wait for the first message so we know
      // the device is truly alive (open can succeed even if the device is
      // about to go away).
    });

    ws.addEventListener('message', (ev: MessageEvent) => {
      lastMsgRef.current = Date.now();

      // Transition to 'connected' on the first real message.
      if (statusRef.current !== 'connected') {
        wasConnectedRef.current = true;
        updateStatus('connected');
        setConnectionCount((count) => count + 1);

        // (Re)start the staleness watchdog.
        if (staleRef.current) clearInterval(staleRef.current);
        staleRef.current = setInterval(() => {
          if (!mountedRef.current) return;
          if (Date.now() - lastMsgRef.current > STALE_TIMEOUT_MS) {
            ws.close(); // force-close the zombie socket
          }
        }, STALE_CHECK_MS);
      }

      if (ev.data instanceof ArrayBuffer) {
        // Binary frame → Protobuf telemetry
        handleProtobufFrame(ev.data);
      } else {
        // Text frame → typed JSON dispatch (e.g. fault_history)
        const raw = typeof ev.data === 'string' ? ev.data : String(ev.data);
        try {
          const parsed = JSON.parse(raw);
          if (isFaultHistoryMessage(parsed)) {
            onFaultHistoryCbRef.current?.(parsed);
          }
        } catch {
          // Not valid JSON — ignore
        }
      }
    });

    ws.addEventListener('close', () => {
      if (staleRef.current) { clearInterval(staleRef.current); staleRef.current = null; }
      if (!mountedRef.current) return;
      updateStatus('disconnected');
      void checkSession();
      reconnectRef.current = setTimeout(connect, WS_RECONNECT_MS);
    });

    ws.addEventListener('error', () => {
      // 'close' fires after 'error', so the reconnect logic lives there.
    });
  }, [handleProtobufFrame, updateStatus]);

  useEffect(() => {
    mountedRef.current = true;

    // Dev server with ?mock: generated frames stand in for the WebSocket.
    let mockTimer: ReturnType<typeof setInterval> | undefined;
    if (__DEV_SERVER__ && isMock()) {
      const startMock = async () => {
        const { mockFrame, MOCK_START_MS } = await import('../utils/mockTelemetry');
        if (!mountedRef.current) return;
        const startedAt = Date.now();
        const emit = () => applyFrame(mockFrame(MOCK_START_MS + Date.now() - startedAt));
        updateStatus('connected');
        emit();
        setConnectionCount(1); // loads the mock history backfill
        mockTimer = setInterval(emit, MOCK_FRAME_MS);
      };
      void startMock();
    } else {
      connect();
    }

    return () => {
      mountedRef.current = false;
      if (mockTimer) clearInterval(mockTimer);
      if (staleRef.current) { clearInterval(staleRef.current); staleRef.current = null; }
      if (reconnectRef.current) { clearTimeout(reconnectRef.current); reconnectRef.current = null; }
      wsRef.current?.close();
      wsRef.current = null;
    };
    // connect is a stable ref — exhaustive-deps warning is a false positive.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  return { data, status, lastUpdate, frameCount, connectionCount, onData, onFaultHistory, sendCommand };
}

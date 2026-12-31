import { useState, useEffect, useCallback, useMemo } from 'preact/hooks';
import type { FunctionComponent } from 'preact';
import Alert from '@mui/material/Alert';
import CssBaseline from '@mui/material/CssBaseline';
import Box from '@mui/material/Box';
import { ThemeProvider } from '@mui/material/styles';
import { colors, theme } from './theme/theme';
import * as sx from './theme/styles';
import { useTelemetry } from './hooks/useTelemetry';
import { useHistoryBuffer } from './hooks/useHistoryBuffer';
import { useDashboardReload } from './hooks/useDashboardReload';
import { useRunHistory } from './hooks/useRunHistory';
import { useFaultHistory } from './hooks/useFaultHistory';
import { useSession } from './hooks/useSession';
import { useCommandList } from './hooks/useCommandList';
import { ChartSmoothingContext, useChartSmoothing } from './hooks/useChartSmoothing';
import { useConsoleLogs } from './hooks/useConsoleLogs';
import { useHashView } from './hooks/useHashView';
import { useNow } from './hooks/useNow';
import { buildEvents, faultTimeMs, stateLabel } from './utils/events';
import { Header } from './components/Header';
import { NavBottomBar, NavRail } from './components/Navigation';
import { HistoryRangeToggle, rangeWindowMs } from './components/HistoryRangeToggle';
import { OverviewView } from './views/OverviewView';
import { ThermalView } from './views/ThermalView';
import { PowerView } from './views/PowerView';
import { CoolingView } from './views/CoolingView';
import { VibrationView } from './views/VibrationView';
import { SystemView } from './views/SystemView';
import { ConsoleView } from './views/ConsoleView';
import { CHART_BUCKETS, FAULT_STATE_ID, HISTORY_KEYS, SPARK_WINDOW_MS, TILE_BUCKETS } from './config/dashboard';
import type { TelemetryData } from './types/telemetry';
import type { ChartOverlay, HistoryRangeId, ViewId, ViewProps } from './types/components';

// ─── Views ────────────────────────────────────────────────────────────────────

const VIEWS: Record<ViewId, FunctionComponent<ViewProps>> = {
  overview:  OverviewView,
  thermal:   ThermalView,
  power:     PowerView,
  cooling:   CoolingView,
  vibration: VibrationView,
  system:    SystemView,
  console:   ConsoleView,
};

/** Views with time-range charts, which get the range toggle. */
const RANGE_VIEWS: ReadonlySet<ViewId> = new Set<ViewId>(['overview', 'thermal', 'power', 'cooling']);

/** A frame older than this no longer counts as a reading. */
const STALE_MS = 5_000;

const NO_DATA: TelemetryData = {};

// ─── App ──────────────────────────────────────────────────────────────────────

export function App() {
  const { data, status, lastUpdate, frameCount, connectionCount, onData, onFaultHistory, sendCommand } = useTelemetry();
  const history                                        = useHistoryBuffer(HISTORY_KEYS);
  const { faults, loading: faultsLoading, pushUpdate } = useFaultHistory();
  const { logout } = useSession();
  // Held here so the log survives view changes.
  const { entries: logs, clear: clearLogs } = useConsoleLogs(data.log_epoch);
  const commands = useCommandList(connectionCount);
  useDashboardReload(data.firmware?.dashboard_build);
  const { smooth, toggleSmooth } = useChartSmoothing();
  const view = useHashView();
  const View = VIEWS[view];

  const [tick, setTick] = useState(0);
  const [range, setRange] = useState<HistoryRangeId>('2m');
  const windowMs = rangeWindowMs(range);
  const loading = frameCount === 0 && status === 'connecting';

  const clockMs = useNow();
  const nowMs = Math.max(clockMs, lastUpdate ?? 0);
  // Readouts show no data when the socket drops or goes quiet.
  const live = status === 'connected' && lastUpdate !== null && nowMs - lastUpdate < STALE_MS;
  const shown = live ? data : NO_DATA;

  // Wall-clock time of device boot, from the history store. Converts fault
  // `entered_ms` / `cleared_ms` (millis-since-boot) into chart-axis timestamps
  // regardless of NTP sync state. It only moves on a reboot or NTP clock step,
  // so faultOverlays keeps a stable identity across telemetry ticks.
  const [bootEpochMs, setBootEpochMs] = useState<number | null>(null);

  const bumpTick = useCallback(() => setTick((n) => n + 1), []);

  const handleFrame = useCallback((d: TelemetryData, ts: number) => {
    history.push(d, ts);
    setBootEpochMs(history.clockOffsetMs ?? null);
    bumpTick();
  }, [history, bumpTick]);

  // Whole-run history recorded on the device, loaded on every (re)connect.
  useRunHistory(history, connectionCount, bumpTick);

  const series = (key: string) => history.getSeries(key, windowMs, CHART_BUCKETS, nowMs);
  const recent = (key: string) => history.getRecent(key, SPARK_WINDOW_MS, nowMs);
  const tileTrend = (key: string) => history.getSeries(key, windowMs, TILE_BUCKETS, nowMs);

  useEffect(() => {
    onData(handleFrame);
  }, [onData, handleFrame]);

  useEffect(() => {
    onFaultHistory(pushUpdate);
  }, [onFaultHistory, pushUpdate]);

  const faultOverlays: ChartOverlay[] = useMemo(
    () => {
      return faults.flatMap<ChartOverlay>((f) => {
        const start = faultTimeMs(f.entered_epoch, f.entered_ms, bootEpochMs);
        if (start === null) return [];
        const end = f.active ? null : faultTimeMs(f.cleared_epoch, f.cleared_ms, bootEpochMs);
        return [{
          start,
          end,
          label: f.reason || 'Fault',
          color: f.active ? colors.chart.faultBand : undefined,
        }];
      });
    },
    [faults, bootEpochMs],
  );

  // `tick` marks new history; the store itself mutates in place.
  const stateChanges = useMemo(() => history.getStateChanges(), [history, tick]);
  const events = useMemo(() => buildEvents(stateChanges, faults, bootEpochMs), [stateChanges, faults, bootEpochMs]);
  const temperatureOverlays: ChartOverlay[] = [
    ...faultOverlays,
    ...stateChanges
      .filter((change) => change.to !== FAULT_STATE_ID)
      .map((change) => ({ start: change.t, end: change.t, label: stateLabel(change.to), marker: true })),
  ];

  return (
    <ThemeProvider theme={theme} noSsr disableTransitionOnChange>
      <CssBaseline />
      <Box sx={sx.appShell}>

        {/* ── Top bar ────────────────────────────────────────────────────── */}
        <Header
          connectionStatus={status}
          stateName={shown.state?.name ?? 'N/A'}
          statusText={shown.state?.status_text ?? ''}
          onDuration={shown.status?.on_duration ?? ''}
          timeInState={shown.status?.time_in_state ?? ''}
          cooldownPct={shown.cold_head?.cooldown_pct}
          frameCount={frameCount}
          network={shown.network}
          loading={loading}
          onLogout={logout}
          smoothCharts={smooth}
          onToggleSmoothCharts={toggleSmooth}
        />

        <Box sx={sx.shellBody}>
          <NavRail view={view} />

          <Box sx={sx.contentColumn}>
            {!loading && status === 'disconnected' && (
              <Box sx={sx.connectionOverlay} role="status">
                <Alert severity="error" sx={sx.connectionAlert}>
                  Connection lost. Reconnecting; readings show N/A until data returns.
                </Alert>
              </Box>
            )}

            {/* Keyed by view so each one starts scrolled to the top. */}
            <Box component="main" key={view} sx={sx.mainContent}>
              {RANGE_VIEWS.has(view) && (
                <HistoryRangeToggle value={range} onChange={setRange} spanMs={history.spanMs} />
              )}
              <ChartSmoothingContext.Provider value={smooth}>
              <View
                data={shown}
                loading={loading}
                series={series}
                recent={recent}
                tileTrend={tileTrend}
                windowMs={windowMs}
                nowMs={nowMs}
                faultOverlays={faultOverlays}
                temperatureOverlays={temperatureOverlays}
                events={events}
                faults={faults}
                faultsLoading={faultsLoading}
                logs={logs}
                clearLogs={clearLogs}
                sendCommand={sendCommand}
                connected={live}
                commands={commands}
              />
              </ChartSmoothingContext.Provider>
            </Box>
          </Box>
        </Box>

        <NavBottomBar view={view} />
      </Box>
    </ThemeProvider>
  );
}

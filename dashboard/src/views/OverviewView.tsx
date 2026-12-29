/**
 * @file OverviewView.tsx
 * @brief State pipeline, Quick Read tiles, cold head temperature, health, events and faults.
 */

import Box from '@mui/material/Box';
import Grid from '@mui/material/Grid';
import { CollapsiblePanel } from '../components/CollapsiblePanel';
import { CommandButtons } from '../components/CommandButtons';
import { EventsList } from '../components/EventsList';
import { FaultHistoryPanel } from '../components/FaultHistoryPanel';
import { HealthPanel } from '../components/HealthPanel';
import { QuickRead } from '../components/QuickRead';
import { StatePipeline } from '../components/StatePipeline';
import { TemperatureChart } from '../components/TemperatureChart';
import { TILE_GROUPS } from '../config/dashboard';
import * as sx from '../theme/styles';
import type { CommandAction, ViewProps } from '../types/components';

// ─── Configuration ────────────────────────────────────────────────────────────

/** Run controls in the Cooldown title bar. Stop sends at once. */
const RUN_ACTIONS: CommandAction[] = [
  { label: 'Start', command: 'start', color: 'success', confirm: true },
  { label: 'Stop',  command: 'stop',  color: 'warning' },
  { label: 'Off',   command: 'off',   color: 'error', confirm: true },
];

// ─── View ─────────────────────────────────────────────────────────────────────

/** Landing view. */
export function OverviewView({
  data, loading, series, tileTrend, windowMs, nowMs, temperatureOverlays, events, faults, faultsLoading,
  sendCommand, connected,
}: ViewProps) {
  const faultActive = faults.some((f) => f.active);
  const faultActions: CommandAction[] = [
    { label: 'Clear fault', command: 'clear fault', color: 'warning', disabled: !faultActive },
  ];

  return (
    <Grid container spacing={2}>
      <Grid size={{ xs: 12 }}>
        <CollapsiblePanel
          title="Cooldown"
          actions={<CommandButtons actions={RUN_ACTIONS} onSend={sendCommand} connected={connected} />}
        >
          <StatePipeline data={data} />
        </CollapsiblePanel>
      </Grid>

      <Grid size={{ xs: 12 }}>
        <CollapsiblePanel title="Quick Read">
          <QuickRead groups={TILE_GROUPS} data={data} trend={tileTrend} windowMs={windowMs} nowMs={nowMs} loading={loading} />
        </CollapsiblePanel>
      </Grid>

      <Grid size={{ xs: 12, lg: 7 }}>
        <CollapsiblePanel title="Cold Head Temperature">
          <TemperatureChart
            actualC={series('cold_head.temp_c')}
            ambientC={series('cold_head.ambient_temp_c')}
            targetC={series('cold_head.target_temp_c')}
            overlays={temperatureOverlays}
            windowMs={windowMs}
            nowMs={nowMs}
          />
        </CollapsiblePanel>
      </Grid>

      <Grid size={{ xs: 12, lg: 5 }}>
        <CollapsiblePanel title="Health">
          <HealthPanel data={data} />
        </CollapsiblePanel>
        <Box sx={sx.faultHistorySpacer}>
          <CollapsiblePanel title="Events">
            <EventsList events={events} nowMs={nowMs} />
          </CollapsiblePanel>
        </Box>
        <Box sx={sx.faultHistorySpacer}>
          <CollapsiblePanel
            title="Fault History"
            defaultExpanded={false}
            expanded={faultActive ? true : undefined}
            actions={<CommandButtons actions={faultActions} onSend={sendCommand} connected={connected} />}
          >
            <FaultHistoryPanel faults={faults} loading={loading || faultsLoading} />
          </CollapsiblePanel>
        </Box>
      </Grid>
    </Grid>
  );
}

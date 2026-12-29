/**
 * @file SystemView.tsx
 * @brief Full health panel, CPU and memory sparklines.
 */

import Box from '@mui/material/Box';
import { CollapsiblePanel } from '../components/CollapsiblePanel';
import { CommandButtons } from '../components/CommandButtons';
import { HealthPanel } from '../components/HealthPanel';
import { SystemSparklines } from '../components/SystemSparklines';
import * as sx from '../theme/styles';
import type { CommandAction, ViewProps } from '../types/components';

// ─── Configuration ────────────────────────────────────────────────────────────

/** Health title bar: re-initialise the modules it lists. */
const HEALTH_ACTIONS: CommandAction[] = [
  { label: 'Reinit', command: 'run reinit' },
];

/** System Resources title bar: controller power. */
const POWER_ACTIONS: CommandAction[] = [
  { label: 'Shutdown', command: 'shutdown', color: 'error', confirm: true },
  { label: 'Reboot',   command: 'reboot',   color: 'error', confirm: true },
];

// ─── View ─────────────────────────────────────────────────────────────────────

/** Controller resources view. */
export function SystemView({ data, recent, sendCommand, connected }: ViewProps) {
  return (
    <Box sx={sx.stackedCharts}>
      <CollapsiblePanel
        title="Health"
        actions={<CommandButtons actions={HEALTH_ACTIONS} onSend={sendCommand} connected={connected} />}
      >
        <HealthPanel data={data} full />
      </CollapsiblePanel>
      <CollapsiblePanel
        title="System Resources"
        actions={<CommandButtons actions={POWER_ACTIONS} onSend={sendCommand} connected={connected} />}
      >
        <SystemSparklines
          cpuUsage={recent('system.cpu_usage_percent')}
          heapUsage={recent('system.heap_usage_percent')}
          psramUsage={recent('system.psram_usage_percent')}
        />
      </CollapsiblePanel>
    </Box>
  );
}

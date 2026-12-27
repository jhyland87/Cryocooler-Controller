/**
 * @file SystemView.tsx
 * @brief Full health panel, CPU and memory sparklines.
 */

import Box from '@mui/material/Box';
import { CollapsiblePanel } from '../components/CollapsiblePanel';
import { HealthPanel } from '../components/HealthPanel';
import { SystemSparklines } from '../components/SystemSparklines';
import * as sx from '../theme/styles';
import type { ViewProps } from '../types/components';

/** Controller resources view. */
export function SystemView({ data, recent }: ViewProps) {
  return (
    <Box sx={sx.stackedCharts}>
      <CollapsiblePanel title="Health">
        <HealthPanel data={data} full />
      </CollapsiblePanel>
      <CollapsiblePanel title="System Resources">
        <SystemSparklines
          cpuUsage={recent('system.cpu_usage_percent')}
          heapUsage={recent('system.heap_usage_percent')}
          psramUsage={recent('system.psram_usage_percent')}
        />
      </CollapsiblePanel>
    </Box>
  );
}

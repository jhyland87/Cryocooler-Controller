/**
 * @file StackedCharts.tsx
 * @brief One small chart per unit, sharing a time range.
 */

import Box from '@mui/material/Box';
import { TelemetryLineChart } from './TelemetryLineChart';
import type { ChartGroup, ViewProps } from '../types/components';
import * as sx from '../theme/styles';

/** Plot height (px) of each chart. */
const PLOT_HEIGHT = 170;

type StackedChartsProps = Pick<ViewProps, 'series' | 'windowMs' | 'nowMs' | 'faultOverlays'> & {
  groups: ChartGroup[];
};

/** Charts for each unit group, stacked. */
export function StackedCharts({ groups, series, windowMs, nowMs, faultOverlays }: StackedChartsProps) {
  return (
    <Box sx={sx.stackedCharts}>
      {groups.map((group) => (
        <TelemetryLineChart
          key={group.title}
          title={`${group.title} (${group.unit})`}
          unit={group.unit}
          scale={group.scale}
          series={group.sources.map(({ label, key, color }) => ({ label, color, data: series(key) }))}
          overlays={faultOverlays}
          windowMs={windowMs}
          nowMs={nowMs}
          height={PLOT_HEIGHT}
        />
      ))}
    </Box>
  );
}

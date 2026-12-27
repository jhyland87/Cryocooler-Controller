/**
 * @file PowerView.tsx
 * @brief Cryocooler and system power charts.
 */

import Grid from '@mui/material/Grid';
import { CollapsiblePanel } from '../components/CollapsiblePanel';
import { StackedCharts } from '../components/StackedCharts';
import { CRYO_POWER_CHARTS, SYSTEM_POWER_CHARTS } from '../config/dashboard';
import type { ViewProps } from '../types/components';

/** Power view. */
export function PowerView({ series, windowMs, nowMs, faultOverlays }: ViewProps) {
  const panels = [
    { title: 'Cryocooler Power', groups: CRYO_POWER_CHARTS },
    { title: 'System Power',     groups: SYSTEM_POWER_CHARTS },
  ];

  return (
    <Grid container spacing={2}>
      {panels.map((panel) => (
        <Grid key={panel.title} size={{ xs: 12, xl: 6 }}>
          <CollapsiblePanel title={panel.title}>
            <StackedCharts
              groups={panel.groups}
              series={series}
              windowMs={windowMs}
              nowMs={nowMs}
              faultOverlays={faultOverlays}
            />
          </CollapsiblePanel>
        </Grid>
      ))}
    </Grid>
  );
}

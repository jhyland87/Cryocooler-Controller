/**
 * @file ThermalView.tsx
 * @brief Large cold head temperature chart.
 */

import { CollapsiblePanel } from '../components/CollapsiblePanel';
import { TemperatureChart } from '../components/TemperatureChart';
import type { ViewProps } from '../types/components';

/** Plot height (px). */
const PLOT_HEIGHT = 440;

/** Temperature view. */
export function ThermalView({ series, windowMs, nowMs, temperatureOverlays }: ViewProps) {
  return (
    <CollapsiblePanel title="Cold Head Temperature">
      <TemperatureChart
        actualC={series('cold_head.temp_c')}
        ambientC={series('cold_head.ambient_temp_c')}
        targetC={series('cold_head.target_temp_c')}
        overlays={temperatureOverlays}
        windowMs={windowMs}
        nowMs={nowMs}
        height={PLOT_HEIGHT}
      />
    </CollapsiblePanel>
  );
}

/**
 * @file CoolingView.tsx
 * @brief Cooling system chart.
 */

import { CollapsiblePanel } from '../components/CollapsiblePanel';
import { CoolingChart } from '../components/CoolingChart';
import type { ViewProps } from '../types/components';

/** Plot height (px). */
const PLOT_HEIGHT = 200;

/** Fan and coolant view. */
export function CoolingView({ series, windowMs, nowMs, faultOverlays }: ViewProps) {
  return (
    <CollapsiblePanel title="Cooling System">
      <CoolingChart
        fanSpeed={series('cooling.fan_speed')}
        coolantTemp={series('cooling.temp_c')}
        flowRate={series('cooling.flow_rate_lpm')}
        overlays={faultOverlays}
        windowMs={windowMs}
        nowMs={nowMs}
        height={PLOT_HEIGHT}
      />
    </CollapsiblePanel>
  );
}

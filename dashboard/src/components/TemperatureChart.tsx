import type { TemperatureChartProps } from '../types/components';
import { TelemetryLineChart } from './TelemetryLineChart';
import { colors } from '../theme/theme';
import { TEMPERATURE_SCALE } from '../utils/axisScale';

export function TemperatureChart({ actualC, ambientC, targetC, overlays, windowMs, nowMs, height }: TemperatureChartProps) {
  const series = [
    { label: 'Actual (°C)',  data: actualC,  color: colors.chart.blue },
    { label: 'Ambient (°C)', data: ambientC, color: colors.chart.orange },
    { label: 'Target (°C)',  data: targetC,  color: colors.chart.aqua, dashed: true },
  ];

  return (
    <TelemetryLineChart
      title=""
      unit="°C"
      scale={TEMPERATURE_SCALE}
      nowMs={nowMs}
      series={series}
      yAxis={{}}
      overlays={overlays}
      windowMs={windowMs}
      height={height}
    />
  );
}

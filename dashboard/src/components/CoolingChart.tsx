import Box from '@mui/material/Box';
import type { CoolingChartProps } from '../types/components';
import type { DataPoint } from '../types/telemetry';
import { TelemetryLineChart } from './TelemetryLineChart';
import { FAN_DUTY_TO_PERCENT } from '../config/dashboard';
import * as sx from '../theme/styles';
import { colors } from '../theme/theme';

export function CoolingChart({ fanSpeed, coolantTemp, flowRate, overlays, windowMs, nowMs, height }: CoolingChartProps) {
  const fanPercent: DataPoint[] = fanSpeed.map(({ t, v }) => ({ t, v: v === null ? null : v * FAN_DUTY_TO_PERCENT }));
  const charts = [
    { title: 'Fan speed (%)',          unit: '%',     series: { label: 'Fan',     data: fanPercent,  color: colors.chart.aqua } },
    { title: 'Coolant temperature (°C)', unit: '°C',  series: { label: 'Coolant', data: coolantTemp, color: colors.chart.red } },
    { title: 'Coolant flow (L/min)',   unit: 'L/min', series: { label: 'Flow',    data: flowRate,    color: colors.chart.blue } },
  ];

  return (
    <Box sx={sx.stackedCharts}>
      {charts.map((chart) => (
        <TelemetryLineChart
          key={chart.title}
          title={chart.title}
          unit={chart.unit}
          series={[chart.series]}
          overlays={overlays}
          windowMs={windowMs}
          nowMs={nowMs}
          height={height}
        />
      ))}
    </Box>
  );
}

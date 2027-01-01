import { SparkLineChart } from '@mui/x-charts/SparkLineChart';
import { useChartCurve } from '../hooks/useChartSmoothing';
import Box from '@mui/material/Box';
import Typography from '@mui/material/Typography';
import type { MultiSparkCardProps } from '../types/components';
import * as sx from '../theme/styles';
import { scaledPointRange } from '../utils/axisScale';

const LANE_HEIGHT_PX = 40;

// ─── Component ────────────────────────────────────────────────────────────────

export function MultiSparkCard({ label, series, unit, dp = 1, scale }: MultiSparkCardProps) {
  const curve = useChartCurve();
  return (
    <Box sx={sx.multiSparkCardRoot}>
      {/* ── Header ────────────────────────────────────────────────────────── */}
      <Box sx={sx.cardHeader}>
        <Typography variant="caption" sx={sx.sectionLabel}>
          {label}
        </Typography>
      </Box>

      {/* ── Legend chips ───────────────────────────────────────────────────── */}
      <Box sx={sx.legendChipRow}>
        {series.map((s) => {
          const last = s.data.length > 0 ? s.data[s.data.length - 1].v : null;
          return (
            <Box key={s.label} sx={sx.legendChipItem}>
              <Box sx={sx.legendDot(s.color)} />
              <Typography variant="caption" sx={sx.legendChipLabel}>
                {s.label}
              </Typography>
              <Typography variant="caption" sx={sx.legendChipValue(s.color)}>
                {last !== null ? `${last.toFixed(dp)}${unit}` : 'N/A'}
              </Typography>
            </Box>
          );
        })}
      </Box>

      {/* ── One lane per series, each on its own scale ────────────────────── */}
      <Box sx={sx.sparkLanes}>
        {series.map((s) => {
          // Nulls stay in the list so gaps show; MUI types the data as numbers only.
          const values = s.data.map((p) => p.v) as number[];
          return (
            <SparkLineChart
              key={s.label}
              curve={curve}
              data={values}
              yAxis={scaledPointRange(s.data, scale)}
              height={LANE_HEIGHT_PX}
              colors={[s.color]}
              sx={sx.sparklineStroke}
            />
          );
        })}
      </Box>
    </Box>
  );
}

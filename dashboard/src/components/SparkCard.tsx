import { SparkLineChart } from '@mui/x-charts/SparkLineChart';
import { useChartCurve } from '../hooks/useChartSmoothing';
import Box from '@mui/material/Box';
import LinearProgress from '@mui/material/LinearProgress';
import Typography from '@mui/material/Typography';
import type { SparkCardProps } from '../types/components';
import * as sx from '../theme/styles';
import { scaledPointRange } from '../utils/axisScale';
import { colors } from '../theme/theme';

// ─── Component ────────────────────────────────────────────────────────────────

export function SparkCard({ label, data, color, unit, dp = 1, scale, gauge }: SparkCardProps) {
  const curve = useChartCurve();
  // Nulls stay in the list so gaps show; MUI types the data as numbers only.
  const values = data.map((p) => p.v) as number[];
  const hasData = data.some((p) => p.v !== null);
  const last   = data.length > 0 ? data[data.length - 1].v : null;

  const warn        = gauge?.warnAbove !== undefined && last !== null && last > gauge.warnAbove;
  const activeColor = warn ? colors.warning.main : color;

  const pct = gauge && last !== null ? Math.min(100, (last / (gauge.max ?? 100)) * 100) : null;

  const chartHeight = gauge ? 40 : 50;

  return (
    <Box sx={sx.sparkCardWarn(warn)}>

      {/* ── Header: label + current value ──────────────────────────────── */}
      <Box sx={sx.cardHeader}>
        <Typography variant="caption" sx={sx.sectionLabel}>
          {label}
        </Typography>
        <Typography variant="caption" sx={sx.sparkCurrentValue(warn, color)}>
          {last === null ? 'N/A' : `${last.toFixed(dp)}${unit}`}
        </Typography>
      </Box>

      {/* ── Gauge bar (optional) ───────────────────────────────────────── */}
      {pct !== null && (
        <LinearProgress
          variant="determinate"
          value={pct}
          sx={sx.sparkGaugeBarWithColor(warn, color)}
        />
      )}

      {/* ── Sparkline ──────────────────────────────────────────────────── */}
      {hasData ? (
        <SparkLineChart
          curve={curve}
          data={values}
          yAxis={scaledPointRange(data, scale)}
          height={chartHeight}
          colors={[activeColor]}
          showHighlight
          showTooltip
          sx={sx.sparklineStroke}
        />
      ) : (
        <Box sx={sx.sparkEmpty(chartHeight)}>No data</Box>
      )}
    </Box>
  );
}

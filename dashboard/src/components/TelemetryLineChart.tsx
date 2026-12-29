import { LineChart } from '@mui/x-charts/LineChart';
import { useDrawingArea, useXScale } from '@mui/x-charts/hooks';
import Box from '@mui/material/Box';
import Typography from '@mui/material/Typography';
import { useMemo, useState, useCallback } from 'preact/hooks';
import type { DataPoint } from '../types/telemetry';
import { useChartCurve } from '../hooks/useChartSmoothing';
import type { ChartOverlay, ChartSeries, TelemetryLineChartProps } from '../types/components';
import { useContainerWidth, calcTickStep } from '../hooks/useContainerWidth';
import { createTimeFormatter } from '../utils/formatters';
import * as sx from '../theme/styles';
import { colors } from '../theme/theme';

/** Plot height (px) unless a view asks for another. */
const DEFAULT_HEIGHT = 220;
import { scaledRange } from '../utils/axisScale';

// ─── Helpers ──────────────────────────────────────────────────────────────────

/** Smallest and largest non-null value across the series, or undefined if none. */
function valueRange(series: ChartSeries[]): { min: number; max: number } | undefined {
  let min = Infinity;
  let max = -Infinity;
  for (const s of series) {
    for (const p of s.data) {
      if (p.v === null) continue;
      if (p.v < min) min = p.v;
      if (p.v > max) max = p.v;
    }
  }
  return min <= max ? { min, max } : undefined;
}

// ─── Overlay (active-fault bands) ─────────────────────────────────────────────

interface RangeOverlayProps {
  overlays: ChartOverlay[];
  xMin:     number;
  xMax:     number;
}

/**
 * Renders translucent vertical bands inside the chart's drawing area for each
 * `ChartOverlay` (e.g. an active-fault period). Reads the live drawing area
 * and x-axis scale via MUI X Charts hooks so the bands track the same axis as
 * the data series.
 */
function RangeOverlay({ overlays, xMin, xMax }: RangeOverlayProps) {
  const { left, top, width, height } = useDrawingArea();
  const xScale = useXScale() as (v: number) => number;

  if (overlays.length === 0) return null;

  const right = left + width;

  return (
    <g pointerEvents="none">
      {overlays.map((o, i) => {
        const startMs = o.start;
        if (o.marker) {
          if (startMs < xMin || startMs > xMax) return null;
          const x = xScale(startMs);
          return (
            <g key={`${o.label}-${i}`}>
              <line x1={x} x2={x} y1={top} y2={top + height} stroke={colors.chart.bandEdge} strokeDasharray="3 3" />
              <text x={x + 3} y={top + height - 4} fill="currentColor" opacity={0.55} fontSize={10} fontFamily="inherit">
                {o.label}
              </text>
            </g>
          );
        }
        const endMs   = o.end ?? xMax;
        if (endMs <= xMin || startMs >= xMax) return null;

        const x1 = Math.max(left,  xScale(Math.max(startMs, xMin)));
        const x2 = Math.min(right, xScale(Math.min(endMs,   xMax)));
        const w  = x2 - x1;
        if (w <= 0) return null;

        const fill   = o.color ?? colors.chart.band;
        const stroke = o.color ?? colors.chart.bandEdge;

        return (
          <g key={`${o.label}-${i}`}>
            <rect x={x1} y={top} width={w} height={height} fill={fill} />
            <line x1={x1} x2={x1} y1={top} y2={top + height} stroke={stroke} strokeWidth={1} />
            <line x1={x2} x2={x2} y1={top} y2={top + height} stroke={stroke} strokeWidth={1} />
            <text
              x={x1 + w / 2}
              y={top + 12}
              fill="currentColor"
              opacity={0.55}
              fontSize={11}
              textAnchor="middle"
              fontFamily="inherit"
            >
              {o.label}
            </text>
          </g>
        );
      })}
    </g>
  );
}

// ─── Component ────────────────────────────────────────────────────────────────

export function TelemetryLineChart({ title, series, yAxis, overlays, windowMs, nowMs, unit, scale, height = DEFAULT_HEIGHT }: TelemetryLineChartProps) {
  const curve = useChartCurve();
  const [containerRef, containerWidth] = useContainerWidth<HTMLDivElement>();
  const [hidden, setHidden] = useState<Set<string>>(() => new Set());

  const toggleSeries = useCallback((label: string) => {
    setHidden((prev) => {
      const next = new Set(prev);
      if (next.has(label)) next.delete(label);
      else next.add(label);
      return next;
    });
  }, []);

  const visibleSeries = series.filter((s) => !hidden.has(s.label));

  const longest = series.reduce<DataPoint[]>(
    (best, s) => (s.data.length >= best.length ? s.data : best),
    [],
  );

  // Every series comes from the same history store window, so they share timestamps.
  const xData = longest.map((p) => p.t);
  // The axis ends at the clock, not the last sample, so it keeps moving when data stops.
  const xMax  = nowMs;
  const xMin  = xMax - (windowMs ?? (longest.length > 0 ? xMax - longest[0].t : 120_000));
  const tickStep    = calcTickStep(containerWidth, Math.max(xMax - xMin, 1_000));
  const showSeconds = tickStep < 60_000;
  const timeFormatter = useMemo(
    () => createTimeFormatter(showSeconds),
    [xData.length > 0 ? xData[0] : 0, showSeconds],
  );

  // Padding follows the data's own range, so small-range series are not flattened.
  const dataRange = valueRange(visibleSeries);
  const range = dataRange ? scaledRange(dataRange.min, dataRange.max, scale) : undefined;
  const padding = range
    ? (range.max - range.min) * 0.1 || Math.max(Math.abs(range.max) * 0.01, 0.1)
    : 0;
  // A bottom edge on zero stays there, so the chart has no strip below zero.
  // The top always gets headroom, so a line never runs along the chart's top edge.
  const zeroFloor = scale?.includeZero === true && range?.min === 0;
  const yMin  = range ? (zeroFloor ? 0 : range.min - padding) : (yAxis?.min ?? 0);
  const yMax  = range ? range.max + padding : (yAxis?.max ?? 1);

  const chartSeries = visibleSeries.map((s) => ({
    label:    s.label,
    data:     s.data.map((p) => p.v),
    color:    s.color,
    showMark: false,
    curve,
    id:       s.label.replace(/[^a-zA-Z0-9]/g, '_'),
  }));

  // Build sx overrides for dashed series
  const dashedIds = visibleSeries
    .filter((s) => s.dashed)
    .map((s) => s.label.replace(/[^a-zA-Z0-9]/g, '_'));
  const dashedSx = dashedIds.length > 0
    ? Object.fromEntries(
        dashedIds.map((id) => [
          `& .MuiLineElement-series-${id}`,
          { strokeDasharray: '6 4' },
        ])
      )
    : {};

  return (
    <Box ref={containerRef} sx={sx.chartContainer(height)}>
      <Box sx={sx.chartLegendRow}>
        {title && (
          <Typography variant="subtitle2" sx={sx.chartTitle}>
            {title}
          </Typography>
        )}
        {series.map((s) => {
          const isVisible = !hidden.has(s.label);
          return (
            <Box
              key={s.label}
              onClick={() => toggleSeries(s.label)}
              sx={sx.legendToggle(isVisible, s.color)}
            >
              <Box sx={sx.legendDotSmall(isVisible, s.color)} />
              <Typography sx={sx.legendToggleLabel(isVisible)}>
                {s.label}
              </Typography>
            </Box>
          );
        })}
      </Box>

      <LineChart
        xAxis={[{
          data:           xData.length > 0 ? xData : [xMax],
          min:            xMin,
          max:            xMax,
          scaleType:      'linear',
          valueFormatter: timeFormatter,
          tickMinStep:    tickStep,
        }]}
        yAxis={[{
          label:          unit,
          min:            yMin,
          max:            yMax,
          valueFormatter: (v: number) => {
            if (v % 1 === 0) return String(v);
            const s = v.toFixed(3).replace(/0+$/, '').replace(/\.$/, '');
            return s;
          },
        }]}
        series={chartSeries}
        height={height}
        skipAnimation
        slotProps={{ legend: { hidden: true } }}
        margin={{ top: 10, right: 10, bottom: 36, left: 66 }}
        grid={{ horizontal: true }}
        sx={{ ...dashedSx, ...sx.chartAxisLabel }}
      >
        {overlays && overlays.length > 0 && (
          <RangeOverlay overlays={overlays} xMin={xMin} xMax={xMax} />
        )}
      </LineChart>
    </Box>
  );
}

/**
 * @file QuickRead.tsx
 * @brief Numeric tiles for the latest telemetry values, in labelled groups.
 */

import { useState } from 'preact/hooks';
import Box from '@mui/material/Box';
import ButtonBase from '@mui/material/ButtonBase';
import Popover from '@mui/material/Popover';
import Skeleton from '@mui/material/Skeleton';
import Typography from '@mui/material/Typography';
import type { QuickReadProps, TileConfig, TileTarget } from '../types/components';
import type { DataPoint, TelemetryData } from '../types/telemetry';
import { getField } from '../types/telemetry';
import { scaledRange } from '../utils/axisScale';
import type { AxisScale } from '../utils/axisScale';
import { linePath } from '../utils/linePath';
import type { PathPoint } from '../utils/linePath';
import { useChartCurve } from '../hooks/useChartSmoothing';
import * as sx from '../theme/styles';
import { HelpIcon } from './icons';

// ─── Trend background ─────────────────────────────────────────────────────────

/** Side of the square SVG viewBox the trend is drawn in. */
const TREND_SIZE = 100;

/** Share of the tile height left clear above and below the line. */
const TREND_MARGIN = 0.12;

/**
 * SVG path for a trend line, scaled to the viewBox. Null points break the line,
 * so missing readings show as gaps like in the main charts, smooth or not.
 */
function trendPath(
  points: DataPoint[], nowMs: number, smooth: boolean, windowMs?: number, scale?: AxisScale,
): string {
  const values = points.flatMap((point) => (point.v === null ? [] : [point.v]));
  if (values.length < 2) return '';

  const endMs = nowMs;
  const startMs = windowMs === undefined ? points[0].t : endMs - windowMs;
  const spanMs = Math.max(1, endMs - startMs);
  const { min, max } = scaledRange(Math.min(...values), Math.max(...values), scale);
  const range = max - min;
  const usable = TREND_SIZE * (1 - 2 * TREND_MARGIN);

  let path = '';
  let run: PathPoint[] = [];
  for (const point of points) {
    if (point.v === null) {
      path += linePath(run, smooth);
      run = [];
      continue;
    }
    // A flat series sits on the centre line.
    const level = range === 0 ? 0.5 : (point.v - min) / range;
    run.push({
      x: ((point.t - startMs) / spanMs) * TREND_SIZE,
      y: TREND_SIZE * (1 - TREND_MARGIN) - level * usable,
    });
  }
  return path + linePath(run, smooth);
}

/** Faint history line behind a tile's value. */
function TileTrend({ points, color, nowMs, windowMs, scale }: {
  points: DataPoint[]; color: string; nowMs: number; windowMs?: number; scale?: AxisScale;
}) {
  const smooth = useChartCurve() === 'monotoneX';
  const path = trendPath(points, nowMs, smooth, windowMs, scale);
  if (path === '') return null;
  return (
    <Box
      component="svg"
      viewBox={`0 0 ${TREND_SIZE} ${TREND_SIZE}`}
      preserveAspectRatio="none"
      aria-hidden="true"
      sx={sx.quickReadTrend}
    >
      <path d={path} fill="none" stroke={color} stroke-width={2} vector-effect="non-scaling-stroke" />
    </Box>
  );
}

// ─── Tile help ────────────────────────────────────────────────────────────────

/** How a tile's trend line is scaled, in words. */
function trendScaleText(scale: AxisScale | undefined, unit: string): string {
  if (scale?.bounds) return `Its scale is fixed from ${scale.bounds.min} to ${scale.bounds.max}.`;

  const rules: string[] = [];
  if (scale?.includeZero) rules.push('always includes zero');
  if (scale?.minSpan !== undefined) rules.push(`never spans less than ${scale.minSpan} ${unit}`.trimEnd());
  if (rules.length === 0) return 'Its scale fits the data.';
  return `Its scale fits the data, but ${rules.join(' and ')}, so small changes are not stretched to full height.`;
}

/** Corner button that opens an explanation of the tile's value and trend line. */
function TileHelp({ title, tile }: { title: string; tile: TileConfig }) {
  const [anchor, setAnchor] = useState<HTMLElement | null>(null);
  const open = anchor !== null;

  return (
    <>
      <ButtonBase
        sx={sx.tileHelpButton(open)}
        onClick={(event) => setAnchor(event.currentTarget)}
        aria-haspopup="dialog"
        aria-expanded={open}
        aria-label={`About ${title}`}
      >
        <HelpIcon fontSize="inherit" />
      </ButtonBase>

      <Popover
        open={open}
        anchorEl={anchor}
        onClose={() => setAnchor(null)}
        anchorOrigin={{ vertical: 'bottom', horizontal: 'right' }}
        transformOrigin={{ vertical: 'top', horizontal: 'right' }}
      >
        <Box sx={sx.tileHelpPopover}>
          <Typography variant="caption" sx={sx.quickReadGroupTitle}>{title}</Typography>
          <Typography sx={sx.tileHelpText}>{tile.help}</Typography>
          <Typography sx={sx.tileHelpChartText}>
            The line behind the value is this reading over the selected time range, newest on the
            right. Gaps are times with no reading. {trendScaleText(tile.scale, tile.unit)}
          </Typography>
        </Box>
      </Popover>
    </>
  );
}

// ─── Tiles ────────────────────────────────────────────────────────────────────

interface TileProps {
  title: string;
  tile: TileConfig;
  data: TelemetryData;
  points: DataPoint[];
  windowMs?: number;
  nowMs: number;
  loading?: boolean;
}

/** A finite number from a telemetry field, or null. */
function finiteField(data: TelemetryData, key: string): number | null {
  const value = getField(data, key);
  return typeof value === 'number' && Number.isFinite(value) ? value : null;
}

interface TileTargetProps {
  target: TileTarget;
  data: TelemetryData;
  color: string;
}

/**
 * What the firmware is commanding for a tile: a progress bar toward the target
 * when the tile has a progress field, otherwise a "Set …" chip. Nothing at all
 * while there is no target.
 */
function TileTargetView({ target, data, color }: TileTargetProps) {
  const value = finiteField(data, target.key);
  if (value === null || (target.zeroMeansNone && value === 0)) return null;

  const text = `${(value * (target.scale ?? 1)).toFixed(target.dp)} ${target.unit}`;
  const progress = target.progressKey === undefined ? null : finiteField(data, target.progressKey);

  if (progress === null) {
    return (
      <Box>
        <Box component="span" sx={sx.tileTargetChip}>Set {text}</Box>
      </Box>
    );
  }

  const percent = Math.min(100, Math.max(0, progress));
  return (
    <Box sx={sx.tileProgress}>
      <Box sx={sx.tileProgressTrack}>
        <Box sx={sx.tileProgressFill(color, percent)} />
      </Box>
      <Box sx={sx.tileProgressLabels}>
        <span>{percent.toFixed(0)} %</span>
        <span>Target {text}</span>
      </Box>
    </Box>
  );
}

/** One value tile; a dash when the field has no reading. */
function Tile({ title, tile, data, points, windowMs, nowMs, loading }: TileProps) {
  if (loading) {
    return (
      <Box sx={sx.quickReadTile}>
        <Skeleton variant="text" width={50} height={28} sx={sx.skeletonCentered} />
        <Skeleton variant="text" width={24} height={10} sx={sx.skeletonCentered} />
        <Skeleton variant="text" width={54} height={10} sx={sx.skeletonCentered} />
      </Box>
    );
  }

  const value = getField(data, tile.key);
  return (
    <Box sx={sx.quickReadTileTinted(tile.color)}>
      <TileTrend points={points} color={tile.color} nowMs={nowMs} windowMs={windowMs} scale={tile.scale} />
      <Typography sx={sx.tileValueColored(tile.color)}>
        {typeof value === 'number' ? value.toFixed(tile.dp) : 'N/A'}
      </Typography>
      <Typography variant="caption" sx={sx.tileUnit}>{tile.unit}</Typography>
      {tile.target && <TileTargetView target={tile.target} data={data} color={tile.color} />}
      <Typography variant="caption" sx={sx.tileLabel}>{tile.label}</Typography>
      <TileHelp title={title} tile={tile} />
    </Box>
  );
}

/** Tile groups, each under its own heading. */
export function QuickRead({ groups, data, trend, windowMs, nowMs, loading }: QuickReadProps) {
  return (
    <Box sx={sx.quickReadGroups}>
      {groups.map((group) => (
        <Box key={group.title}>
          <Typography variant="caption" sx={sx.quickReadGroupTitle}>{group.title}</Typography>
          <Box sx={sx.quickReadContainer}>
            {group.tiles.map((tile) => (
              <Tile
                key={tile.key}
                title={`${group.title} · ${tile.label}`}
                tile={tile}
                data={data}
                points={trend(tile.key)}
                windowMs={windowMs}
                nowMs={nowMs}
                loading={loading}
              />
            ))}
          </Box>
        </Box>
      ))}
    </Box>
  );
}

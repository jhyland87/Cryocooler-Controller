import { useMemo } from 'preact/hooks';
import Box from '@mui/material/Box';
import Typography from '@mui/material/Typography';
import type { DataPoint } from '../types/telemetry';
import type { VibrationWaveProps } from '../types/components';
import * as sx from '../theme/styles';
import { colors } from '../theme/theme';

// ─── Constants ───────────────────────────────────────────────────────────────

const WIDTH  = 280;
const HEIGHT = 100;
const MID_Y  = HEIGHT / 2;

const GRAVITY = 9.81;
const MAX_AMP = 3.0;
const REF_HZ    = 60;
const REF_CYCLES = 8;
const MIN_CYCLES = 2;
const MAX_CYCLES = 20;
const AVG_WINDOW = 10;

// ─── Helpers ─────────────────────────────────────────────────────────────────

/** Largest reading in the last `n` points; null when the latest one is missing. */
function trailingMax(pts: DataPoint[], n: number): number | null {
  if (pts.length === 0 || pts[pts.length - 1].v === null) return null;
  return Math.max(...pts.slice(-n).flatMap((p) => (p.v === null ? [] : [p.v])));
}

// ─── Component ───────────────────────────────────────────────────────────────

export function VibrationWave({ accelMag, freqHz }: VibrationWaveProps) {
  const peakMag = trailingMax(accelMag, AVG_WINDOW);
  const lastFreq = freqHz.length > 0 ? freqHz[freqHz.length - 1].v : null;

  const pathD = useMemo(() => {
    if (peakMag === null) return '';
    const amp = Math.min(Math.max((peakMag - GRAVITY) / MAX_AMP, 0), 1) * (MID_Y - 4);

    const cycles = lastFreq !== null && lastFreq > 0
      ? Math.min(MAX_CYCLES, Math.max(MIN_CYCLES, (lastFreq / REF_HZ) * REF_CYCLES))
      : 0;

    if (cycles === 0 || amp < 0.5) {
      return `M0,${MID_Y} L${WIDTH},${MID_Y}`;
    }

    const steps = Math.max(200, Math.round(cycles * 30));
    const parts: string[] = [];
    for (let i = 0; i <= steps; i++) {
      const t = i / steps;
      const x = t * WIDTH;
      const y = MID_Y - amp * Math.sin(2 * Math.PI * cycles * t);
      parts.push(i === 0 ? `M${x.toFixed(1)},${y.toFixed(1)}` : `L${x.toFixed(1)},${y.toFixed(1)}`);
    }
    return parts.join(' ');
  }, [peakMag, lastFreq]);

  return (
    <Box sx={sx.vibrationCardRoot}>
      {/* Header */}
      <Box sx={sx.cardHeader}>
        <Typography variant="caption" sx={sx.sectionLabel}>
          Vibration Wave
        </Typography>
        <Typography
          variant="caption"
          sx={sx.vibrationFreqValue}
        >
          {lastFreq !== null ? `${lastFreq.toFixed(1)} Hz` : 'N/A'}
        </Typography>
      </Box>

      {/* SVG sine wave */}
      <svg
        viewBox={`0 0 ${WIDTH} ${HEIGHT}`}
        width="100%"
        height={HEIGHT}
        preserveAspectRatio="none"
        style={{ display: 'block' }}
      >
        <line
          x1={0} y1={MID_Y} x2={WIDTH} y2={MID_Y}
          stroke={colors.divider}
          strokeWidth={1}
          strokeDasharray="4 3"
        />
        <path
          d={pathD}
          fill="none"
          stroke={colors.chart.violet}
          strokeWidth={2}
          strokeLinecap="round"
          strokeLinejoin="round"
        />
      </svg>
    </Box>
  );
}

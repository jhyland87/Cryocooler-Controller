import { useState, useEffect } from 'preact/hooks';
import AppBar from '@mui/material/AppBar';
import Toolbar from '@mui/material/Toolbar';
import Skeleton from '@mui/material/Skeleton';
import Typography from '@mui/material/Typography';
import Box from '@mui/material/Box';
import Button from '@mui/material/Button';
import Chip from '@mui/material/Chip';
import ToggleButton from '@mui/material/ToggleButton';
import type { ConnectionStatus } from '../types/hooks';
import type { HeaderProps } from '../types/components';
import * as sx from '../theme/styles';
import { HeaderNetwork } from './HeaderNetwork';
import { ThemeModeToggle } from './ThemeModeToggle';
import { SmoothCurveIcon } from './icons';

// ─── Connection badge ─────────────────────────────────────────────────────────

const STATUS_LABELS: Record<ConnectionStatus, string> = {
  connecting:   'Connecting…',
  connected:    'WebSocket',
  disconnected: 'Disconnected',
};

const STATUS_COLORS: Record<ConnectionStatus, 'success' | 'warning' | 'error' | 'default'> = {
  connecting:   'default',
  connected:    'success',
  disconnected: 'error',
};

// ─── Live clock ───────────────────────────────────────────────────────────────

function LiveClock() {
  const [time, setTime] = useState(() => new Date().toLocaleTimeString());

  useEffect(() => {
    const id = setInterval(() => setTime(new Date().toLocaleTimeString()), 1000);
    return () => clearInterval(id);
  }, []);

  return (
    <Typography variant="caption" sx={sx.headerClock}>
      {time}
    </Typography>
  );
}

export function Header({
  connectionStatus,
  stateName,
  statusText,
  onDuration,
  timeInState,
  cooldownPct,
  frameCount,
  network,
  loading,
  onLogout,
  smoothCharts,
  onToggleSmoothCharts,
}: HeaderProps) {
  const smoothLabel = smoothCharts ? 'Smooth chart lines: on' : 'Smooth chart lines: off';

  if (loading) {
    return (
      <AppBar position="static" sx={sx.headerAppBar} elevation={0}>
        <Toolbar variant="dense" sx={sx.headerToolbar}>
          <Skeleton variant="text" width={120} height={24} />
          <Skeleton variant="rounded" width={60} height={24} />
          <Skeleton variant="text" width={180} height={16} />
          <Box sx={sx.headerSpacer} />
          <Skeleton variant="text" width={70} height={16} />
          <Skeleton variant="text" width={70} height={16} />
          <Skeleton variant="rounded" width={90} height={20} />
          <Skeleton variant="rounded" width={80} height={20} />
          <Skeleton variant="text" width={80} height={16} />
          <ThemeModeToggle />
        </Toolbar>
      </AppBar>
    );
  }

  return (
    <AppBar position="static" sx={sx.headerAppBar} elevation={0}>
      <Toolbar variant="dense" sx={sx.headerToolbar}>
        {/* Title */}
        <Typography variant="h6" sx={sx.headerTitle}>
          ❄ Cryocooler
        </Typography>

        {/* State name */}
        <Chip
          label={stateName || '—'}
          size="small"
          sx={sx.headerStateChip}
        />

        {/* Status text */}
        {statusText && (
          <Typography variant="caption" sx={sx.headerStatusText}>
            {statusText}
          </Typography>
        )}

        {/* Cooldown bar */}
        {cooldownPct !== undefined && (
          <Box sx={sx.headerCooldownGroup}>
            <Typography variant="caption" sx={sx.headerCooldownLabel}>Cooldown</Typography>
            <Box sx={sx.headerCooldownTrack}>
              <Box sx={sx.headerCooldownBarFill(Math.min(100, Math.max(0, cooldownPct)))} />
            </Box>
            <Typography variant="caption" sx={sx.headerCooldownPct}>{cooldownPct.toFixed(0)}%</Typography>
          </Box>
        )}

        <Box sx={sx.headerSpacer} />

        {/* On duration & time in state */}
        <Box sx={sx.headerDurationGroup}>
          {onDuration && (
            <Box sx={sx.headerDurationBlock}>
              <Typography variant="caption" sx={sx.headerDurationLabel}>On Duration</Typography>
              <Typography variant="caption" sx={sx.headerDurationValue}>{onDuration}</Typography>
            </Box>
          )}
          {timeInState && (
            <Box sx={sx.headerDurationBlock}>
              <Typography variant="caption" sx={sx.headerDurationLabel}>In State</Typography>
              <Typography variant="caption" sx={sx.headerDurationValue}>{timeInState}</Typography>
            </Box>
          )}
        </Box>

        {/* Frame counter */}
        <Typography variant="caption" sx={sx.headerFrameCounter}>
          #{frameCount}
        </Typography>

        <HeaderNetwork network={network} />

        {/* Connection status */}
        <Chip
          label={STATUS_LABELS[connectionStatus]}
          size="small"
          color={STATUS_COLORS[connectionStatus]}
          variant="outlined"
          sx={sx.headerConnectionChip}
        />

        <ThemeModeToggle />

        {/* Chart line setting */}
        <ToggleButton
          size="small"
          value="smooth"
          selected={smoothCharts}
          onChange={onToggleSmoothCharts}
          aria-label={smoothLabel}
          title={smoothLabel}
          sx={sx.themeModeButton}
        >
          <SmoothCurveIcon fontSize="inherit" />
        </ToggleButton>

        <LiveClock />

        {onLogout && (
          <Button size="small" color="inherit" onClick={onLogout} sx={sx.headerLogout}>
            Log out
          </Button>
        )}
      </Toolbar>
    </AppBar>
  );
}

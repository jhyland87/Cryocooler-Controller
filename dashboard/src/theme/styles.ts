import { alpha } from '@mui/material/styles';
import type { SxProps, Theme } from '@mui/material/styles';
import { colors } from './theme';

// ─── Layout ─────────────────────────────────────────────────────────────────

/** Full-height column layout for the app shell. */
export const appShell: SxProps<Theme> = {
  height: '100dvh',
  overflow: 'hidden',
  bgcolor: 'background.default',
  display: 'flex',
  flexDirection: 'column',
};

/** Main content area with responsive padding. */
export const mainContent: SxProps<Theme> = {
  flex: 1,
  minHeight: 0,
  overflowY: 'auto',
  p: { xs: 1.5, sm: 2 },
  display: 'flex',
  flexDirection: 'column',
  gap: 2,
};

/** Row below the top bar: navigation rail and content. */
export const shellBody: SxProps<Theme> = {
  flex: 1,
  minHeight: 0,
  display: 'flex',
};

/** Positioning context for the content, so the overlay covers only the visible area. */
export const contentColumn: SxProps<Theme> = {
  flex: 1,
  minWidth: 0,
  minHeight: 0,
  display: 'flex',
  flexDirection: 'column',
  position: 'relative',
};

/** Side navigation, shown from the md breakpoint up. */
export const navRail = (collapsed: boolean): SxProps<Theme> => ({
  display: { xs: 'none', md: 'flex' },
  flexDirection: 'column',
  flexShrink: 0,
  width: collapsed ? 60 : 168,
  overflowY: 'auto',
  bgcolor: `color-mix(in srgb, ${colors.primary.main} 5%, ${colors.background.paper})`,
  borderRight: '1px solid',
  borderColor: 'divider',
  py: 1,
  px: 0.75,
});

export const navItem = (collapsed: boolean): SxProps<Theme> => ({
  flexGrow: 0,
  gap: 1.5,
  px: 1.25,
  py: 1,
  mb: 0.5,
  borderRadius: 1,
  justifyContent: collapsed ? 'center' : 'flex-start',
  color: 'text.secondary',
  fontSize: '0.8rem',
  fontWeight: 600,
  '&.Mui-selected': {
    color: 'primary.main',
    bgcolor: `color-mix(in srgb, ${colors.primary.main} 14%, transparent)`,
  },
});

export const navCollapseButton: SxProps<Theme> = {
  mt: 'auto',
  alignSelf: 'flex-end',
  color: 'text.secondary',
};

/** Bottom navigation on narrow screens. */
export const bottomNav: SxProps<Theme> = {
  display: { xs: 'flex', md: 'none' },
  flexShrink: 0,
  borderTop: '1px solid',
  borderColor: 'divider',
};

export const bottomNavItem: SxProps<Theme> = {
  minWidth: 0,
  px: 0.25,
  '& .MuiBottomNavigationAction-label': { fontSize: '0.6rem' },
  '& .MuiBottomNavigationAction-label.Mui-selected': { fontSize: '0.62rem' },
};

// ─── Card / Container ───────────────────────────────────────────────────────

/** Standard bordered card container — used by SparkCard, MultiSparkCard,
 *  VibrationWave, CollapsiblePanel, etc. */
export const card: SxProps<Theme> = {
  bgcolor: 'background.paper',
  borderRadius: 1,
  border: '1px solid',
  borderColor: 'divider',
  overflow: 'hidden',
};

/** Card container with padding — SparkCard, MultiSparkCard, VibrationWave. */
export const paddedCard: SxProps<Theme> = {
  ...card as object,
  p: 1.5,
};

/** Spark-card specific sizing. */
export const sparkCardRoot: SxProps<Theme> = {
  ...paddedCard as object,
  flex: '1 1 140px',
  minWidth: 120,
};

/** Vibration wave card sizing. */
export const vibrationCardRoot: SxProps<Theme> = {
  ...paddedCard as object,
  flex: '1 1 240px',
  minWidth: 200,
};

/** Quick-read tile in the App overview. */
export const quickReadTile: SxProps<Theme> = {
  flex: '1 1 90px',
  minWidth: 80,
  bgcolor: 'background.paper',
  borderRadius: 1,
  p: 1.25,
  border: '1px solid',
  borderColor: 'divider',
  textAlign: 'center',
  position: 'relative',
  overflow: 'hidden',
  // Text sits above the trend background; the help button keeps its corner.
  '& > :not(svg):not(button):not([data-trend-marker])': { position: 'relative' },
};

/** Quick-read tile faintly tinted with its series colour. */
export const quickReadTileTinted = (color: string): SxProps<Theme> => ({
  ...quickReadTile as object,
  bgcolor: `color-mix(in srgb, ${color} 7%, ${colors.background.paper})`,
  borderColor: `color-mix(in srgb, ${color} 35%, ${colors.background.paper})`,
});

/** Faint history line filling a quick-read tile, behind its value. */
export const quickReadTrend: SxProps<Theme> = {
  position: 'absolute',
  inset: 0,
  width: '100%',
  height: '100%',
  opacity: 0.22,
  pointerEvents: 'none',
};

/** Dot on a tile's trend line, placed in percent of the tile. */
export const trendMarkerDot = (color: string, xPercent: number, yPercent: number): SxProps<Theme> => ({
  position: 'absolute',
  left: `${xPercent}%`,
  top: `${yPercent}%`,
  width: 7,
  height: 7,
  ml: '-3.5px',
  mt: '-3.5px',
  borderRadius: '50%',
  bgcolor: color,
  border: '1px solid',
  borderColor: 'background.paper',
  pointerEvents: 'none',
});

export const trendMarkerPopper: SxProps<Theme> = {
  zIndex: 'tooltip',
  pointerEvents: 'none',
};

/** Value and time of the hovered sample. */
export const trendMarkerLabel: SxProps<Theme> = {
  display: 'flex',
  gap: 1,
  mb: 0.75,
  px: 1,
  py: 0.5,
  borderRadius: 1,
  border: '1px solid',
  borderColor: 'divider',
  bgcolor: 'background.paper',
  boxShadow: 2,
  color: 'text.secondary',
  fontFamily: 'monospace',
  fontSize: '0.7rem',
  whiteSpace: 'nowrap',
};

export const trendMarkerValue: SxProps<Theme> = {
  color: 'text.primary',
  fontWeight: 700,
};

/**
 * Help button in a tile's corner: faint while its tile is hovered, clear when
 * hovered, focused or open, and always faint on touch screens.
 */
export const tileHelpButton = (open: boolean): SxProps<Theme> => ({
  position: 'absolute',
  top: 2,
  right: 2,
  p: 0.25,
  borderRadius: '50%',
  color: 'text.secondary',
  fontSize: '0.95rem',
  opacity: open ? 1 : 0,
  transition: 'opacity 120ms',
  '*:hover > &': { opacity: open ? 1 : 0.45 },
  '@media (hover: none)': { opacity: open ? 1 : 0.45 },
  '&&:hover, &&:focus-visible': { opacity: 1 },
  '&:focus-visible': { outline: '2px solid', outlineColor: 'primary.main' },
});

export const tileHelpPopover: SxProps<Theme> = {
  p: 1.5,
  maxWidth: 300,
  display: 'flex',
  flexDirection: 'column',
  gap: 0.75,
};

export const tileHelpText: SxProps<Theme> = {
  fontSize: '0.8rem',
  lineHeight: 1.45,
};

export const tileHelpChartText: SxProps<Theme> = {
  ...tileHelpText as object,
  color: 'text.secondary',
};

/** CSS Grid cell — children fill the cell regardless of their own flex/minWidth. */
export const gridCell: SxProps<Theme> = {
  minWidth: 0,
  '& > *': { flex: 'none', minWidth: 0, width: '100%', height: '100%' },
};

// ─── Header rows ────────────────────────────────────────────────────────────

/** Flex header row with space-between — used in SparkCard, MultiSparkCard,
 *  VibrationWave, TelemetryLineChart. */
export const cardHeader: SxProps<Theme> = {
  display: 'flex',
  justifyContent: 'space-between',
  alignItems: 'center',
  mb: 0.5,
};

/** Flex row with gap — used for chart legend, pagination, etc. */
export const flexRow = (gap: number = 1): SxProps<Theme> => ({
  display: 'flex',
  alignItems: 'center',
  gap,
});

// ─── Typography ─────────────────────────────────────────────────────────────

/** Uppercase section label — used in SparkCard, MultiSparkCard,
 *  VibrationWave, CollapsiblePanel, ConsoleLog, TelemetryLineChart. */
export const sectionLabel: SxProps<Theme> = {
  color: 'text.secondary',
  fontWeight: 600,
  textTransform: 'uppercase',
  letterSpacing: 0.8,
  fontSize: '0.65rem',
};

/** Same as sectionLabel but at 0.7rem — used in CollapsiblePanel header,
 *  ConsoleLog, TelemetryLineChart title. */
export const panelTitle: SxProps<Theme> = {
  color: 'text.secondary',
  fontWeight: 600,
  letterSpacing: 1,
  textTransform: 'uppercase',
  fontSize: '0.7rem',
};

/** Monospace value display in quick-read tiles. */
export const tileValue: SxProps<Theme> = {
  fontSize: '1.2rem',
  fontWeight: 700,
  lineHeight: 1.1,
  fontFamily: 'monospace',
};

/** Small unit label under tile values. */
export const tileUnit: SxProps<Theme> = {
  color: 'text.disabled',
  fontSize: '0.6rem',
  display: 'block',
};

/** "Set …" chip: the commanded value under a tile's reading. */
export const tileTargetChip: SxProps<Theme> = {
  display: 'inline-block',
  my: 0.5,
  px: 1,
  py: 0.125,
  border: '1px solid',
  borderColor: 'divider',
  borderRadius: 999,
  color: 'text.secondary',
  fontFamily: 'monospace',
  fontSize: '0.65rem',
  lineHeight: 1.6,
};

/** Row holding a "Set …" chip; hidden keeps its height while there is no target. */
export const tileTargetSlot = (hidden: boolean): SxProps<Theme> => ({
  visibility: hidden ? 'hidden' : 'visible',
});

/** Progress bar toward a tile's target, with its two labels; hidden keeps its height. */
export const tileProgress = (hidden: boolean): SxProps<Theme> => ({
  mt: 0.75,
  mb: 0.5,
  visibility: hidden ? 'hidden' : 'visible',
});

export const tileProgressTrack: SxProps<Theme> = {
  height: 4,
  borderRadius: 2,
  bgcolor: 'divider',
  overflow: 'hidden',
};

export const tileProgressFill = (color: string, percent: number): SxProps<Theme> => ({
  width: `${percent}%`,
  height: '100%',
  bgcolor: color,
});

export const tileProgressLabels: SxProps<Theme> = {
  display: 'flex',
  justifyContent: 'space-between',
  gap: 1,
  mt: 0.25,
  color: 'text.secondary',
  fontSize: '0.6rem',
  whiteSpace: 'nowrap',
};

/** Small uppercase label under tile values. */
export const tileLabel: SxProps<Theme> = {
  color: 'text.secondary',
  fontSize: '0.62rem',
  letterSpacing: 0.5,
  textTransform: 'uppercase',
};

// ─── Header bar (AppBar) ────────────────────────────────────────────────────

/** White at the given opacity, for text and fills on the navy top bar. */
const onNavy = (percent: number): string =>
  `color-mix(in srgb, ${colors.common.white} ${percent}%, transparent)`;

// Navy bar matching the panel headers. The palette variables are re-pointed
// locally so everything inside reads as light-on-dark in both schemes.
export const headerAppBar: SxProps<Theme> = {
  bgcolor: 'primary.dark',
  color: 'common.white',
  border: 0,
  borderRadius: 0,
  // AppBar picks its own dark-scheme background unless these are set.
  '--mui-palette-AppBar-darkBg': colors.primary.dark,
  '--mui-palette-AppBar-darkColor': colors.common.white,
  '--mui-palette-success-main': colors.success.light,
  '--mui-palette-success-mainChannel': colors.success.lightChannel,
  '--mui-palette-warning-main': colors.warning.light,
  '--mui-palette-warning-mainChannel': colors.warning.lightChannel,
  '--mui-palette-error-main': colors.error.light,
  '--mui-palette-error-mainChannel': colors.error.lightChannel,
  '--mui-palette-text-primary': colors.common.white,
  '--mui-palette-text-primaryChannel': '255 255 255',
  '--mui-palette-text-secondary': onNavy(76),
  '--mui-palette-text-disabled': onNavy(58),
  '--mui-palette-divider': onNavy(26),
  '--mui-palette-action-active': onNavy(72),
  '--mui-palette-action-activeChannel': '255 255 255',
  '--mui-palette-action-hover': onNavy(12),
  '--mui-palette-action-disabledBackground': onNavy(20),
  '--mui-palette-chart-blue': `color-mix(in srgb, ${colors.primary.light} 50%, ${colors.common.white})`,
};

export const headerToolbar: SxProps<Theme> = {
  columnGap: 2,
  rowGap: 0.5,
  flexWrap: 'wrap',
  py: 0.5,
  minHeight: { xs: 52 },
};

export const headerTitle: SxProps<Theme> = {
  fontWeight: 700,
  letterSpacing: 1,
  fontSize: '1rem',
  color: 'common.white',
  flexShrink: 0,
};

export const headerStateChip: SxProps<Theme> = {
  bgcolor: 'primary.main',
  color: 'primary.contrastText',
  fontWeight: 700,
  fontSize: '0.72rem',
  letterSpacing: 0.5,
};

export const headerStatusText: SxProps<Theme> = {
  color: 'text.secondary',
  flexShrink: 0,
  maxWidth: 240,
  overflow: 'hidden',
  textOverflow: 'ellipsis',
  whiteSpace: 'nowrap',
};

export const headerCooldownLabel: SxProps<Theme> = {
  color: 'text.secondary',
  fontSize: '0.65rem',
};

export const headerCooldownTrack: SxProps<Theme> = {
  width: 80,
  height: 6,
  bgcolor: 'divider',
  borderRadius: 3,
  overflow: 'hidden',
};

export const headerCooldownBar: SxProps<Theme> = {
  height: '100%',
  bgcolor: colors.chart.blue,
  borderRadius: 3,
  transition: 'width 0.5s ease',
};

export const headerCooldownPct: SxProps<Theme> = {
  color: colors.chart.blue,
  fontSize: '0.65rem',
  fontWeight: 700,
};

export const headerDurationLabel: SxProps<Theme> = {
  display: 'block',
  color: 'text.disabled',
  fontSize: '0.6rem',
  lineHeight: 1,
};

export const headerDurationValue: SxProps<Theme> = {
  fontFamily: 'monospace',
  color: 'text.primary',
  fontSize: '0.78rem',
};

export const headerFrameCounter: SxProps<Theme> = {
  color: 'text.disabled',
  fontSize: '0.6rem',
  fontFamily: 'monospace',
};

export const headerConnectionChip: SxProps<Theme> = {
  fontSize: '0.65rem',
  height: 20,
  flexShrink: 0,
};

/** Network name + signal bars; opens the network details popover. */
export const headerNetworkButton: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  gap: 0.75,
  px: 1,
  py: 0.5,
  borderRadius: 1,
  flexShrink: 0,
  color: 'text.secondary',
  fontSize: '0.75rem',
  '&:hover, &:focus-visible': { bgcolor: 'action.hover' },
};

export const headerNetworkName: SxProps<Theme> = {
  maxWidth: 160,
  overflow: 'hidden',
  textOverflow: 'ellipsis',
  whiteSpace: 'nowrap',
};

export const headerNetworkPopover: SxProps<Theme> = {
  p: 2,
  minWidth: 240,
};

export const headerClock: SxProps<Theme> = {
  color: 'text.secondary',
  fontFamily: 'monospace',
  fontSize: '0.85rem',
};

export const headerLogout: SxProps<Theme> = {
  ml: 1,
  fontSize: '0.7rem',
  color: 'text.secondary',
};

// ─── Spark card ─────────────────────────────────────────────────────────────

export const sparkGaugeBar: SxProps<Theme> = {
  mb: 0.75,
  height: 4,
  borderRadius: 2,
  bgcolor: 'action.disabledBackground',
};

export const sparklineStroke: SxProps<Theme> = {
  '& .MuiLineElement-root': { strokeWidth: 1.5 },
};

// ─── Multi-spark card ───────────────────────────────────────────────────────

export const legendDot = (color: string): SxProps<Theme> => ({
  width: 8,
  height: 8,
  borderRadius: '50%',
  bgcolor: color,
  flexShrink: 0,
});

/** Multi-spark card: a column so the lanes take the height left over. */
export const multiSparkCardRoot: SxProps<Theme> = {
  ...sparkCardRoot as object,
  display: 'flex',
  flexDirection: 'column',
};

// ─── Telemetry line chart ───────────────────────────────────────────────────

export const legendToggle = (isVisible: boolean, color: string): SxProps<Theme> => ({
  display: 'inline-flex',
  alignItems: 'center',
  gap: 0.5,
  cursor: 'pointer',
  userSelect: 'none',
  px: 0.75,
  py: 0.25,
  borderRadius: 1,
  border: '1px solid',
  borderColor: isVisible ? color : 'divider',
  opacity: isVisible ? 1 : 0.4,
  transition: 'opacity 0.15s, border-color 0.15s',
  '&:hover': { opacity: isVisible ? 0.85 : 0.6 },
});

export const legendDotSmall = (isVisible: boolean, color: string): SxProps<Theme> => ({
  width: 8,
  height: 8,
  borderRadius: '50%',
  bgcolor: isVisible ? color : 'text.disabled',
});

// ─── Collapsible panel ──────────────────────────────────────────────────────

export const collapsibleHeader: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  justifyContent: 'space-between',
  px: 1.5,
  py: 0.75,
  cursor: 'pointer',
  userSelect: 'none',
  bgcolor: 'primary.dark',
  '& .MuiTypography-root, & .MuiIconButton-root': { color: 'common.white' },
  '&:hover': { bgcolor: `color-mix(in srgb, ${colors.primary.dark} 85%, ${colors.primary.main})` },
};

/** Title-bar controls, pushed to the right beside the collapse toggle. */
export const collapsibleActions: SxProps<Theme> = {
  ml: 'auto',
  mr: 1,
  cursor: 'default',
};

export const collapsibleToggle: SxProps<Theme> = {
  p: 0.25,
  color: 'text.disabled',
  fontSize: '0.85rem',
};

export const collapsibleBody: SxProps<Theme> = {
  px: 1.5,
  pt: 1.25,
  pb: 1.5,
};

// ─── Console log ────────────────────────────────────────────────────────────

export const consoleBadge: SxProps<Theme> = {
  height: 18,
  fontSize: '0.6rem',
  bgcolor: 'action.hover',
  color: 'text.secondary',
};

export const consoleLiveChip: SxProps<Theme> = {
  height: 18,
  fontSize: '0.6rem',
  cursor: 'pointer',
  bgcolor: `color-mix(in srgb, ${colors.primary.main} 12%, transparent)`,
  color: 'primary.main',
  border: '1px solid',
  borderColor: 'primary.main',
  '&:hover': { bgcolor: `color-mix(in srgb, ${colors.primary.main} 20%, transparent)` },
};

/** Autocomplete on/off chip; outlined and muted when off. */
export const consoleAutocompleteChip = (on: boolean): SxProps<Theme> => (on ? consoleLiveChip : {
  height: 18,
  fontSize: '0.6rem',
  cursor: 'pointer',
  bgcolor: 'transparent',
  color: 'text.disabled',
  border: '1px solid',
  borderColor: 'divider',
  '&:hover': { bgcolor: 'action.hover' },
});

export const consoleClearBtn: SxProps<Theme> = {
  p: 0.5,
  color: 'text.disabled',
  '&:hover': { color: 'text.secondary' },
};

export const consoleTerminal = (fill: boolean): SxProps<Theme> => ({
  ...(fill ? { flex: 1, minHeight: 0 } : { height: 240 }),
  overflowY: 'auto',
  bgcolor: colors.terminal.bg,
  borderRadius: 1,
  p: '10px 14px',
  fontFamily: '"Fira Code", "Cascadia Code", "JetBrains Mono", "Consolas", monospace',
  fontSize: '0.72rem',
  lineHeight: 1.65,
  '&::-webkit-scrollbar':       { width: 5 },
  '&::-webkit-scrollbar-thumb': { backgroundColor: colors.terminal.thumb, borderRadius: 3 },
  '&::-webkit-scrollbar-track': { backgroundColor: 'transparent' },
});

/** Small command buttons in a panel's dark title bar. */
export const commandButtonRow: SxProps<Theme> = {
  display: 'flex',
  gap: 0.75,
  color: 'common.white',
  // Lighter status colours, as in the app bar, to read on the dark bar.
  '--mui-palette-success-main': colors.success.light,
  '--mui-palette-success-mainChannel': colors.success.lightChannel,
  '--mui-palette-warning-main': colors.warning.light,
  '--mui-palette-warning-mainChannel': colors.warning.lightChannel,
  '--mui-palette-error-main': colors.error.light,
  '--mui-palette-error-mainChannel': colors.error.lightChannel,
  '& .MuiButton-root': { minWidth: 0, px: 1, py: 0, fontSize: '0.62rem', lineHeight: 1.9 },
  '& .MuiButton-root.Mui-disabled': { color: onNavy(58), borderColor: onNavy(26) },
};

/** Holds the input row and anchors the suggestions that float above it. */
export const consoleInputArea: SxProps<Theme> = {
  position: 'relative',
};

/** Autocomplete suggestions, floating over the bottom of the terminal. */
export const consoleSuggestions: SxProps<Theme> = {
  position: 'absolute',
  left: 0,
  right: 0,
  bottom: '100%',
  zIndex: 1,
  border: '1px solid',
  borderColor: 'divider',
  boxShadow: 3,
  py: 0.5,
  maxHeight: 168,
  overflowY: 'auto',
  bgcolor: colors.terminal.bg,
  borderRadius: 1,
  fontFamily: '"Fira Code", "Cascadia Code", "JetBrains Mono", "Consolas", monospace',
  fontSize: '0.72rem',
};

export const consoleSuggestion = (selected: boolean): SxProps<Theme> => ({
  display: 'flex',
  gap: 2,
  px: '14px',
  py: '2px',
  cursor: 'pointer',
  bgcolor: selected ? 'action.selected' : 'transparent',
  '&:hover': { bgcolor: 'action.hover' },
});

export const consoleSuggestionName: SxProps<Theme> = {
  color: colors.terminal.text,
  fontFamily: 'inherit',
  fontSize: 'inherit',
  flexShrink: 0,
  minWidth: '26ch',
};

export const consoleSuggestionHelp: SxProps<Theme> = {
  color: colors.terminal.muted,
  fontFamily: 'inherit',
  fontSize: 'inherit',
  overflow: 'hidden',
  textOverflow: 'ellipsis',
  whiteSpace: 'nowrap',
};

/** Command input row under the terminal. */
export const consoleInputRow: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  gap: 1,
  mt: 1,
  px: '14px',
  py: '4px',
  bgcolor: colors.terminal.bg,
  borderRadius: 1,
  fontFamily: '"Fira Code", "Cascadia Code", "JetBrains Mono", "Consolas", monospace',
  fontSize: '0.72rem',
};

export const consolePrompt: SxProps<Theme> = {
  color: colors.terminal.muted,
  fontFamily: 'inherit',
  fontSize: 'inherit',
  userSelect: 'none',
};

export const consoleInput: SxProps<Theme> = {
  flex: 1,
  color: colors.terminal.text,
  fontFamily: 'inherit',
  fontSize: 'inherit',
};

/** Console panel body; stretches to its parent when `fill` is set. */
export const consoleRoot = (fill: boolean): SxProps<Theme> => (
  fill ? { flex: 1, minHeight: 0, display: 'flex', flexDirection: 'column' } : {}
);

export const consoleEmpty: SxProps<Theme> = {
  color: colors.terminal.muted,
  fontFamily: 'inherit',
  fontSize: 'inherit',
};

export const consoleTimestamp: SxProps<Theme> = {
  color: colors.terminal.muted,
  fontFamily: 'inherit',
  fontSize: 'inherit',
  flexShrink: 0,
  userSelect: 'none',
  minWidth: '7ch',
};

export const consoleMessage = (color: string): SxProps<Theme> => ({
  color,
  fontFamily: 'inherit',
  fontSize: 'inherit',
  wordBreak: 'break-word',
  whiteSpace: 'pre-wrap',
  minWidth: 0,
});

/** A remark the console adds to the log: a cut line, or lines that were lost. */
export const consoleNote: SxProps<Theme> = {
  color: colors.terminal.muted,
  fontFamily: 'inherit',
  fontSize: 'inherit',
  fontStyle: 'italic',
};

/** A sent command the log has not answered yet. */
export const consolePending: SxProps<Theme> = {
  color: colors.terminal.muted,
  fontFamily: 'inherit',
  fontSize: 'inherit',
  fontStyle: 'italic',
  wordBreak: 'break-word',
  whiteSpace: 'pre-wrap',
  minWidth: 0,
};

export const consoleClearIcon: SxProps<Theme> = {
  fontSize: '0.75rem',
  lineHeight: 1,
  fontFamily: 'monospace',
};

// ─── Fault history panel ────────────────────────────────────────────────────

export const faultRow = (active: boolean): SxProps<Theme> => ({
  display: 'flex',
  alignItems: 'center',
  gap: 1.5,
  px: 1.25,
  py: 0.75,
  borderRadius: 0.75,
  borderLeft: '3px solid',
  borderLeftColor: active ? 'error.main' : 'success.light',
  bgcolor: active ? `color-mix(in srgb, ${colors.error.main} 8%, transparent)` : 'action.hover',
  fontSize: '0.75rem',
  overflow: 'hidden',
});

export const faultReason = (active: boolean): SxProps<Theme> => ({
  fontFamily: 'monospace',
  fontWeight: 600,
  fontSize: '0.72rem',
  color: active ? 'error.main' : 'text.primary',
  minWidth: 0,
  flexShrink: 1,
  overflow: 'hidden',
  textOverflow: 'ellipsis',
  whiteSpace: 'nowrap',
});

export const faultActiveBadge: SxProps<Theme> = {
  fontWeight: 700,
  color: 'error.contrastText',
  bgcolor: 'error.main',
  px: 0.75,
  py: 0.15,
  borderRadius: 0.5,
  fontSize: '0.62rem',
  letterSpacing: 0.5,
  flexShrink: 0,
  whiteSpace: 'nowrap',
};

export const faultPaginationBtn: SxProps<Theme> = {
  fontSize: '0.75rem',
  width: 28,
  height: 28,
};

// ─── Accel sparklines ───────────────────────────────────────────────────────

export const motionChip = (motion: boolean): SxProps<Theme> => ({
  fontSize: '0.6rem',
  height: 18,
  bgcolor: motion ? 'warning.main' : 'success.main',
  color: motion ? 'warning.contrastText' : 'success.contrastText',
  fontWeight: 700,
  letterSpacing: 0.8,
});

export const motionChipWrapper: SxProps<Theme> = {
  mb: 1,
};

export const accelGrid: SxProps<Theme> = {
  display: 'grid',
  gridTemplateColumns: 'repeat(2, 1fr)',
  gridTemplateRows: '1fr 1fr',
  gap: 1,
};

/** Grid cell that fills both rows. */
export const accelTallCell: SxProps<Theme> = {
  ...gridCell as object,
  gridRow: 'span 2',
};

// ─── App layout ─────────────────────────────────────────────────────────────

/** Stack of titled tile groups in the Quick Read panel. */
export const quickReadGroups: SxProps<Theme> = {
  display: 'flex',
  flexDirection: 'column',
  gap: 1.5,
};

export const quickReadGroupTitle: SxProps<Theme> = {
  display: 'block',
  mb: 0.5,
  color: 'text.secondary',
  fontSize: '0.62rem',
  fontWeight: 700,
  letterSpacing: 0.8,
  textTransform: 'uppercase',
};

export const quickReadContainer: SxProps<Theme> = {
  display: 'flex',
  gap: 1.5,
  flexWrap: 'wrap',
  alignContent: 'flex-start',
};

export const tileValueColored = (color: string): SxProps<Theme> => ({
  ...tileValue as object,
  color,
});

// ─── Header bar (additional) ────────────────────────────────────────────────

export const headerCooldownGroup: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  gap: 0.75,
  flexShrink: 0,
};

export const headerCooldownBarFill = (pct: number): SxProps<Theme> => ({
  ...headerCooldownBar as object,
  width: `${pct}%`,
});

export const headerSpacer: SxProps<Theme> = {
  flex: 1,
};

export const headerDurationGroup: SxProps<Theme> = {
  display: 'flex',
  gap: 2,
  alignItems: 'center',
};

export const headerDurationBlock: SxProps<Theme> = {
  minWidth: 64,
  textAlign: 'right',
};

// ─── Spark card (additional) ────────────────────────────────────────────────

export const sparkCardWarn = (warn: boolean): SxProps<Theme> => ({
  ...sparkCardRoot as object,
  borderColor: warn ? 'warning.dark' : 'divider',
});

export const sparkCurrentValue = (warn: boolean, color: string): SxProps<Theme> => ({
  color: warn ? 'warning.light' : color,
  fontWeight: 700,
  fontSize: '0.75rem',
});

export const sparkGaugeBarWithColor = (warn: boolean, color: string): SxProps<Theme> => ({
  ...sparkGaugeBar as object,
  '& .MuiLinearProgress-bar': { bgcolor: warn ? 'warning.main' : color },
});

// ─── Multi-spark card (additional) ──────────────────────────────────────────

export const legendChipRow: SxProps<Theme> = {
  display: 'flex',
  gap: 1.5,
  mb: 0.5,
  flexWrap: 'wrap',
};

export const legendChipItem: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  gap: 0.4,
};

export const legendChipLabel: SxProps<Theme> = {
  fontSize: '0.62rem',
  color: 'text.secondary',
  fontWeight: 600,
};

export const legendChipValue = (color: string): SxProps<Theme> => ({
  fontSize: '0.68rem',
  color,
  fontWeight: 700,
});

/** One lane per series, spread over the card's height. */
export const sparkLanes: SxProps<Theme> = {
  flex: 1,
  display: 'flex',
  flexDirection: 'column',
  justifyContent: 'space-around',
  gap: 0.5,
};

// ─── Vibration wave (additional) ────────────────────────────────────────────

export const vibrationFreqValue: SxProps<Theme> = {
  color: colors.chart.violet,
  fontWeight: 700,
  fontSize: '0.75rem',
};

// ─── History range toggle ───────────────────────────────────────────────────

export const rangeToggleRow: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  justifyContent: 'flex-end',
  gap: 1.5,
};

export const rangeToggleButton: SxProps<Theme> = {
  px: 1.25,
  py: 0.25,
  fontSize: '0.7rem',
  textTransform: 'none',
};

// ─── Telemetry line chart (additional) ──────────────────────────────────────

/** Room for the legend row above a plot of the given height. */
export const chartContainer = (plotHeight: number): SxProps<Theme> => ({
  width: '100%',
  minHeight: plotHeight + 60,
});

export const chartLegendRow: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  mb: 0.5,
  gap: 1,
  flexWrap: 'wrap',
};

export const chartTitle: SxProps<Theme> = {
  ...panelTitle as object,
  mr: 1,
};

export const legendToggleLabel = (isVisible: boolean): SxProps<Theme> => ({
  fontSize: '0.65rem',
  color: isVisible ? 'text.primary' : 'text.disabled',
});

// ─── System sparklines ──────────────────────────────────────────────────────

export const sparkWrapRow: SxProps<Theme> = {
  display: 'flex',
  gap: 1,
  flexWrap: 'wrap',
};

// ─── Console log (additional) ───────────────────────────────────────────────

export const consoleHeaderRow: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  mb: 1,
  gap: 1,
};

export const consoleTitle: SxProps<Theme> = {
  ...panelTitle as object,
  flex: 1,
};

/** How a console line shows: on its own, part of a command block, picked, or dimmed by a pick. */
export type ConsoleRowState = 'plain' | 'block' | 'picked' | 'dimmed';

export const consoleEntryRow = (state: ConsoleRowState): SxProps<Theme> => ({
  display: 'flex',
  gap: '10px',
  alignItems: 'baseline',
  minWidth: 0,
  // Reaches into the terminal's padding so the picked bar clears the text.
  mx: '-8px',
  px: '8px',
  ...(state === 'dimmed' && { opacity: 0.4 }),
  ...(state !== 'plain' && { cursor: 'pointer' }),
  ...(state === 'block' && {
    '&:hover': { bgcolor: `color-mix(in srgb, ${colors.terminal.command} 8%, transparent)` },
  }),
  ...(state === 'picked' && {
    bgcolor: `color-mix(in srgb, ${colors.terminal.command} 14%, transparent)`,
    boxShadow: `inset 2px 0 0 ${colors.terminal.command}`,
  }),
  '&:focus-visible': { outline: `1px solid ${colors.terminal.command}` },
});

// ─── Fault history panel (additional) ───────────────────────────────────────

export const faultList: SxProps<Theme> = {
  display: 'flex',
  flexDirection: 'column',
  gap: 0.75,
};

export const faultTimestamp: SxProps<Theme> = {
  color: 'text.secondary',
  whiteSpace: 'nowrap',
  flexShrink: 0,
};

export const faultArrow: SxProps<Theme> = {
  color: 'text.disabled',
  flexShrink: 0,
};

export const faultClearedBy: SxProps<Theme> = {
  color: 'text.disabled',
  fontStyle: 'italic',
  ml: 'auto',
  whiteSpace: 'nowrap',
  flexShrink: 0,
};

export const faultPagination: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  justifyContent: 'center',
  gap: 1,
  mt: 1.5,
};

export const faultPageLabel: SxProps<Theme> = {
  color: 'text.secondary',
  fontSize: '0.7rem',
};

// ─── Skeleton helpers ──────────────────────────────────────────────────────

export const skeletonCentered: SxProps<Theme> = {
  mx: 'auto',
};

export const skeletonFaultRow: SxProps<Theme> = {
  borderRadius: 0.75,
};

export const skeletonConsoleFlex: SxProps<Theme> = {
  flex: 1,
};

export const skeletonConsoleDarkTimestamp: SxProps<Theme> = {
  bgcolor: colors.terminal.skeleton,
  flexShrink: 0,
};

export const skeletonConsoleDarkLine: SxProps<Theme> = {
  bgcolor: colors.terminal.skeleton,
  flex: 1,
};

// ─── Header network menu ────────────────────────────────────────────────────

/** Two-column label / value grid in the header network menu. */
export const networkGrid: SxProps<Theme> = {
  display: 'grid',
  gridTemplateColumns: 'max-content 1fr',
  columnGap: 2,
  rowGap: 0.75,
  alignItems: 'center',
};

export const networkLabel: SxProps<Theme> = {
  color: 'text.secondary',
  fontSize: '0.62rem',
  letterSpacing: 0.5,
  textTransform: 'uppercase',
};

export const networkValue: SxProps<Theme> = {
  fontFamily: 'monospace',
  fontSize: '0.85rem',
  minWidth: 0,
  overflowWrap: 'anywhere',
};

export const signalMeter: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'flex-end',
  gap: '2px',
  height: 14,
};

/** One bar of the signal meter; bars get taller left to right. */
export const signalBar = (barIndex: number, lit: boolean, color: string): SxProps<Theme> => ({
  width: 4,
  height: `${40 + barIndex * 20}%`,
  borderRadius: '1px',
  bgcolor: lit ? color : 'action.disabledBackground',
});

// ─── Console view ───────────────────────────────────────────────────────────

/** Fills the content area (console view). */
export const fillView: SxProps<Theme> = {
  ...card as object,
  p: 1.5,
  flex: 1,
  minHeight: 260,
  display: 'flex',
  flexDirection: 'column',
};

// ─── Theme toggle ───────────────────────────────────────────────────────────

export const themeModeButton: SxProps<Theme> = {
  px: 0.75,
  py: 0.4,
  fontSize: '1rem',
};

// ─── Stacked charts ─────────────────────────────────────────────────────────

export const stackedCharts: SxProps<Theme> = {
  display: 'flex',
  flexDirection: 'column',
  gap: 2,
};

// ─── State pipeline ─────────────────────────────────────────────────────────

export const pipelineSummary: SxProps<Theme> = {
  display: 'flex',
  flexWrap: 'wrap',
  columnGap: 4,
  rowGap: 1.5,
  mb: 1.5,
};

export const pipelineFigure: SxProps<Theme> = {
  minWidth: 96,
  display: 'flex',
  flexDirection: 'column',
  alignItems: 'flex-start',
  gap: 0.25,
};

export const pipelineFigureValue: SxProps<Theme> = {
  fontSize: '1.25rem',
  fontWeight: 700,
  fontVariantNumeric: 'tabular-nums',
};

/** State description; takes the rest of the summary row. */
export const pipelineStatus: SxProps<Theme> = {
  ...pipelineFigure as object,
  flex: '1 1 240px',
  minWidth: 0,
};

/** One bold line the height of the other figures, cut short when it does not fit. */
export const pipelineStatusText = (fault: boolean): SxProps<Theme> => ({
  maxWidth: '100%',
  fontSize: '0.875rem',
  fontWeight: 700,
  lineHeight: '1.875rem',
  color: fault ? 'error.main' : 'text.secondary',
  overflow: 'hidden',
  textOverflow: 'ellipsis',
  whiteSpace: 'nowrap',
});

export const pipelineStepper: SxProps<Theme> = {
  display: { xs: 'none', md: 'flex' },
};

export const pipelineCompact: SxProps<Theme> = {
  display: { xs: 'flex', md: 'none' },
  flexDirection: 'column',
  gap: 0.5,
};

// ─── Health panel ───────────────────────────────────────────────────────────

export const healthSections: SxProps<Theme> = {
  display: 'flex',
  flexDirection: 'column',
  gap: 2,
};

export const healthGrid: SxProps<Theme> = {
  display: 'grid',
  gridTemplateColumns: 'repeat(auto-fill, minmax(150px, 1fr))',
  gap: 1,
};

export const healthItem: SxProps<Theme> = {
  display: 'flex',
  alignItems: 'center',
  gap: 1,
  p: 0.75,
  border: '1px solid',
  borderColor: 'divider',
  borderRadius: 1,
};

export const healthIcon = (tone: 'ok' | 'off' | 'warn' | 'error' | 'unknown'): SxProps<Theme> => ({
  color: {
    ok: 'success.main', off: 'text.secondary', warn: 'warning.main', error: 'error.main', unknown: 'text.disabled',
  }[tone],
});

export const healthLabel: SxProps<Theme> = {
  display: 'block',
  color: 'text.secondary',
  lineHeight: 1.3,
};

export const healthValue: SxProps<Theme> = {
  fontSize: '0.8rem',
  fontWeight: 600,
};

export const healthFacts: SxProps<Theme> = {
  display: 'flex',
  flexWrap: 'wrap',
  columnGap: 3,
  rowGap: 1,
};

export const healthFact: SxProps<Theme> = {
  minWidth: 110,
};

// ─── Events list ────────────────────────────────────────────────────────────

export const eventList: SxProps<Theme> = {
  listStyle: 'none',
  m: 0,
  p: 0,
  maxHeight: 260,
  overflowY: 'auto',
};

export const eventRow = (fault: boolean): SxProps<Theme> => ({
  display: 'flex',
  gap: 1.5,
  py: 0.5,
  borderBottom: '1px solid',
  borderColor: 'divider',
  fontSize: '0.75rem',
  color: fault ? 'error.main' : 'text.primary',
  fontWeight: fault ? 600 : 400,
});

export const eventTime: SxProps<Theme> = {
  color: 'text.secondary',
  fontVariantNumeric: 'tabular-nums',
  flexShrink: 0,
};

/** Dims the content while the link is down; laid over it so nothing moves. */
export const connectionOverlay: SxProps<Theme> = {
  position: 'absolute',
  inset: 0,
  zIndex: 10,
  display: 'flex',
  alignItems: 'flex-start',
  justifyContent: 'center',
  p: 2,
  backgroundColor: (theme) => alpha(theme.palette.background.default, 0.6),
  // the views stay scrollable underneath
  pointerEvents: 'none',
};

export const connectionAlert: SxProps<Theme> = {
  boxShadow: 4,
  maxWidth: 520,
};

export const sparkEmpty = (height: number): SxProps<Theme> => ({
  height,
  display: 'flex',
  alignItems: 'center',
  justifyContent: 'center',
  color: 'text.disabled',
  fontSize: '0.75rem',
});

/** Keeps the rotated unit label clear of the tick labels. */
export const chartAxisLabel = {
  '& .MuiChartsAxis-left .MuiChartsAxis-label': { transform: 'translateX(-14px)' },
};

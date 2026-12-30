/**
 * @file theme.ts
 * @brief MUI theme with light and dark colour schemes, exposed as CSS variables.
 */

import { createTheme } from '@mui/material/styles';
import type {} from '@mui/material/themeCssVarsAugmentation';
import { DARK_CHART, LIGHT_CHART, type ChartPalette } from './chartColors';

// ─── Custom palette sections ────────────────────────────────────────────────

/** Console log colours. */
export interface TerminalPalette {
  bg: string;
  text: string;
  muted: string;
  error: string;
  warn: string;
  ok: string;
  /** A command the board received. */
  command: string;
  thumb: string;
  skeleton: string;
}

declare module '@mui/material/styles' {
  interface Palette {
    chart: ChartPalette;
    terminal: TerminalPalette;
  }
  interface PaletteOptions {
    chart?: ChartPalette;
    terminal?: TerminalPalette;
  }
}

// ─── Theme ──────────────────────────────────────────────────────────────────

export const theme = createTheme({
  cssVariables: { colorSchemeSelector: 'class' },
  colorSchemes: {
    light: {
      palette: {
        primary:    { main: '#0277bd', dark: '#0f3d68' },
        secondary:  { main: '#7b1fa2' },
        background: { default: '#e3eaf2', paper: '#ffffff' },
        text:       { primary: '#1a2638', secondary: '#546e7a' },
        divider: 'rgba(28,52,84,0.17)',
        chart: LIGHT_CHART,
        terminal: {
          bg: '#eef3f8', text: '#2f3747', muted: '#6e7781', error: '#c93c37',
          warn: '#8a6100', ok: '#11735c', command: '#0b62a8', thumb: '#b9c3cf', skeleton: '#dbe3ec',
        },
      },
    },
    dark: {
      palette: {
        primary:    { main: '#4aa8e8', dark: '#1b4a75' },
        secondary:  { main: '#ba68c8' },
        background: { default: '#121212', paper: '#1b1b1d' },
        text:       { primary: '#e6e8eb', secondary: '#9aa4ae' },
        divider: 'rgba(255,255,255,0.11)',
        chart: DARK_CHART,
        terminal: {
          bg: '#0d1117', text: '#a9b1d6', muted: '#6b7380', error: '#f47067',
          warn: '#e2b714', ok: '#57c7a9', command: '#79b8ff', thumb: '#30363d', skeleton: '#161b22',
        },
      },
    },
  },
  typography: {
    fontFamily: '"Inter", "Roboto", "Helvetica", "Arial", sans-serif',
    fontSize: 13,
  },
  components: {
    MuiCssBaseline: {
      styleOverrides: (t) => ({
        body: {
          scrollbarColor: `${t.vars!.palette.action.disabled} ${t.vars!.palette.background.default}`,
        },
      }),
    },
    MuiPaper: {
      defaultProps: { elevation: 0 },
      styleOverrides: {
        // Dark mode tints elevated paper with a gradient by default; keep surfaces flat.
        root: ({ theme: t }) => ({ backgroundImage: 'none', border: `1px solid ${t.vars!.palette.divider}` }),
      },
    },
  },
});

/** CSS-variable references that follow the active scheme. */
export const colors = theme.vars!.palette;

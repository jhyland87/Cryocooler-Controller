/**
 * @file errorColors.ts
 * @brief Plain colours for the error screen, which renders without the MUI theme.
 */

/** Colours used by ErrorBoundary. */
export interface ErrorColors {
  bg: string;
  text: string;
  muted: string;
  error: string;
  panel: string;
  border: string;
  button: string;
  buttonText: string;
}

const LIGHT: ErrorColors = {
  bg: '#f4f6f8', text: '#1a2638', muted: '#546e7a', error: '#c62828',
  panel: '#ffffff', border: '#d5dbe1', button: '#0277bd', buttonText: '#ffffff',
};

const DARK: ErrorColors = {
  bg: '#121212', text: '#e6edf3', muted: '#8b949e', error: '#f85149',
  panel: '#1b1b1d', border: '#30363d', button: '#1f6feb', buttonText: '#ffffff',
};

/** Colours for the stored theme mode, or the system preference. */
export function errorColors(): ErrorColors {
  let mode: string | null = null;
  try {
    mode = window.localStorage.getItem('mui-mode');
  } catch {
    // Storage blocked: follow the system.
  }
  const followSystem = mode !== 'light' && mode !== 'dark';
  const dark = followSystem ? window.matchMedia('(prefers-color-scheme: dark)').matches : mode === 'dark';
  return dark ? DARK : LIGHT;
}

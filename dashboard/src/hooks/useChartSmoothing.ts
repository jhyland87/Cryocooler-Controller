/**
 * @file useChartSmoothing.ts
 * @brief Chart line setting: straight segments between samples, or a smooth curve.
 */

import { createContext } from 'preact';
import { useCallback, useContext, useState } from 'preact/hooks';

// ─── Configuration ────────────────────────────────────────────────────────────

/** localStorage key for the setting; '1' means smooth. */
const SMOOTH_KEY = 'chart-smooth';

/** Line shapes for MUI X charts. monotoneX never overshoots the samples. */
export type ChartCurve = 'linear' | 'monotoneX';

// ─── Context ──────────────────────────────────────────────────────────────────

/** True when chart lines are drawn as smooth curves. Provided by App. */
export const ChartSmoothingContext = createContext(false);

/** Curve type for the current setting. Gaps in the data stay gaps either way. */
export function useChartCurve(): ChartCurve {
  return useContext(ChartSmoothingContext) ? 'monotoneX' : 'linear';
}

// ─── Stored setting ───────────────────────────────────────────────────────────

function storedSmooth(): boolean {
  try {
    return window.localStorage.getItem(SMOOTH_KEY) === '1';
  } catch {
    return false;
  }
}

/** The setting and its toggle; the choice is kept in localStorage. */
export function useChartSmoothing(): { smooth: boolean; toggleSmooth: () => void } {
  const [smooth, setSmooth] = useState(storedSmooth);

  const toggleSmooth = useCallback(() => {
    setSmooth((current) => {
      try {
        window.localStorage.setItem(SMOOTH_KEY, current ? '0' : '1');
      } catch {
        // Storage blocked: the choice lasts until reload.
      }
      return !current;
    });
  }, []);

  return { smooth, toggleSmooth };
}

/**
 * @file useDashboardReload.ts
 * @brief Reload the page when the board serves a newer dashboard than the one loaded.
 */

import { useEffect } from 'preact/hooks';

// ─── Configuration ────────────────────────────────────────────────────────────

/** Session storage key: the board build this tab last reloaded for. */
const RELOADED_FOR_KEY = 'dashboard-build-reloaded';

// ─── Helpers ──────────────────────────────────────────────────────────────────

/** Build ID stamped into this page by scripts/embed_web.py; undefined on the dev server. */
function pageBuild(): string | undefined {
  const content = document.querySelector('meta[name="dashboard-build"]')?.getAttribute('content');
  return content && !content.startsWith('{{') ? content : undefined;
}

/** Record the build being reloaded for. False when it was already tried or cannot be stored. */
function claimReload(boardBuild: string): boolean {
  try {
    if (sessionStorage.getItem(RELOADED_FOR_KEY) === boardBuild) return false;
    sessionStorage.setItem(RELOADED_FOR_KEY, boardBuild);
    return true;
  } catch {
    return false;
  }
}

// ─── Hook ─────────────────────────────────────────────────────────────────────

/**
 * Reload the page once when the board reports a dashboard build other than the
 * one this page was loaded with, e.g. after an OTA update that changed the
 * dashboard. A firmware-only update keeps the build ID, so nothing happens.
 *
 * @param boardBuild  `firmware.dashboard_build` from telemetry; undefined until known.
 */
export function useDashboardReload(boardBuild: string | undefined): void {
  useEffect(() => {
    if (boardBuild === undefined) return;
    const loadedBuild = pageBuild();
    if (loadedBuild === undefined || loadedBuild === boardBuild) return;
    // One reload per board build, so a stale cached page cannot loop.
    if (!claimReload(boardBuild)) return;
    window.location.reload();
  }, [boardBuild]);
}

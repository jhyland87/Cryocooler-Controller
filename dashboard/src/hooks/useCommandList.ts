/**
 * @file useCommandList.ts
 * @brief Loads the console commands the device accepts, for autocomplete.
 */

import { useState, useEffect } from 'preact/hooks';
import type { ConsoleCommand } from '../types/hooks';
import { deviceFetch } from '../utils/esp32Host';

function isConsoleCommand(value: unknown): value is ConsoleCommand {
  const item = value as ConsoleCommand | null;
  return typeof item?.name === 'string' && typeof item.help === 'string';
}

/**
 * Fetches GET /api/commands on each (re)connect, since a reflash can change
 * the list. Empty until the first answer, and autocomplete then offers nothing.
 *
 * @param connectionCount  Bumped on every (re)connect; 0 until connected.
 */
export function useCommandList(connectionCount: number): ConsoleCommand[] {
  const [commands, setCommands] = useState<ConsoleCommand[]>([]);

  useEffect(() => {
    if (connectionCount === 0) return undefined;
    let cancelled = false;
    (async () => {
      try {
        const res = await deviceFetch('/api/commands');
        if (!res.ok) return;
        const json: unknown = await res.json();
        if (cancelled || !Array.isArray(json)) return;
        setCommands(json.filter(isConsoleCommand).sort((a, b) => a.name.localeCompare(b.name)));
      } catch {
        // Unreachable or not JSON: keep the list we have.
      }
    })();
    return () => { cancelled = true; };
  }, [connectionCount]);

  return commands;
}

/**
 * @file useNow.ts
 * @brief A clock that ticks every second, so time axes move without data.
 */

import { useEffect, useState } from 'preact/hooks';

/** Current time in ms, refreshed every `periodMs`. */
export function useNow(periodMs = 1_000): number {
  const [now, setNow] = useState(() => Date.now());

  useEffect(() => {
    const id = setInterval(() => setNow(Date.now()), periodMs);
    return () => clearInterval(id);
  }, [periodMs]);

  return now;
}

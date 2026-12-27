/**
 * @file useHashView.ts
 * @brief Current view from the URL hash (`#/thermal`). The query string is left alone.
 */

import { useEffect, useState } from 'preact/hooks';
import type { ViewId } from '../types/components';

/** Every view, in navigation order. */
export const VIEW_IDS: readonly ViewId[] = ['overview', 'thermal', 'power', 'cooling', 'vibration', 'system', 'console'];

/** View named by the hash; 'overview' when it names none. */
function viewFromHash(): ViewId {
  const name = window.location.hash.replace(/^#\/?/, '');
  return VIEW_IDS.find((id) => id === name) ?? 'overview';
}

/** The view in the URL hash, updated as it changes. */
export function useHashView(): ViewId {
  const [view, setView] = useState<ViewId>(viewFromHash);

  useEffect(() => {
    const update = () => setView(viewFromHash());
    window.addEventListener('hashchange', update);
    return () => window.removeEventListener('hashchange', update);
  }, []);

  return view;
}

/**
 * @file EventsList.tsx
 * @brief State changes and faults, newest first, in local time.
 */

import Box from '@mui/material/Box';
import Typography from '@mui/material/Typography';
import type { DashboardEvent } from '../types/components';
import * as sx from '../theme/styles';

/** Time of day; with the date when it isn't today. */
function formatWhen(t: number | null, nowMs: number): string {
  if (t === null) return '-';
  const when = new Date(t);
  const time = when.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit', hour12: false });
  if (when.toDateString() === new Date(nowMs).toDateString()) return time;
  return `${when.toLocaleDateString([], { month: 'short', day: 'numeric' })} ${time}`;
}

/** Scrolling list of events. */
export function EventsList({ events, nowMs }: { events: DashboardEvent[]; nowMs: number }) {
  if (events.length === 0) {
    return <Typography variant="body2" color="text.disabled">No events recorded</Typography>;
  }
  return (
    <Box component="ul" sx={sx.eventList}>
      {events.map((event, index) => (
        <Box component="li" key={`${event.t}-${event.text}-${index}`} sx={sx.eventRow(event.kind === 'fault')}>
          <Box component="time" sx={sx.eventTime}>{formatWhen(event.t, nowMs)}</Box>
          <span>{event.text}</span>
        </Box>
      ))}
    </Box>
  );
}

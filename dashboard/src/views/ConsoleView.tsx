/**
 * @file ConsoleView.tsx
 * @brief Full-height device log.
 */

import Box from '@mui/material/Box';
import { ConsoleLog } from '../components/ConsoleLog';
import * as sx from '../theme/styles';
import type { ViewProps } from '../types/components';

/** Log view. */
export function ConsoleView({ logs, clearLogs, loading }: ViewProps) {
  return (
    <Box sx={sx.fillView}>
      <ConsoleLog entries={logs} onClear={clearLogs} loading={loading} fill />
    </Box>
  );
}

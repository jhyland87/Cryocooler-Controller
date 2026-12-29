/**
 * @file ConsoleView.tsx
 * @brief Full-height device log with a command input.
 */

import Box from '@mui/material/Box';
import { ConsoleLog } from '../components/ConsoleLog';
import * as sx from '../theme/styles';
import type { ViewProps } from '../types/components';

/** Log and command view. */
export function ConsoleView({ logs, clearLogs, loading, sendCommand, connected, commands }: ViewProps) {
  return (
    <Box sx={sx.fillView}>
      <ConsoleLog
        entries={logs}
        onClear={clearLogs}
        loading={loading}
        onSend={sendCommand}
        connected={connected}
        commands={commands}
        fill
      />
    </Box>
  );
}

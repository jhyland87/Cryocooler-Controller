/**
 * @file CommandButtons.tsx
 * @brief Small panel title-bar buttons that each send one fixed console command to the device.
 */

import { useState, useEffect, useCallback } from 'preact/hooks';
import Box from '@mui/material/Box';
import Button from '@mui/material/Button';
import type { CommandAction, CommandButtonsProps } from '../types/components';
import * as sx from '../theme/styles';

// ─── Configuration ────────────────────────────────────────────────────────────

/** How long (ms) a confirm-first button stays armed after the first click. */
const CONFIRM_WINDOW_MS = 4000;

// ─── Components ───────────────────────────────────────────────────────────────

function CommandButton({ action, onSend, connected }: {
  action:    CommandAction;
  onSend:    (line: string) => boolean;
  connected: boolean;
}) {
  const [armed, setArmed] = useState(false);

  useEffect(() => {
    if (!armed) return undefined;
    const timer = setTimeout(() => setArmed(false), CONFIRM_WINDOW_MS);
    return () => clearTimeout(timer);
  }, [armed]);

  const handleClick = useCallback(() => {
    if (action.confirm && !armed) {
      setArmed(true);
      return;
    }
    setArmed(false);
    onSend(action.command);
  }, [action, armed, onSend]);

  return (
    <Button
      size="small"
      variant={armed ? 'contained' : 'outlined'}
      color={action.color ?? 'inherit'}
      disabled={!connected || action.disabled}
      onClick={handleClick}
      title={`Sends '${action.command}'`}
    >
      {armed ? `Confirm ${action.label.toLowerCase()}` : action.label}
    </Button>
  );
}

/** Buttons for a set of device commands; confirm-first ones need a second click. */
export function CommandButtons({ actions, onSend, connected }: CommandButtonsProps) {
  return (
    <Box sx={sx.commandButtonRow}>
      {actions.map((action) => (
        <CommandButton key={action.command} action={action} onSend={onSend} connected={connected} />
      ))}
    </Box>
  );
}

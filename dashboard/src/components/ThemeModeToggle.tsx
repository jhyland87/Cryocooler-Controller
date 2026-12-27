/**
 * @file ThemeModeToggle.tsx
 * @brief System / Light / Dark picker. MUI stores the choice in localStorage.
 */

import ToggleButton from '@mui/material/ToggleButton';
import ToggleButtonGroup from '@mui/material/ToggleButtonGroup';
import { useColorScheme } from '@mui/material/styles';
import * as sx from '../theme/styles';
import { DarkModeIcon, LightModeIcon, SystemModeIcon } from './icons';

type ThemeMode = 'system' | 'light' | 'dark';

const MODES = [
  { id: 'system', label: 'System theme', Icon: SystemModeIcon },
  { id: 'light',  label: 'Light theme',  Icon: LightModeIcon },
  { id: 'dark',   label: 'Dark theme',   Icon: DarkModeIcon },
] as const;

/** Three-way theme picker. */
export function ThemeModeToggle() {
  const { mode, setMode } = useColorScheme();

  return (
    <ToggleButtonGroup
      size="small"
      exclusive
      value={mode ?? 'system'}
      aria-label="Theme"
      onChange={(_event: unknown, next: ThemeMode | null) => {
        if (next !== null) setMode(next);
      }}
    >
      {MODES.map(({ id, label, Icon }) => (
        <ToggleButton key={id} value={id} aria-label={label} title={label} sx={sx.themeModeButton}>
          <Icon fontSize="inherit" />
        </ToggleButton>
      ))}
    </ToggleButtonGroup>
  );
}

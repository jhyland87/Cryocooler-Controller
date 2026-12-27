/**
 * @file Navigation.tsx
 * @brief View navigation: a side rail on wide screens, a bottom bar on narrow ones.
 */

import { useState } from 'preact/hooks';
import BottomNavigation from '@mui/material/BottomNavigation';
import BottomNavigationAction from '@mui/material/BottomNavigationAction';
import Box from '@mui/material/Box';
import IconButton from '@mui/material/IconButton';
import ListItemButton from '@mui/material/ListItemButton';
import { VIEW_IDS } from '../hooks/useHashView';
import type { NavProps, ViewId } from '../types/components';
import * as sx from '../theme/styles';
import {
  CollapseIcon, ConsoleIcon, CoolingIcon, ExpandIcon, OverviewIcon,
  PowerIcon, SystemIcon, ThermalIcon, VibrationIcon,
} from './icons';

// ─── Items ────────────────────────────────────────────────────────────────────

const ITEMS = {
  overview:  { label: 'Overview',  Icon: OverviewIcon },
  thermal:   { label: 'Thermal',   Icon: ThermalIcon },
  power:     { label: 'Power',     Icon: PowerIcon },
  cooling:   { label: 'Cooling',   Icon: CoolingIcon },
  vibration: { label: 'Vibration', Icon: VibrationIcon },
  system:    { label: 'System',    Icon: SystemIcon },
  console:   { label: 'Console',   Icon: ConsoleIcon },
} satisfies Record<ViewId, unknown>;

/** localStorage key for the collapsed rail. */
const COLLAPSED_KEY = 'nav-collapsed';

function storedCollapsed(): boolean {
  try {
    return window.localStorage.getItem(COLLAPSED_KEY) === '1';
  } catch {
    return false;
  }
}

// ─── Components ───────────────────────────────────────────────────────────────

/** Permanent left rail, collapsible to icons. */
export function NavRail({ view }: NavProps) {
  const [collapsed, setCollapsed] = useState(storedCollapsed);

  const toggle = () => {
    const next = !collapsed;
    setCollapsed(next);
    try {
      window.localStorage.setItem(COLLAPSED_KEY, next ? '1' : '0');
    } catch {
      // Storage blocked: the choice lasts until reload.
    }
  };

  return (
    <Box component="nav" aria-label="Views" sx={sx.navRail(collapsed)}>
      {VIEW_IDS.map((id) => {
        const { label, Icon } = ITEMS[id];
        return (
          <ListItemButton
            key={id}
            component="a"
            href={`#/${id}`}
            selected={view === id}
            aria-current={view === id ? 'page' : undefined}
            aria-label={label}
            title={collapsed ? label : undefined}
            sx={sx.navItem(collapsed)}
          >
            <Icon fontSize="small" />
            {!collapsed && <span>{label}</span>}
          </ListItemButton>
        );
      })}
      <IconButton
        size="small"
        onClick={toggle}
        aria-label={collapsed ? 'Expand navigation' : 'Collapse navigation'}
        sx={sx.navCollapseButton}
      >
        {collapsed ? <ExpandIcon fontSize="small" /> : <CollapseIcon fontSize="small" />}
      </IconButton>
    </Box>
  );
}

/** Bottom bar for narrow screens. */
export function NavBottomBar({ view }: NavProps) {
  return (
    <BottomNavigation component="nav" aria-label="Views" showLabels value={view} sx={sx.bottomNav}>
      {VIEW_IDS.map((id) => {
        const { label, Icon } = ITEMS[id];
        return (
          <BottomNavigationAction
            key={id}
            value={id}
            label={label}
            icon={<Icon fontSize="small" />}
            href={`#/${id}`}
            sx={sx.bottomNavItem}
          />
        );
      })}
    </BottomNavigation>
  );
}

/**
 * @file icons.tsx
 * @brief The few icons the shell needs (@mui/icons-material is not a dependency).
 */

import SvgIcon, { type SvgIconProps } from '@mui/material/SvgIcon';

/** 24x24 outline icon from stroke path data. */
function outlineIcon(path: string) {
  return function Icon(props: SvgIconProps) {
    return (
      <SvgIcon {...props}>
        <path d={path} fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" />
      </SvgIcon>
    );
  };
}

export const OverviewIcon = outlineIcon('M4 4h7v7H4z M13 4h7v7h-7z M4 13h7v7H4z M13 13h7v7h-7z');
export const ThermalIcon = outlineIcon('M10 14V5a2 2 0 0 1 4 0v9a4 4 0 1 1-4 0z M12 9v8');
export const PowerIcon = outlineIcon('M13 3 5 13h6l-1 8 8-10h-6z');
export const CoolingIcon = outlineIcon('M12 3v18 M4.2 7.5l15.6 9 M19.8 7.5l-15.6 9 M9 4.5 12 7l3-2.5 M9 19.5 12 17l3 2.5');
export const VibrationIcon = outlineIcon('M3 12h3l2-7 4 14 3-10 2 3h4');
export const SystemIcon = outlineIcon('M6 6h12v12H6z M10 10h4v4h-4z M9 3v3 M15 3v3 M9 18v3 M15 18v3 M3 9h3 M3 15h3 M18 9h3 M18 15h3');
export const ConsoleIcon = outlineIcon('M3 5h18v14H3z M7 9l3 3-3 3 M12 15h5');
export const LightModeIcon = outlineIcon('M12 8a4 4 0 1 0 0 8 4 4 0 0 0 0-8z M12 2v2 M12 20v2 M2 12h2 M20 12h2 M5 5l1.5 1.5 M17.5 17.5 19 19 M19 5l-1.5 1.5 M6.5 17.5 5 19');
export const DarkModeIcon = outlineIcon('M20 14.5A8.5 8.5 0 0 1 9.5 4a8.5 8.5 0 1 0 10.5 10.5z');
export const SystemModeIcon = outlineIcon('M3 5h18v11H3z M9 20h6 M12 16v4');
export const SmoothCurveIcon = outlineIcon('M3 17c4 0 4-10 9-10s5 10 9 10');
export const CollapseIcon = outlineIcon('M14 6l-6 6 6 6');
export const ExpandIcon = outlineIcon('M10 6l6 6-6 6');
export const CheckIcon = outlineIcon('M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z M8 12l3 3 5-6');
export const ErrorIcon = outlineIcon('M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z M9 9l6 6 M15 9l-6 6');
export const WarnIcon = outlineIcon('M12 3 2 20h20z M12 10v4 M12 17v.5');
export const OffIcon = outlineIcon('M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z M8 12h8');
export const UnknownIcon = outlineIcon('M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z M9.5 9.5a2.5 2.5 0 1 1 3.5 2.3c-.7.3-1 .8-1 1.7 M12 17v.5');
export const HelpIcon = UnknownIcon;

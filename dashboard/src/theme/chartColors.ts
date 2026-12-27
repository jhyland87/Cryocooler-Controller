/**
 * @file chartColors.ts
 * @brief Series colour slots for the light and dark schemes.
 */

/** Named series colours. A series keeps its slot everywhere it appears. */
export interface SeriesPalette {
  blue: string;
  orange: string;
  aqua: string;
  yellow: string;
  magenta: string;
  green: string;
  violet: string;
  red: string;
}

/** Series colours plus the fault and overlay bands drawn on charts. */
export interface ChartPalette extends SeriesPalette {
  band: string;
  bandEdge: string;
  faultBand: string;
}

export const LIGHT_CHART: ChartPalette = {
  blue:    '#257de0',
  orange:  '#f47230',
  aqua:    '#00b894',
  yellow:  '#f2a600',
  magenta: '#ee7fac',
  green:   '#008a17',
  violet:  '#6a4ce2',
  red:     '#ec4647',
  band:      'rgba(128,128,128,0.12)',
  bandEdge:  'rgba(128,128,128,0.35)',
  faultBand: 'rgba(236,70,71,0.10)',
};

export const DARK_CHART: ChartPalette = {
  blue:    '#338ced',
  orange:  '#e76624',
  aqua:    '#00a888',
  yellow:  '#d28e05',
  magenta: '#e24d8b',
  green:   '#0aac23',
  violet:  '#9887ef',
  red:     '#eb6263',
  band:      'rgba(160,160,160,0.14)',
  bandEdge:  'rgba(160,160,160,0.40)',
  faultBand: 'rgba(235,98,99,0.16)',
};

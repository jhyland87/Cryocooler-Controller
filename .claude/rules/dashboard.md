---
paths:
  - "dashboard/**"
---

# Dashboard (Preact + MUI + Vite + TypeScript)

## Live data display

- **Time charts never stop.** The time axis ends at the current time and keeps
  scrolling from the clock, not from the last sample. When data stops, the chart
  keeps moving and the trace ends.
- **Missing data is a gap.** A sensor that sent nothing for a period shows an empty
  stretch on its chart. Don't join across it, interpolate, or hold the last value.
  The header's smooth-lines setting (`useChartSmoothing`) only changes the line shape
  between real samples (`monotoneX`, no overshoot); it must never bridge a gap.
- **No default values.** A reading with no data shows `N/A` or `-`, never `0` or any
  other stand-in, unless the user says otherwise for that reading. Proto3 scalars
  decode as `0` when absent, so use the presence flag (e.g. `cold_head.has_temp`) or
  add one; don't treat `0` as "no data" or as data.
- The same holds when the WebSocket drops or goes stale: readouts show no data and
  charts show a gap, not the last frame.
- **Units:** temperatures are Celsius, as in the firmware. Every value and axis shows
  its unit, and series with different units don't share an axis.
- **Times** are shown in the browser's local time everywhere (charts, clock, faults).
- **Secrets:** the joined network name appears only in the header network menu;
  passwords and session IDs never reach the UI (`general.md`).

## Code conventions

- **TSDoc** file headers (`/** @file … @brief … */`) and one-line `/** */` docs on
  exported symbols and notable members.
- `// ─── Section ───` banner comments group config, helpers, and hooks.
- Function components only. Hooks live in `src/hooks/`, shared types in `src/types/`,
  pure helpers in `src/utils/`.
- Telemetry decoding is generated from `proto/telemetry.proto` (see `telemetry.md`).
  protobufjs turns snake_case proto fields into camelCase.
- Wider TypeScript style (naming, `type` vs `interface`, no `any`) follows the
  Google TypeScript conventions.
- Run the dev server through the preview tools (`dashboard-dev` in
  `.claude/launch.json`, port 5173), not a raw shell. Verify UI changes in the browser.
- With no board, open `http://localhost:5173/?mock`: the dev server then generates
  telemetry (`src/utils/mockTelemetry.ts`). Mock code must stay out of the firmware
  bundle, so load it only behind `__DEV_SERVER__`.
- Type-check with `npx tsc --noEmit` and build with `npm run build` before calling
  work done. The firmware build embeds `data/`, so a broken dashboard build breaks
  `pio run`.
- No dead code: list unused npm dependencies, components, hooks, and exports, and
  delete them once the user confirms (`general.md`).

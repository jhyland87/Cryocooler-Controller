# Adding a New Telemetry Field

This document walks through every file that must be touched to add a new
telemetry value end-to-end.  The system has **two independent output paths**
that both need updating:

| Path | Transport | Encoder | Decoder |
|---|---|---|---|
| **HTTP JSON** | HTTP GET (`/api/telemetry`); optional USB Serial dump | `FrameBuilder` in `telemetry.cpp` | browser `JSON.parse()` |
| **WebSocket binary** | WebSocket | Nanopb in `telemetry_pb.cpp` | protobufjs in `decodeTelemetry.ts` |

Both paths share the same dot-notation key convention (`group.field_name`).

The **run recorder** (`src/modules/run_recorder.cpp`) is not a third frame path:
it samples the dashboard's chart channels from `telemetry::fillFrame()` once a
second into PSRAM and serves the last `RUN_RECORDER_HOURS` (6 h) at `GET /api/history` (messages
`RunHistoryHeader` and `HistorySample` in `telemetry.proto`). The buffer survives a soft
reboot; changing the channel list changes its layout hash, so the next boot starts it empty. A new field only
reaches it if you add it as a chart channel (Step 7a).

---

## Worked Example

We'll add a hypothetical field `cooling.pump_pressure_bar` (a float read from
`cooling::getPumpPressure()`).

---

## Step 1 — src/telemetry.cpp: emit() and buildStartupFrame()

`emit()` is called once per control tick (1 Hz) and populates `lastFrame_`.
`buildStartupFrame()` is the startup slow-path that is used before the first
`emit()` completes.  Both must be kept in sync.

### 1a — emit()

Find the `cooling.*` block and add your field:

```cpp
// src/telemetry.cpp  ~line 600
lastFrame_
    ...
    .field("cooling.pump_rpm",       "%u",   cooling::getPumpRPM())
    .field("cooling.pump_pressure_bar", "%.2f", cooling::getPumpPressure())  // ← add
    ...
```

`FrameBuilder::field(name, fmt, value)` accepts any numeric or string type.
The format string controls both the serial dump output and how the value is
stored internally (float/int/string determines the JSON type).

### 1b — buildStartupFrame()

The same field must appear in `buildStartupFrame()` so the HTTP dashboard gets
a valid structure even during startup.  If the module might not be ready yet,
guard it:

```cpp
// src/telemetry.cpp  ~line 298 (inside the coolingReady block)
if (coolingReady) {
    frame
        ...
        .field("cooling.pump_rpm",          "%u",   cooling::getPumpRPM())
        .field("cooling.pump_pressure_bar", "%.2f", cooling::getPumpPressure())  // ← add
        ...
} else {
    frame
        ...
        .field("cooling.pump_rpm",          "%s", "")
        .field("cooling.pump_pressure_bar", "%s", "")  // ← add (empty sentinel)
        ...
}
```

### 1c — (Optional) Delta-mode passive list

If the field changes every tick and should **not** trigger a serial dump line
on its own (e.g. a slowly-drifting value), add it to `kPassiveFields[]` near
the top of `telemetry.cpp`:

```cpp
static const char* const kPassiveFields[] = {
    ...
    "cooling.pump_pressure_bar",   // ← add if it's noisy/continuous
};
```

### 1d — Check FrameBuilder::MAX_FIELDS

If the build produces a compile-time assertion failure about field count, bump
the limit in `include/frame_builder.h`:

```cpp
static constexpr uint8_t MAX_FIELDS = 130;  // increase if needed
```

Count fields by searching for `.field(` calls across both `emit()` and
`buildStartupFrame()`.

---

## Step 2 — proto/telemetry.proto: Schema definition

The `.proto` file is the single source of truth for the WebSocket binary
format.  Every field must live inside a **message** that maps to a dot-notation
prefix.

### Adding to an existing message

```protobuf
// proto/telemetry.proto
message Cooling {
  int32  status        = 1;
  int32  pump_on       = 2;
  float  temp_c        = 3;
  float  flow_rate_lpm = 4;
  uint32 fan_speed     = 5;
  uint32 fan_rpm       = 6;
  uint32 pump_speed    = 7;
  uint32 pump_rpm      = 8;
  float  pump_pressure_bar = 9;   // ← add; next available field number
}
```

> **Field numbers are permanent.**  Never renumber or reuse a field number
> after the firmware has been deployed — doing so silently corrupts decoding
> on old clients.  Always append using the next available number.

### Adding to a new message / group

If you need a brand-new group prefix (e.g. `vacuum.*`):

1. Add the new message to `telemetry.proto`:

```protobuf
message Vacuum {
  float pressure_mbar = 1;
  float pump_speed    = 2;
}
```

2. Add a field for it in `TelemetryFrame`:

```protobuf
message TelemetryFrame {
  ...
  Vacuum vacuum = 17;   // next available field number in TelemetryFrame
}
```

### String fields

If the field is a string, add an entry to `proto/telemetry.options` to set a
fixed maximum size (required by Nanopb to avoid heap allocation):

```
cryocooler.Cooling.pump_label   max_size:24
```

---

## Step 3 — Delete stale generated files

After editing `.proto`, the generated C and JS stubs are stale.  Delete them
so the build pipeline regenerates them unconditionally:

```bash
rm src/generated/telemetry.pb.c
rm include/generated/telemetry.pb.h
rm dashboard/src/generated/telemetry.js
rm dashboard/src/generated/telemetry.d.ts
```

The next `pio run` will regenerate all four files automatically via
`scripts/compile_proto.py` (C stubs) and `npm run proto:build` (JS stubs).

---

## Step 4 — src/telemetry_pb.cpp: Nanopb encoder

`fillFrame()` in this file populates the Nanopb struct that is encoded and sent
over WebSocket (and that the run recorder samples). It reads from the same module
getters as `telemetry.cpp` but fills struct fields rather than calling
`FrameBuilder::field()`.

```cpp
// src/telemetry_pb.cpp  — fillFrame(), inside the cooling section
frame.has_cooling = true;
frame.cooling.status        = cooling::isEnabled() ? 1 : 0;
...
frame.cooling.pump_rpm      = cooling::getPumpRPM();
frame.cooling.pump_pressure_bar = cooling::getPumpPressure();   // ← add
```

The struct field names are generated from the `.proto` field names in
snake_case (e.g. `pump_pressure_bar` → `frame.cooling.pump_pressure_bar`).

> **For new top-level messages** you also need to set the `has_<message>` flag
> and initialise the nested struct, following the pattern used by
> `frame.has_cooling`, `frame.has_system`, etc.

---

## Step 5 — dashboard/src/types/telemetry.ts: TypeScript interface

Add the new field to the appropriate nested interface so TypeScript knows about
it:

```typescript
// dashboard/src/types/telemetry.ts
cooling?: {
  status?: number;
  pump_on?: number;
  temp_c?: number;
  flow_rate_lpm?: number;
  fan_speed?: number;
  fan_rpm?: number;
  pump_speed?: number;
  pump_rpm?: number;
  pump_pressure_bar?: number;   // ← add
};
```

For a new group, add an entirely new interface property:

```typescript
vacuum?: {
  pressure_mbar?: number;
  pump_speed?: number;
};
```

---

## Step 6 — dashboard/src/utils/decodeTelemetry.ts: Protobuf → TypeScript mapping

Map the protobufjs-generated camelCase property to the snake_case TypeScript
field.  protobufjs converts `pump_pressure_bar` → `pumpPressureBar`
automatically.

```typescript
// dashboard/src/utils/decodeTelemetry.ts
if (f.cooling) {
  out.cooling = {
    ...
    pump_rpm:           f.cooling.pumpRpm     ?? undefined,
    pump_pressure_bar:  f.cooling.pumpPressureBar ?? undefined,   // ← add
  };
}
```

For a new top-level message:

```typescript
if (f.vacuum) {
  out.vacuum = {
    pressure_mbar: f.vacuum.pressureMbar ?? undefined,
    pump_speed:    f.vacuum.pumpSpeed    ?? undefined,
  };
}
```

> **camelCase rule:** protobufjs converts every snake_case proto field name to
> camelCase on the JS side.  `pump_pressure_bar` → `pumpPressureBar`,
> `flow_rate_lpm` → `flowRateLpm`, etc.

---

## Step 7 — Web dashboard (optional)

These are only needed if you want the field visible in the Preact dashboard.

### 7a — History buffer (App.tsx)

To chart the field, add the key to `HISTORY_KEYS`. The dashboard keeps up to
`RUN_RECORDER_HOURS` of these in its history store (`dashboard/src/utils/historyStore.ts`):

```typescript
// dashboard/src/App.tsx
const HISTORY_KEYS = [
  ...
  'cooling.pump_pressure_bar',   // ← add
] as const;
```

### 7b — Quick-read tile (App.tsx)

To show the value as a numeric tile in the Quick Read panel, add it to one of
the groups in `TILE_GROUPS` (or add a group). A tile whose key is also in
`HISTORY_KEYS` gets a faint trend line behind the number:

```typescript
// dashboard/src/App.tsx
const TILE_GROUPS: TileGroup[] = [
  ...
  {
    title: 'System',
    tiles: [
      ...
      { label: 'Pump P', key: 'cooling.pump_pressure_bar', unit: 'bar', dp: 2, color: '#80cbc4' },
    ],
  },
];
```

When the firmware also reports what it is commanding for that reading, add a
`target` so the tile shows a "Set …" chip under the measured value. Give the
target a `progressKey` (a 0-100 field, as the Cold Head tile does with
`cold_head.cooldown_pct`) to draw a progress bar toward it instead:

```typescript
{
  label: 'Fan', key: 'cooling.fan_rpm', unit: 'RPM', dp: 0, color: '#4dd0e1',
  // scale converts the telemetry value (PWM duty 0-255) to the shown unit.
  target: { key: 'cooling.fan_speed', unit: '%', dp: 0, scale: 100 / 255 },
},
```

### 7c — Chart component

Pass the history to whichever chart component is appropriate, or create a new
one. Use `series('cooling.pump_pressure_bar')` in `App.tsx` for line charts (the
selected time range, decimated) or `recent(...)` for sparklines.

### 7d — Run recorder (optional)

To keep the field in the device's run history (so it survives a page reload
or WiFi drop-out), add it to `CHANNELS` in `src/modules/run_recorder.cpp` with
the same key, and raise `run_history::CHANNEL_COUNT` in
`include/run_history_ring.h`. Each channel adds 4 bytes per sample (about 14 KB
of PSRAM per hour of `RUN_RECORDER_HOURS`); past 40 channels, raise the `max_count` options in
`telemetry.options`.

---

## Summary Checklist

| # | File | What to do |
|---|---|---|
| 1a | `src/telemetry.cpp` — `emit()` | Add `.field("group.key", "fmt", getter())` |
| 1b | `src/telemetry.cpp` — `buildStartupFrame()` | Same field, with empty-string sentinel in the `else` branch |
| 1c | `src/telemetry.cpp` — `kPassiveFields[]` | Add key if it should not trigger delta output on its own |
| 1d | `include/frame_builder.h` | Bump `MAX_FIELDS` if the assertion fires |
| 2  | `proto/telemetry.proto` | Add field to existing message (or new message + `TelemetryFrame` entry) |
| 2s | `proto/telemetry.options` | Add `max_size` entry for any new string field |
| 3  | Generated stubs | Delete `src/generated/telemetry.pb.c`, `include/generated/telemetry.pb.h`, `dashboard/src/generated/telemetry.{js,d.ts}` |
| 4  | `src/telemetry_pb.cpp` | Populate the new `frame_.<message>.<field>` from the getter |
| 5  | `dashboard/src/types/telemetry.ts` | Add `field?: type` to the appropriate nested interface |
| 6  | `dashboard/src/utils/decodeTelemetry.ts` | Map `f.<message>.<camelCaseField>` to `out.<group>.<snake_case_field>` |
| 7a | `dashboard/src/App.tsx` — `HISTORY_KEYS` | Add key for chart history (optional) |
| 7b | `dashboard/src/App.tsx` — `TILE_GROUPS` | Add tile entry for quick-read display (optional) |
| 7c | Dashboard component | Wire `series('group.key')` into a chart (optional) |
| 7d | `src/modules/run_recorder.cpp` — `CHANNELS` | Keep it in the run history (optional) |

---

## Notes

- **Key naming convention:** always `group.field_name` in snake_case.  The
  group prefix must match the proto message name used in `TelemetryFrame`
  (converted to snake_case: `ColdHead` → `cold_head`).
- **Proto field numbers:** append-only, never reuse.  Check the highest
  existing number in the message before adding.
- **`int64`/`uint64` proto fields:** protobufjs returns these as `Long` objects.
  Use the `toLong()` helper in `decodeTelemetry.ts` when mapping them.
- **Build shortcut:** set `SKIP_DASHBOARD_BUILD=1` in your environment to skip
  the full npm/Vite build and iterate on firmware-only changes faster:
  ```bash
  SKIP_DASHBOARD_BUILD=1 pio run
  ```

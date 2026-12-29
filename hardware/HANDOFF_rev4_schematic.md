# Rev 4 schematic: sheet pins instead of global labels

Branch `ucs-125-87-rev4`, 2026-12-01. The schematic was redrawn to the rules in
`.claude/rules/schematic-drawing.md`, the way rev 7 was. The circuit, every reference,
value and footprint, and the board's copper are unchanged.

## What changed

- **Label scope.** 128 global labels became 11, all of them the `{SPI}` bus. A net
  between sheets is a hierarchical label on its sheet and a sheet pin on the sheet's
  block (`SHEET_PINS` in `tools/gen_schematic.py`, 50 pins on 17 blocks); a net that
  stays on one sheet is a net label (`SHEET_LOCAL`).
- **Root sheet.** A2. The blocks stand in rows below the ESP32 and the decoder,
  inputs on the left edge and outputs on the right, joined by `root_links()`: a
  straight wire between two neighbours (`WIRED_ON_ROOT`: LDO to Power Good, Signal
  Generator to Debug, System Current to the expander, the expander to Display), a net
  label at every other pin.
- **Bodge sheet removed** (2026-12-01, the LT3097 is on its way): the LT3045 /
  LT3094 daughterboard sheet, its two symbols and U91 / U92 / R901-R906 / C901-C908
  are gone, and U21 is fitted again (no do-not-populate flag). None of those parts
  was in the netlist or on the board. The decoder's three bias resistors sit on
  the lines they hold instead of in a "BIAS" block joined by labels.
- **Sheets.** `rails_15v` (34 parts) was split: the LT3097 (U21) and its parts are
  on the new `ldo_15v` sheet, straight after it in `SHEETS` so the references run on.
- **Amp Current.** The two gate enables and the pull-up share one wired `ACS_CS`
  line with one hierarchical label, instead of four labels.
- **Power Good.** Re-laid: each of `PGP_15V` / `PGN_15V` is one line from its
  hierarchical label, with its divider above, its LED driver below and (for PGN) the
  -15 V guard on it; `PG_15V` is wired from the AND to the flag FET. `PGN_15V`
  reaches the AND, across the sheet, by one net label.
- **ESD clamps U33 (Water Cooling) and U35 (Cold Head).** The SP3422-04UTG symbol
  is now one unit per I/O plus a ground unit (`split_clamp` in `tools/make_lib.py`,
  `esd_array()`), so each unit hangs on the line it protects instead of being joined
  by labels. Same pins on the same nets.
- **Display.** The touch controller's and the connector's SPI taps share one bus
  with one `{SPI}` label.
- **Active-low nets** are drawn barred (`~{PG_15V}`, `~{ACS_CS}`, ...). The
  generator, checks and firmware keep the ASCII names (`tools/active_low.py`).
- **Debug.** Dropped test points no longer leave gaps or empty headings; they still
  retire their reference numbers.
- **Board.** 49 nets renamed and footprint sheet links rewritten with
  `tools/rename_board_nets.py` and `tools/relink_board_sheets.py`. The board equals
  the previous one once every `(net "...")`, `(path "...")`, `(sheetname "...")`
  and `(sheetfile "...")` string is blanked. Net classes: every net keeps its class
  (`class_patterns()`).

## Checks (2026-12-01)

Baseline is commit `f857de5`.

| Check | Before | After |
|---|---|---|
| `gen_schematic.py` | exit 0 | exit 0: 0 overlaps, 0 junctions, 0 duplicates |
| `compare_netlists.py --strict --renamed` | | 309 parts, 246 nets, 0 differences, 49 nets renamed |
| ERC | 4 (all from the bodge sheet) | 0 |
| `datasheet_rules.py` | 396 / 396 | 396 / 396 (394 / 394 since 2026-12-25: the four -15 V guard rules became two when Q22-Q24, Q51, Q52 took the value BSS138W) |
| `verify_netlist.py` | 309 parts, 246 nets | the same, 0 unbarred active-low nets (250 nets since 2026-12-28: U25 pins 6 and 8 and the J10 and J14 solder tabs became no-connect pins) |
| `check_symbols.py` | 0 / 0 / 0 | 0 / 0 / 0 |
| DRC with parity | 23 warnings, 0 unconnected, 201 parity | same 23 warnings, 0 unconnected, 199 parity: U21's two do-not-populate items are gone; the rest are Description fields, none about nets |
| `check_sheet_structure.py`: `global_label` | 128 | 0 (`{SPI}` is allowed) |
| `close_label_pair` | 17 | 0 |
| `too_many_parts` | 2 | 1 |
| `wire_near_body` | 14 | 14 |
| `unmatched_sheet_pin`, `copied_sheet` | 0 | 0 |

## Left as it was

- `wire_near_body` 14: root R23, Signal Generator C86 and R36, Amp Control D2, Amp Current R22, Power
  Button C41, Compressor Relay D3, Water Cooling R43.
- `too_many_parts` 1: `aux_io` counts 47 because the check counts each unit of the
  resistor arrays and the two quad op amps; it holds 30 references.
- Not opened in the KiCad GUI; "Update PCB from Schematic" not tried. No board ID
  stamp and no fab export (nothing a render shows has changed).
- One-off board scripts (`cs_decoder_finish.py`, `hand_route.py`, `lt8582_*.py`,
  `rev3_placement.json`) still use the old net names. They record past edits.

## Review

`schematic-reviewer`, one pass on 2026-12-01. Fixed from it: sheet pins moved to the
input / output edges and the long root wires replaced by labels, a root label over a
block's file name, the `~{ACS_CS}` line too close to U42's supply symbol, label
shapes on Display, LDO and Bodge, the LDO output capacitors' text, Power Good's
repeated hierarchical labels, and `check_sheet_structure.py` reading `~{NAME}` as a
bus group (which hid one label pair). Power Good, Cold Head, Water Cooling and
Display were re-laid afterwards.

Second pass, same day, on the re-laid sheets. Fixed from it: Power Good's two
channels on the same columns with headings and the guard beside its line, the LDO
capacitor text, Display's bus as one straight run, Water Cooling's fourth clamp unit
below its line, and the root's remaining outputs moved to right edges. Not reviewed
again after these fixes. Reported and left: Display's R14 strap pull-down in its own
block with a second `~{DISP_RST}` label 94 mm from the first, R88's hooked `+3V3`
wire and the two LED cathode crossings on Power Good, `wire_near_body` at R43 (Water
Cooling) and R22 (Amp Current), a vertical `DISP_BL_K` label, U42's split text.

Reported and left, all in drawings this change did not re-lay: Amp Current's gate
block sits right of the output connectors and its `~{ACS_CS}` label enters from the
right; Rails +-15V has the `+16V5` / `-16V5` symbols beside D4 / D5's text, input
capacitors C11 / C12 in the decoupling block and three crossings at the `+5V_PS15`
rail; Water Cooling's tach and NTC outputs leave on the left; on the root, R24's
text, the decoder decoupling heading over the RESET / BOOT circuit, and the decoder
standing left of the ESP32. `count_crossings.py`: 11, none on the root.

## How to continue

Baseline netlist: `git archive <commit> hardware/kicad | tar -x -C <scratch>`, then
`kicad-cli sch export netlist --format kicadsexpr` there. After each regeneration:
strict comparison with `--renamed`, `rename_board_nets.py`, `relink_board_sheets.py`,
DRC with parity, then the checks above. A new sheet goes in `SHEETS` and
`BLOCK_ORDER`, its pins in `SHEET_PINS`, and into `OWN_UUID_SEQUENCE` (value 0) in
`tools/kicadgen.py` so the other sheets' ids stay put.

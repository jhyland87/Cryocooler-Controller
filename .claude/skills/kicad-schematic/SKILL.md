---
name: kicad-schematic
description: Regenerate the KiCad schematic, symbol library, footprints or BOM from the Python generators in hardware/kicad/tools, and run the schematic checks (ERC, netlist, datasheet rules, GPIO map, symbol checks, sine-chain sim). Use when changing a part, value, connection or sheet, adding a symbol or footprint, refreshing the BOM, or verifying the schematic after any hardware change.
---

# Schematic: regenerate and check

The `.kicad_sch` files, `lib/cryocooler.kicad_sym` and `lib/cryocooler.pretty` are
generated. Edit the Python and re-run; never hand-edit the outputs. How a sheet should be drawn
is in the `kicad-schematic-design` skill; the helpers in `gen_schematic.py` are in
`hardware/kicad/README.md` ("Schematic profile", "Drawing conventions", "Regenerating"). Layout rules are in `.claude/rules/hardware-pcb.md`. Current
board state: `hardware/HANDOFF_ucs125_rev4.md`; schematic check counts: `hardware/HANDOFF_rev4_schematic.md`.

These scripts don't need `pcbnew`, so the system `python3` works. Run from
`hardware/kicad/`:

```bash
cd hardware/kicad
KC=/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli    # KiCad 10.0.6
OUT=<session scratchpad>                                     # not the repo
```

## Regenerate

```bash
python3 tools/make_lib.py          # lib/cryocooler.kicad_sym
python3 tools/make_footprints.py   # lib/cryocooler.pretty (only when a vendor footprint changed)
python3 tools/gen_schematic.py     # root + sheets/*.kicad_sch; in cryocooler.kicad_pro the sheet list, SPI bus alias and net-class colours
```

`gen_schematic.py` exits 1 on any text overlap, wire across a label, missing
description, duplicate reference or 4-way junction. It prints the count for each check, so read the output, not just the
exit code.

- Every sheet is rewritten. UUIDs reshuffle after an inserted part (diff noise).
  The handoff notes the D13 Product link in `sheets/indicators.kicad_sch` also
  changes on the next regeneration.
- Part and datasheet links come from `tools/part_links.py`. Orderable part numbers
  come from the tables in `tools/gen_bom.py`.
- Every new part must be checked against its datasheet first (`.claude/rules/hardware-schematic.md`).
  Encode critical connections as a rule in `tools/datasheet_rules.py`.

## Check (run all after every schematic change)

```bash
$KC sch erc --severity-all --exit-code-violations --format json -o $OUT/erc.json cryocooler.kicad_sch
$KC sch export netlist --format kicadsexpr -o $OUT/new.net cryocooler.kicad_sch
python3 tools/datasheet_rules.py $OUT/new.net     # exits 1 on any failed rule
python3 tools/verify_netlist.py $OUT/new.net      # GPIO map vs pin_config.h, footprints, single-pin nets
python3 tools/check_symbols.py cryocooler.kicad_sch
python3 tools/check_sheet_structure.py --project cryocooler.kicad_pro   # label scope, label pairs, sheet size; must exit 0
python3 sim/run_ngspice.py sim/sine_chain_ideal.cir   # only when the signal chain changed
```

Expected counts are in `hardware/HANDOFF_rev4_schematic.md` ("Checks"). Sine chain: 0, 2.49, 4.98, 7.47 and 9.96 Vpp
at codes 0, 4096, 8192, 12288 and 16383. If the counts change, make sure the change
was intended and update the handoff.

- Run ERC on the root. Sub-sheets can't be checked on their own. ERC JSON positions
  are in 1/100 mm.
- **Drawing-only change** (moved symbols, wires or labels): export a baseline
  netlist before editing, then
  `python3 tools/compare_netlists.py --strict $OUT/base.net $OUT/new.net`: references,
  pins, values, footprints and net names must match (0 differences).
- **A change that renames nets** (a label changes type, a part moves to another
  sheet): add `--renamed` to the comparison, then carry the names to the routed
  board with `python3 tools/rename_board_nets.py $OUT/base.net $OUT/new.net` and
  `python3 tools/relink_board_sheets.py $OUT/new.net`, and run DRC with schematic
  parity (the `kicad-pcb-edit` skill). Neither tool moves copper.
- **Look at it:** `$KC sch export pdf -o $OUT/sch.pdf cryocooler.kicad_sch`, then
  `gs -sDEVICE=png16m -r150 -o $OUT/page%02d.png $OUT/sch.pdf` (there's no pdftoppm).
  Check the page you changed.
- **Committed images:** `python3 tools/export_schematic.py` rewrites
  `cryocooler-schematic.pdf` and the per-sheet PNGs in `schematic/`. Run it after a
  sheet changes and commit the images with the change.

## BOM and CPL

```bash
python3 tools/gen_bom.py   # bom/cryocooler_bom_digikey.csv, _mouser.csv, _full.csv (JLCPCB), cryocooler_cpl.csv
```

The netlist sets quantities and designators. The CPL is read from
`cryocooler.kicad_pcb`, so re-run this after the board changes too. See
`bom/README.md` for the `MPN basis` column, `LCSC_PARTS` and `ROTATION_OFFSETS`.

## IMU board (`imu/`)

The IMU board is its own project with its own generator and rule set (see
`README.md`, "IMU board"):

```bash
python3 tools/gen_imu_schematic.py                 # imu/imu.kicad_sch and imu.kicad_pro
$KC sch erc --severity-all imu/imu.kicad_sch       # 0
$KC sch export netlist -o $OUT/imu.net imu/imu.kicad_sch
python3 tools/datasheet_rules.py --imu $OUT/imu.net   # RULES_IMU, 25 of 25
python3 tools/verify_netlist.py $OUT/imu.net       # skips the GPIO map (no ESP32)
python3 tools/gen_bom.py --imu                     # imu/bom/imu_*.csv
```

## KiCad gotchas the generator already handles (don't break them in kicadgen.py)

- A pin or junction in the middle of a wire isn't connected. Wires are split at pins.
- `(justify center)` is invalid: KiCad silently drops every later part from the
  netlist. Leave out justify for centred text.
- Field text angle stays 0 on 0/180-degree parts. 180 renders upside down.
- The "automatically fixed" dialog on load means the output differs from KiCad's
  canonical form. To diagnose, run `$KC sch upgrade --force` on a copy and diff it
  against the generator output.

## References

R, C and D were renumbered on 2026-11-06 (`tools/renumber_refs.py`, `tools/ref_map.py`).
Older notes, commits, `tools/rev3_board.py` and `tools/rev3_placement.json` use the
old numbers. Translate them with `tools/ref_map_rev3.py`.

## Next

A connection or footprint change has to reach the board too: see the
`kicad-pcb-edit` skill (`gen_pcb.py link`, then DRC with schematic parity).

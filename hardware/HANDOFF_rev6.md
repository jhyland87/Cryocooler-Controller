# Rev 6 handoff (branch `rev6-schematic`)

Rev 6 is rev 5's circuit on a larger board in the Phoenix UCS 237-195 housing
(drawings in `dev/pxc_2203457_...pdf` and `dev/pxc_1104781_...pdf`). **The board in
`hardware/kicad/cryocooler.kicad_pcb` is placed, routed and passes DRC.** Not bench
tested, not ordered. Details and reasons: `kicad/DESIGN_REVIEW.md`, "Rev 6".

## Checks (2026-11-18)

- Schematic: ERC 0, `datasheet_rules` 609 of 609, `verify_netlist` 497 parts / 379
  nets with no mismatches, `check_symbols` 0.
- Board: DRC with schematic parity 0 errors, 0 unconnected, 0 parity. 12 warnings:
  6 `silk_edge_clearance` (J2, J11), 4 `silk_over_copper` (U32),
  2 `lib_footprint_mismatch` (U1, U18).

## USB PD sink (2026-12-29)

Sheet `usb_pd`: CYPD3177 asks a PD charger for 12 V at 1 A, which feeds
the +5V buck through a diode; a 5 V source goes to the logic through a TPS25200 guard. R23 / R24
removed, +3V3 and PD 12 V LEDs added. See `kicad/DESIGN_REVIEW.md`, "Rev 6: USB PD sink".

Schematic checks: ERC 0, `datasheet_rules` 672 of 672, `verify_netlist` 529 parts / 402 nets,
`check_symbols` 0.

### Board (2026-12-29, uncommitted)

On top of the user's hand track tidy (kept: 8,293 of 8,603 track and via items untouched).

- **PD parts:** `tools/rev6_pd_board.py` (`sync`, then `place`; one-off). U125 and its 15 passives are on
  the front at about (108, 47), the clear area north of J1; the first try right above J1 could not fan
  out five pins. Q105, U126 and their passives are on the back beside J1. D119 / D120 are on the back
  at the 5 V buck (the +12V feed to U15 is cut and goes through D119).
- **Indicator column:** D13, D7, D11, D12, D2, D3, D122, D6, D121 in one column at x = 181.5,
  y = 5 to 24.8 (top right, empty on all four layers), reference on the left and name on the right of each row (user request), resistors beside each LED, one +5V track down
  the right. A first column at x = 137 sat over the In2 signal corridor and was undone. **D10 stays
  put:** it is on the isolated side. The long nets to the column were grid-routed and carry several
  vias each (`COMP_RELAY` 9, `STATUS_RA` 7, `INA239_ALERT` 5).
- **`gridroute.py IN2_COST`:** long routes on In2 cut the +3V3 pour into islands; a step cost of 12
  kept them on F.Cu / B.Cu.
- **Section lines:** all 99 board-level silk segments removed at the user's request (titles kept).
- **`octilinear.py`** ran on the whole board: off-angle segments 258 to 30. It changed some of the
  user's power tracks (+12V, +3V3, VIN); a short it made on `VSW` / `Net-(U11-~{EN})` was put back.
- **Labels:** `tools/rev6_pd_labels.py` (one-off). Rev 6 labels are plain silk text; **`mask_labels.json`
  is rev 3 data, do not run `mask_labels.py` on this board.** The 24 new passives have no label.
- **DRC:** 0 errors, 0 unconnected, 55 parity, all footprint-filter notes that the board had before;
  6 `silk_edge_clearance`, 4 `silk_over_copper` (U32), as before. One GND stitching via at (104, 60)
  is gone.
- **`tidy_tracks.py`** (copied from branch `UCS-125-87-rev4.0.1`, `FINE_VIA_CLEAR` raised to 0.15 mm:
  the 0.1 mm setting put tracks too close to vias here) ran on the 38 nets the grid router drew,
  nothing else: 1,191 pieces to 649, 107 vias to 105. Journal: `tools/tidy_journal_rev6.json`;
  5 changes were put back (`tools/tidy_keep.json`). The long LED nets keep their vias: the tool
  straightens runs, it does not re-route.
- **Whole-board tidy** (same day, after the user showed kinks in original B.Cu copper round U32):
  `tidy_tracks.py` on every net, 767 runs changed, 2 put back. Track pieces 7,852 to 6,246, vias
  1,510 to 1,507, small jogs (a piece under 1 mm between two parallel runs) 253 to 191. `--check`
  now finds nothing more; the jogs left are held by neighbouring copper and need hand work or
  re-routing. The user reviews copper closely and sends screenshots: expect more rounds.
- **U32 back-layer fanout (hand pass):** pins 2, 6, 15, 22 and 24 re-drawn to leave the pad straight with one
  45 degree step. Pins 3, 4, 5, 7 and 8 keep a small hook: their vias sit 0.15-0.3 mm off the pin rows and the
  `/CS_ADDR_D_1V8` via at (119.5, 23.07) blocks rows 4 and 5; straightening pin 7 leaves 0.05 mm to the pin 6 via.
  Re-placing the vias on the pin rows was searched by script on all four layers and does not fit: `/CS_ADDR_D_1V8`
  (In2 from the west, F eastward under U32) and `/~{ESP_BOOT}` (F, diagonal under U32) cross the fanout, so
  `ACS_CS` and `IO_DAC_CS` loop east under the pads on In2 and `EXPANDER_CS` crosses the other way on B.
  Moving the two nets was studied and dropped too: `ESP_BOOT` (U1.27 to SW2) must cross the In2 runs at
  y 17-21.6, so it needs F under U32, and `CS_ADDR_D_1V8` (U1.24 to U51.2) has no free path round U32.
  A clean fanout needs a placement change (U51 west of U32, or U32 turned), not a local re-route.
- **Gain trim on the front (user request: calibration parts on the front):** R92 (1206 / Bourns 3313J land,
  U5A gain) moved to the front at (181.9, 33.4) and R35 to (176.0, 37.6), one-off `tools/rev6_trim_front.py`.
  The U5A output now reaches R39 round the north of R92 on F; label `R92 GAIN` added. DRC at baseline.
- **CYPD3177 FAULT (2026-12-29, uncommitted, NOT finished):** schematic done and reviewed: FAULT (pin 9) drives the
  red `NO PD` LED D123 through R714 (10k), and goes through R712 (1k) as `PD_FAULT` to MCP23S08 GP7 with pull-down
  R713 (100k, on the expander sheet). ERC 0, 675 / 675 rules, 533 parts / 403 nets. Board: D123 + R714 are the tenth
  row of the indicator column (y 27.2) and `PD_FAULT_OUT` is routed U125 to R714 (4 vias; the via at (105.75, 48.3)
  sits between R702's pads because pin 9 has no other exit). **Open: 3 unconnected.** U25 pin 16 (GP7) cannot be
  reached: the `INA239_ALERT` diagonal and a 0.3 mm `+3V3` track run straight under it on B, and F has `+3V3` there
  too. R712 / R713 sit on the back at (92.25, 24.5) / (93.75, 23.5) unrouted. Waiting for the user to choose: rework
  that corner, use U107 GPA1 instead, add a status expander, or drop the ESP32 input. One-off:
  `tools/rev6_pd_fault_board.py`. Never run `octilinear.py` on the whole board (it re-shorts VSW / U11 EN), and
  `route_legs.py` starts on B under an SMD pad, so add the pad's via by hand.
- **Status expander (decided 2026-12-29, not drawn yet):** the user wants a status expander that reads PD FAULT plus
  four unread outputs: U126 TPS25200 `FAULT` (pin 3), U28 TPS2116 `ST` (pin 8), U16 TPS62822 `PG` (pin 8) and U106
  TMUX7412F `FF` (pin 10). Open: MCP23S17 beside U25, one MCP23S17 replacing U25, or a second MCP23S08. Datasheet
  facts (TI SLVSCJ0F, SLVSDV6C, SCDS404B, read 2026-12-29), all open drain and active low, all need a pull-up:
  TPS25200 FAULT = overcurrent (5-12 ms deglitch), overtemperature or VIN above about 7.6 V, not in clamp mode, 7 V
  max, 300k shown in the application figure; TPS62822 PG low = not good, 1 mA max sink so 3.3k or more (100k in the
  example), and high impedance with VIN under 0.7 V, so it reads "good" when the buck is unpowered; TMUX7412F FF =
  any S pin beyond a supply by 0.7 V, 1k pull-up recommended, 6 V max, no SF pins in the RRP package, no deglitch
  (response about 0.1-0.2 us, recovery about 1 us) so a polled input can miss a short event. TPS2116 ST: high when
  VIN1 feeds the output, low on VIN2 or in thermal shutdown (pull-up needed). Not stated in any of the three: the
  pin's state with the part unpowered.
- **Status expander swap (2026-12-29; started as WIP commit 3c7cdd4, finished the same day, see the entries below).**
  The user chose one MCP23S17 for every status input and to remove the MCP23S08.
  - *Schematic (generated, checks pass, reviewer NOT yet run):* U25 is now an MCP23S17-E/ML (QFN-28 6 x 6) on its
    own select `EXPANDER_CS`, A2-A0 low, RESET to +3V3, INTA/INTB unused. Pins (`STATUS_INPUTS` in
    `gen_schematic.py`): GPA0 `USB_5V_FLT_N` (U126 FAULT, pull-up R715 100k on the expander sheet), GPA1 `PGP_15V`,
    GPA2 `PGN_15V`, GPA3 `AMBIENT_INT`, GPA4 `AMBIENT_CT`, GPA5 `IO_EXP_INT_N`, GPA6 `IO_ADC_DRDY_N`, GPA7
    `INA239_ALERT`, GPB0 `PWR_ON_USB_N` (U28 ST, R716 100k on Rails 5V 3V3), GPB1 `PG_3V3` (U16 PG, R717 100k,
    same sheet), GPB2 `IO_SW_FLT_N` (U106 FF, R718 1k on IO Range and Pull-up, leaves the I/O page for the root),
    GPB3-6 spare, GPB7 `PD_FAULT` (R712 1k series, R713 100k pull-down). The pin order is free to change for
    routing, except that the pulled-up net is drawn on the top line and `PD_FAULT` on the bottom one.
    ERC 0, 691 / 691 rules (rules can now name parts by reference: `REF=U25`), 537 parts / 407 nets, structure
    check at baseline, `compare_netlists` differences are only the expander swap and the four new nets.
  - *Resumed 2026-12-29, reviewer run:* it found U16 PG shorted to FB (both wires in column 97 on Rails 5V 3V3; the rules did not catch it). Fixed in the generator (PG in its own column), R718 redrawn upright on the FF line, notes corrected; ERC 0, 691 / 691, 537 parts / 408 nets. Uncommitted. Left as is: U25's reference text position.
  - *Placement study (read-only):* free 7.3 mm spots on the back, scored by total distance to the 16 nets: (86.5, 12.0) 333 mm, nothing under it; (86.5, 18.0) 267 mm, 2 signal + 2 GND vias to move; (109.5, 40.0) 311 mm, one track to move. Picture shown to the user; waiting for their pick and for KiCad to be closed.
  - *Board swap done (2026-12-29, uncommitted):* U25 is the MCP23S17 on the back at (86.5, 12.0), rotation 90, so its
    east side faces the seven existing inputs and its south-west corner the SPI vias. The pin order changed to suit
    (schematic regenerated; this replaces the order listed above): GPA0 `USB_5V_FLT_N`, GPA1 `PG_3V3`, GPA2
    `PWR_ON_USB_N`, GPA3 `IO_SW_FLT_N`, GPA4 `PD_FAULT`, GPA5-6 `PGP_15V` / `PGN_15V`, GPA7 `AMBIENT_INT`, GPB0
    `AMBIENT_CT`, GPB1 `IO_EXP_INT_N`, GPB2 `IO_ADC_DRDY_N`, GPB3 `INA239_ALERT`, GPB4-7 spare.
    `tools/rev6_status_expander_board.py` places the parts and draws the local copper by hand (east bundle, SPI
    columns, CS, C35, RESET, two ground vias in the centre pad); `rev6_status_expander_labels.py` moves five labels.
    Removed: the old chip's stubs, GND via (90, 20), and the +3V3 back-layer link (90.4, 15.05)-(94.0, 11.85) with
    its via, which crossed the fan-out; +3V3 still checks connected. Long nets by `route_legs.py` (VIA_COST 600),
    then `tidy_tracks.py`: `PWR_ON_USB` 4 vias, `PG_3V3` 3, `USB_5V_FLT` 6, `PD_FAULT_OUT` 10 in all (5 new: an
    inner-layer run west along y 7.3 to a way-point at (78.5, 7.3)). Lessons: the antenna keep-out (x 82-96.5,
    y 0-6.75) leaves a 1.6 mm strip north of the chip; the +3V3 web at (86-97, 18-27) hangs on small inner-layer
    pour fragments, and a route with vias through it disconnects U25 pin 5 (check `+3V3` in the DRC unconnected
    list after routing there); a new front track isolated C462's ground pad, fixed with a ground via at
    (107.6, 68.5). DRC: 0 errors, parity 55 (baseline). Schematic: ERC 0, 691 / 691, 537 parts / 408 nets.
  - *`IO_SW_FLT_N` dropped (user, 2026-12-29):* U106 pin 10 (131.94, 33.67) is boxed in by the vias of pins 9 and 11
    and the router failed even for 3 mm, so the net, R718 and its escape via are removed from the schematic and the
    board; U106 FF is a no-connect again and U25 GPA3 is spare. Final state: schematic ERC 0, 690 / 690 rules, 536
    parts / 409 nets; board DRC 0 errors, 0 unconnected, parity 55, 6 `silk_edge_clearance` + 4 `silk_over_copper`
    (the baseline). BOM, CPL, the seven renders and `cryocooler-schematic.pdf` regenerated; README (both),
    DESIGN_REVIEW and `pin_config.h` (`STATUS_EXPANDER_PIN_*`, board only) updated. No Gerbers, no board ID stamp.
  - *Still open after the swap:* firmware has no MCP23S17 driver for U25 (`src/gpio_expander.cpp` is MCP23S08
    only), so nothing reads the status inputs yet; R712, R713, R715-R717 have no label; nothing bench tested.
    The unused MCP23S08 symbol, BOM line and model entry were deleted on the user's OK; its STEP file
    `QFN20_4x4MC_MCH.step` is kept.
  - *Still to do on the schematic (superseded by the two entries above):* run the `schematic-reviewer` on gpio_expander, rails_logic, usb_pd,
    io_switches, io and the root; look at the RESET stub (24 cells long to clear the chip-select label).
  - *Board (untouched by the swap):* still has the MCP23S08 footprint at (90, 20) on the back, so parity will
    show U25's value and footprint, R715-R718 missing and the new nets. R712 / R713 are placed at (92.25, 24.5) /
    (93.75, 23.5) unrouted; 3 unconnected remain from the FAULT work. Plan: study placement first (a 7.3 mm
    courtyard; the five new sources are at U125 (108, 49), U126 (104, 70), U28 (51, 33), U16 (55, 45), U106
    (132, 34)), show the user the spot, then swap the footprint and re-route the seven existing inputs, SPI and
    the five new nets. Snapshot the board signature before ripping anything.
  - *Not done:* BOM / CPL, renders, README sheet table, DESIGN_REVIEW, `pin_config.h` expander map (firmware has
    only an MCP23S08 driver, `src/gpio_expander.cpp`), dashboard. The MCP23S08 symbol, its BOM line and model
    entry are now unused: list them for the user before deleting.
  - *Generator note:* every `gen_schematic.py` run rewrites `cryocooler.kicad_pro` (colour format and the user's 56
    net-class patterns); restore it from git afterwards (`git checkout -- hardware/kicad/cryocooler.kicad_pro`
    once this WIP commit exists).
- **U125 3D model:** the user's `CYPD3177-24LQXQ.STEP` (rotation -90 about x) is in `LOCAL_STEP_MODELS`; the stock
  QFN model is removed from U125.
- BOM, CPL, renders and `cryocooler-schematic.pdf` regenerated. No Gerbers, no board ID stamp.

Open: `gen_schematic.py` drops 56 of the user's net-class patterns from `cryocooler.kicad_pro` on every
run (re-merge them). Stock not checked for the new parts. WSON-6 pads
differ from TI's example land pattern; no vendor land pattern for the CYPD3177. Inrush, non-PD sources,
the expected ESP32 reset at contract time: nothing bench tested.

## What changed from rev 5

- **Board:** 212 x 84 mm (max PCB in this housing is 212 x 170). The connector wall
  is the bottom edge; the top edge is free and carries the antenna notch. Bottom
  corners use the housing mounts, top corners glue domes.
- **All wall connectors on the front**, none back to back. Left wall, top to
  bottom: J12 cryocooler, J11 amp out, J2 12 V in. Right wall: SW3 power, J8, J9,
  J31, J30. Bottom wall: J5, J3, J4, J6, J13, J10, J14, J1, J36-J39, J32, J33.
- **In-board top-entry JST PH headers:** J15 display (6-pin, replaces J15 + J21),
  J34 RS-485 (4), J35 SPI expansion (10), J40 AUX (5).
- **J40 AUX (new):** 5 V, 3V3, GPIO11, GPIO13, GND. UART, I2C, 1-Wire, touch or GPIO.
- **Rev 6.1 (branch `rev6.1-schematic`), added to the routed board without a re-route**
  (`tools/rev61_headers_board.py`, hand-drawn tracks):
  - **J41 Qwiic / STEMMA QT** (JST SH BM04B-SRSS-TB, top entry): 1 GND, 2 +3V3,
    3 SDA = GPIO11, 4 SCL = GPIO13, on the same lines as J40 (shared 100 R, clamps and
    the unfitted 4.7 k pull-ups, R693 / R695: fit them for I2C unless the module has its own).
  - **J42 CAN out** (JST PH B3B-PH-SM4-TB): 1 CAN_L, 2 CAN_H, 3 GND, in parallel with J15.
  - **JP20** 0 R link (0603, fitted) in series with the 120 R terminator R516: remove it
    when the bus runs on through J42 and this board is no longer an end.
  - J15's pin names are now below its pins (J42 takes the space above) and J41 / J42
    have no pin names yet. DRC with parity is back to the rev 6 baseline.
  - J41 and J42 use JST's STEP models (user's files BM04B-SRSS-TB.STEP and B3B-PH-SM4-TB.STEP,
    `LOCAL_STEP_MODELS`), attached by `tools/rev61_headers_board.py`.
- **LT3045EDD** (3 x 3 mm DFN) replaces the LT3045HMSE (MSOP).
- **Rules:** 0.15 mm track and clearance for signals, 0.45 / 0.2 mm vias, no 0.1 mm
  exceptions, `Power12V` 0.5 mm for the router, new `iso_barrier` rule (1.5 mm).

## Deviations to know about

- **`IMU_CS` runs 2 mm on In1**, the GND plane, at (119.8, 27.5-29.55): the only
  way through the chip-select lines round the decoder U32.
- **U51 and C13 sit 3.6 mm right of where the approved placement had them**
  (`rev6_board.py place` would put them back over U32's pads).
- Via in U36 pad 4, ground via in U32 pad 19, and the In2 `Net-(J14-Pin_3)` track
  jogged round the U36 via.

## Tools

- `tools/rev6_board.py`: placement, pre-route and routing for this outline (modes
  as `rev5_board.py`, plus `rules`). **Do not re-run `place` or `route` on the
  routed board:** the hand work above exists only in `cryocooler.kicad_pcb`.
- `tools/placement_view.py`: draws a placed board with its sections (SVG).
- `tools/gridroute.py`: `VIA_TRACK_CLEAR` sets a new via's clearance to tracks
  apart from the 0.1 mm it keeps to pads. Rev 6 ran it with
  `FINE=1 CLEAR=0.15 VIA_TRACK_CLEAR=0.15`.
- `kicad/backup_rev6_routing_wip/`: routed snapshots (`rev6_2_open`, and
  `rev6_routed_clean`, the finished board before labels) and the one-off repair helpers
  (`unstick2.py`, `rip.py`, `box.py`, `near.py`, `drc.sh`).
- Running the KiCad tools steals window focus on the Mac; run long jobs when the
  user is away from it.

## How it was routed

Freerouting round 1 (20 passes, 58 min): 96 unconnected in KiCad, 7 of them
signals. Round 2 with neck-down off was worse and was stopped. On round 1's board:
thin segments widened to 0.15 mm, tie-via drills set back to 0.2 mm, clearance
faults ripped, `gridroute.py` (113 to 8), a rip-up loop (8 to 5), hand links and
the U51 move (to 1), then `route_legs.py` with way-points, a hand-drawn escape at
U32 pad 8 and the In1 hop. `rev6_board.py finish`, `gen_pcb.py link`,
`prune_flagged.py` until clean.

## Not done

- 73 parts have no label; 9 connectors have no pin names (J3, J5, J9, J35,
  J36-J39, J40).
- Ten parts sit outside their section: C33 C34 D13 D15 Q22 R13 R52 R83 R84 R88.
- Board ID block (the back carries `REV6`); `pcb-layer-stack.gif` is rev 5's.
- No vendor STEP for U2, the APGB0607 LEDs (D2, D3, D7, D11, D12) and the APHHS1005 LEDs (D6, D10), J34 or J40
  (envelopes).
- Glue-dome screw size against the 3.2 mm top holes.
- JLCPCB stock for the 5-pin and 10-pin PH headers; a price for this outline.
- ISOW7841AQDWERQ1: Mouser had 41 on 2026-11-18, Digi-Key none.

## Open with the user

- What goes in the housing lid window, and which side walls (flat or Pi-cut).
- Whether `Power12V` may stay at 0.5 mm, and whether the 2 mm In1 hop is accepted.
- A standards-based spacing for the 120 VAC nets (the board enforces 1.5 mm).

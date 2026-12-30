# Design review: datasheet audit

R, C and D references here use the 2026-11-05 numbering, where parts with the same MPN are consecutive (`tools/ref_map.py`).

Every IC and active discrete in the schematic was checked against its manufacturer datasheet
(pinout, supply range, required external parts, unused-pin rules, absolute maximums). The
connection-level findings are encoded as regression tests in
[`tools/datasheet_rules.py`](tools/datasheet_rules.py) (162 rules, run against the exported
netlist). ERC alone cannot catch a wrong circuit, so run both after any change:

```bash
kicad-cli sch export netlist --format kicadsexpr -o /tmp/cryo.net hardware/kicad/cryocooler.kicad_sch
python3 hardware/kicad/tools/datasheet_rules.py /tmp/cryo.net
python3 hardware/kicad/tools/verify_netlist.py /tmp/cryo.net      # GPIO map vs pin_config.h
```

## Errors found and fixed

These were wrong in my first version (several were also wrong in the original draft):

| Part | Problem | Datasheet fact | Fix |
|---|---|---|---|
| EMC2303 | ADDR_SEL tied to GND | ADDR_SEL decodes a **pull-up resistor** (Table 5-1): 33 kΩ → 0x4D | 33 kΩ to 3V3 |
| EMC2303 | PWM outputs unpulled | PWM outputs are open-drain by default and need a pull-up | 10 kΩ to 3V3 on PWM1/PWM2 |
| MIE1W0505 | VSEL tied to GND2 but a 5 V rail assumed | VSEL → GND2 gives **3.3 V**; 5 V needs VSEL to VOUT/float | Kept VSEL → GND2; the module now makes ISO_3V3 directly, so the LD1117 and ISO_5V on that side were removed |
| MIE1W0505 | Wrong output cap | 22 µF + 0.1 µF out, 10 µF + 0.1 µF in | Corrected. (It is an MPS part, not Murata.) |
| CL25 | Pin 2/3 swapped (VB was on NC) | VA = 1, VB = 2 (centre lead + tab), NC = 3 in both packages; N3 is TO-92, **N8 is SOT-89** | Fixed pinout; now **CL25N8-G (SOT-89)** as requested |
| Power LED | 120 Ω legs diverted the 25 mA away from the LED | CL25 is a 25 mA source shared by both legs | 330 Ω (about 9 mA reaches the LED) |
| ADP7182 | EN tied to GND | EN is dual-polarity (\|VEN\| ≥ 2 V); **EN = 0 V is off** | EN tied to VIN (−16.5 V) |
| ADP7182 | No stability cap | 100 pF across RFB1 recommended | Added |
| ADP5071 | Draft values (L1 10 µH, RC1 100 k, CC1 10 nF, …) | Tested values in Fig. 47 / Tables 9-11 | L1 3.3 µH, L2 6.8 µH, RC1 5.6 k / CC1 47 nF, RC2 12 k / CC2 68 nF, DFLS240 diodes, 10 µF/50 V outputs |
| ADP5071 | Rails only about ±15 V (no LDO headroom) | VPOS = 0.8 V (1 + RFT1/RFB1); VNEG = 0.8 V − 0.8 V·RFT2/RFB2 | RFT1 2.67 M / RFB1 137 k → +16.39 V; RFT2 2.55 M / RFB2 118 k → −16.49 V |
| ADP7142 / ADP7182 | 2.2 µF caps lose capacitance at 15 V DC bias | ≥ 1.5 µF effective required | 4.7 µF / 25 V |
| LSM6DSOX | SDx (pin 2) and SCx (pin 3) left floating | Must be tied to **VDDIO or GND** in I²C/SPI mode | Tied to GND |
| MCP4921 | Only 100 nF on VDD; Vref bias marginal | 0.1 µF + 10 µF on VDD; LM4040 needs ≥ 60-65 µA | + 10 µF; 8.2 k → 6.8 k |
| WS2812B | 3.3 V data into a 5 V part | VIH = 0.7 × VDD = 3.5 V | 74AHCT1G125 level shifter |
| AD633 | Output offset up to ±50 mV reached the amplifier | AD633 spec: output offset ±5 to ±50 mV | 10 µF DC-blocking cap + 100 kΩ |
| OPA1656 (sine gain stage) | R39 33 k gave 3.3 V pk (6.6 Vpp) full scale, under-using the amplifier's input range | ZE500.1 RCA input 0.2-6 V (unverified, from retailer listings); user wants Vctl 10 V = 10 Vpp (5 V pk, 3.5 Vrms) | R39 33 k → 51 k (gain 16.45, ~4.9 V pk with the AD9833's assumed 0.3 V pk; calibrate in firmware) |

## Verified as correct (no change needed)

| Part | Checked against | Result |
|---|---|---|
| LTC2954-2 (TSOT-23-8) | LTC2954 datasheet 2954fb | Pinout; no internal KILL pull-up (so the 5 V bias is required); KILL abs max 7 V; ONT floating = 32 ms; 100 nF PDT ≈ 0.7 s hold-off; EN#/INT# ratings |
| ESP32-S3-WROOM-2 | Datasheet v1.7 | Pins 28-30 are NC; IO47/48 are 1.8 V on R16V parts; strapping pins; EN needs a defined level |
| AD633JR (SOIC) | AD633 Rev A (pin drawing) | 1 Y1, 2 Y2, 3 −VS, 4 Z, 5 W, 6 +VS, 7 X1, 8 X2; ±15 V; RL ≥ 2 kΩ |
| AD9833 | AD9833 Rev E | COMP 10 nF → VDD, CAP/2.5V 100 nF, 0.1 + 10 µF on VDD, VINH 2.8 V at 5 V VDD |
| OPA1656 / OPA188 | TI datasheets | Pinouts, supply (VS ≤ 40 V), NC pins may float |
| INA239 (replaced the I2C INA237 on 2026-10-14) | TI SLYS027A | VSSOP-10 pinout (1 CS, 2 MOSI, 3 ALERT open-drain, 4 MISO, 5 SCLK, 6 VS, 7 GND, 8 VBUS, 9 IN−, 10 IN+); SPI mode 1, up to 10 MHz; **MISO is tri-stated while CS is high, so it shares the main SPI bus**; VS 2.7-5.5 V (3.3 V logic, push-pull MISO at VS); IN+/IN− polarity unchanged from the INA237 design; VBUS shares the filtered IN− node instead of the demo board's unfiltered tap (its 1 MΩ input draws about 12 µA, a 0.6 mV drop across the 49.9 Ω resistor, and pins 8/9 are adjacent so it routes without a via); ±163.84 mV range (about 10.9 A at 15 mΩ); input filter R ≤ 100 Ω with 0.1-1 µF (49.9 Ω ×2 + 470 nF, about 0.1 % gain error against the 92 kΩ input impedance, trim through SHUNT_CAL); MANUFACTURER_ID 0x5449 |
| ADS1220 (replaced the I2C ADS122C04 on 2026-10-14) | TI SBAS501D | TSSOP-16 pinout (1 SCLK, 2 CS, 3 CLK, 4 DGND, 5 AVSS, 6 AIN3/REFN1, 7 AIN2, 8 REFN0, 9 REFP0, 10 AIN1, 11 AIN0/REFP1, 12 AVDD, 13 DVDD, 14 DRDY, 15 DOUT/DRDY, 16 DIN); pins 4-14 sit where the ADS122C04 had the same functions, so the RTD wiring is unchanged; SPI mode 1 only; **DOUT/DRDY is Hi-Z while CS is high**; CLK tied to DGND (internal oscillator); unused DRDY may be left open or pulled up; AIN2 may float; AIN3/REFN1 low-side switch stays open (PSW = 0); ratiometric 4-wire RTD circuit, VREF ≥ 0.75 V (0.975 V); 20 SPS single-shot conversion = 204850 tCLK = 50 ms |
| ISO7741 | TI SLLSEP4K | Pinout and channel directions, 0.1 µF decoupling, default output high |
| ACS37800 | Allegro datasheet | Pinout, 3.3 V variant, 0.1 µF, 4 × 1 MΩ + RSENSE divider (Fig. 1), SPI VIH 2.8 V |
| LD1117S33 | ST Rev 26 | Pinout (tab = VOUT), ≥ 10 µF output cap, 5 V input within the 15 V limit |
| LM66100 (added 2026-11-04) | TI SLVSEZ8A | Pinout (1 VIN, 2 GND, 3 CE, 4 NC, 5 ST, 6 VOUT); two wired as Fig. 17, because Fig. 15's plain cross-tied CE turns both off when the inputs are equal; VIN 1.5-5.5 V, 1.5 A, 79 mΩ typ at 5 V; ST sinks 0.5 mA through the 10k pull-up (1 mA abs max); unused ST tied to GND, N/C left open |
| AP63205 | Diodes DS41326 Rev 3-2 | Pinout 1 FB, 2 EN, 3 VIN, 4 GND, 5 SW, 6 BST; component values from Fig. 1 / Table 3; VIN ≤ 32 V |
| IRF4905S, BSS84, BSS138 | Infineon / Diodes / onsemi | Ratings and VGS(th); ±20 V gate limit not exceeded |
| USBLC6-2SC6 | ST Rev 7 | Pinout; drawn as a pass-through (ESP32 side on pins 4/6, connector side on 3/1) so each data line crosses the protection device instead of being tied across it |
| LM4040 | TI LM4040-N | SOT-23 pinout (pin 3 may float) |
| SG-8002CA | Epson datasheet (supplied) | Pin map 1 OE/ST, 2 GND, 3 OUT, 4 VCC; **PH = 5 V CMOS** with OE (high or open = enabled); 0.01-0.1 µF bypass; no filter in the supply line; 7.0×5.0 mm, 5.08 mm pitch footprint. Order the PH variant, e.g. SG-8002CA 25.000000 MHz PH |
| Alphacool ES | Datasheet + manual | Standard 3-pin fan connector; NTC 0.53-194 kΩ (10 kΩ at 25 °C) |

## Resolved: 12 V → 5 V stage

The LD1117S50 (7 V drop, estimated 1.9-4.1 W in a SOT-223, VIN abs max 15 V) was replaced with the
**Diodes AP63205WU-7** 5 V / 2 A synchronous buck, using the datasheet circuit (DS41326 Fig. 1 / Table 3):
4.7 µH (Bourns SRN6045TA-4R7M: 26 mΩ, Isat 6.8 A, Irms 4.5 A), 10 µF + 100 nF input, 2 × 22 µF output,
100 nF bootstrap, EN to VIN, FB to the 5 V output. VIN rating is 3.8-32 V (40 V for 400 ms), which covers the
26 V TVS clamp. Estimated loss at 0.3-0.6 A is 0.1-0.4 W (θJA 89 °C/W, about 10-36 °C rise). The LD1117S33
stays on the 5 V rail (1.7 V headroom, about 0.7 W at 400 mA).

## Supply: Dell XYK93 (Delta DPS-2000EB class)

Reseller listings give about 12.2 V at about 164 A (200-240 V mains in) and a 12 V standby rail rated 3.5 A. Check
the Delta DPS-2000EB datasheet for the exact figures and the PS_ON pinout (I could not find it).

* **Use the main 12 V rail** with PS_ON held low (breakout board). The standby rail is limited to 3.5 A, which is tight
  for the fans and pump. The LTC2954 button still works, because it switches the board's own supply.
* **Fault current:** the supply can deliver about 160 A, so the 5 A SMD fuse (F1) is a backup only; confirm its
  DC breaking capacity in the chosen part's datasheet (F1 is now the Littelfuse 0453005.MR, 125 V AC/DC, 50 A breaking capacity). Add an **inline high-breaking-capacity fuse (7.5-10 A, for example an
  automotive blade fuse) at the PSU end** of the cable.
  J2 is now a 5.5 x 2.1 mm jack (Tensility 54-00164): 5.5 A up to 40 C and derating above, so that inline fuse no longer protects the jack; F1 does.
* **Standby LED current** (about 25 mA, 0.3 W) is not a concern on a mains-powered supply.
* The 12.2 V level is inside every regulator's limits (AP63205 3.8-32 V, LTC2954 2.7-26.4 V, IRF4905 55 V).

## Open issues

1. Power LED draws about 25 mA from VIN in standby (the CL25 current is always flowing); acceptable on this supply.
2. *Resolved:* ACS37800 chip-select moved from GPIO43 (U0TXD, toggles with ROM boot messages) to **GPIO17**
   (`pin_config.h` updated), and 10 kΩ pull-ups to 3V3 on the ISO7741 CS, SCLK and MOSI inputs give defined idle
   levels while the ESP32 GPIOs float in reset.
2. Order the AP63205 as **AP63205WU-7** (fixed 5 V, 1.1 MHz); the 5 V buck switches with ±6% spread spectrum,
   so keep the SW node and input loop small on the PCB.

## INA239 swap (2026-10-14)

* CS is on **GPIO3** (module pin 15). It is a JTAG-source strapping pin, but an idle-high CS with a 10 kΩ pull-up reads 1 at reset, which is the default USB-JTAG selection. IO47/48 are 1.8 V on the N32R16V and IO0/45/46 are boot straps, so IO3 was the only safe free pin.
* ALERT drives only the red LED (10 kΩ pull-up + 1 kΩ + LED, same pattern as the EMC2303 ALERT#); it is not wired to an MCU pin.
* Footprint is unchanged (`TSSOP-10_3x3mm_P0.5mm`); the datasheet's DGS VSSOP-10 is also a 3 x 3 mm, 0.5 mm pitch part, but the land pattern was not compared against the package drawing.
* The INA239 runs from the same 3V3 rail as the ESP32 (derived from the 12 V input or, since 2026-11-04, USB VBUS through the LM66100 pair), so the chip and the MCU lose power together and the SPI lines cannot drive an unpowered INA239 for more than the brief rail fall time. Firmware reports the chip offline after 3 failed ID reads.
* ERC: the LSM6DSOX SDO pin type was changed to tri-state, matching the INA239 SDO, because both now share MISO. **The LSM6DSOX SDO behaviour with CS high is not confirmed from its datasheet text**; confirm it is high-impedance before relying on the shared bus (bench check: scope MISO with the IMU idle).

## ADS1220 swap and debug aids (2026-10-14)

* ADS1220 CS is on **GPIO44 (U0RXD)**: the console is native USB CDC, UART0 is otherwise unused, and the pin is not a strapping pin. A 10 kΩ pull-up holds CS high. U0TXD (GPIO43) was exposed only as a test point (`UART0_TX`) for the ROM boot log; since 2026-10-20 it carries the `PG_15V_N` power-good flag instead (see below).
* Register values used by the firmware (checked against the register map): REG0 = 0x61 (AIN1/AIN0, gain 1, PGA bypassed), REG1 = 0x00 (20 SPS, normal mode, single-shot), REG2 = 0x54 (REFP0/REFN0, 50/60 Hz rejection, IDAC 250 µA), REG3 = 0x80 (IDAC1 on AIN3). The 50/60 Hz rejection is new compared with the ADS122C04 configuration.
* DRDY is not wired to the MCU; it has a 10 kΩ pull-up and a test point. The firmware waits 60 ms after START/SYNC instead.
* New `debug` sheet: one test point per useful net (power rails, three GND loops, ISO_GND loop, SPI bus, every chip select, I2C, interrupts, PWR_KILL/PWR_INT, EN, BOOT, TXD0, SIG_SINE, NTC_ADC, FLOW_TACH, STATUS_RGB) plus LEDs on +5V, +15V, −15V and ISO 3V3 (4.7 kΩ on the ±15 V rails, 1 kΩ on the others). **The ISO 3V3 LED returns to ISO_GND, not GND**, so the isolation barrier is not bridged. Test points on isolated nets sit inside the ISO_GND island.
* Test points are 1.5 mm SMD pads; ground points are 2.5 mm loops for scope-ground clips.

## Compressor relay driver and sheet cleanups (2026-10-14)

* The compressor relay was never on the board (the old firmware talked to an off-board SparkFun Qwiic relay at I2C 0x19). It is now a GPIO-driven high-side switch on the new `compressor_relay` sheet, the same BSS138 + BSS84 stage and red/green LED as the amplifier REM switch, with a 1N4148W flyback diode across the output. GPIO16 drives it; the LTC2954 INT# line is no longer wired to the MCU (it keeps its pull-up and a test point).
* **Current limit:** the BSS84 stage is rated for about 130 mA, so the output is for a relay coil or SSR input, not a compressor. The output connector is a 2-pin JST XH.
* `amp_control` and `compressor_relay` share one generator function (`rem_switch`), so they stay identical.
* The isolated SPI lines now run as straight wires from the ISO7741 outputs to the ACS37800 (its MOSI/SCLK/CS/MISO symbol pins were reordered to match); the `ISO_*` net labels are gone. Datasheet rules check that each ISO7741 output reaches the matching ACS37800 pin.
* USB VBUS (connector, 4.7 uF cap and the USBLC6 clamp) is one wire with a single label that names the net, instead of two labels.

## SN74LVC138A chip-select decoder (2026-11-05)

The eight shared-bus chip selects now come from U32, freeing GPIO1, 5, 7 and 47. Moving them to the MCP23S08 was rejected: U25 shares the bus, so its deselect write would clock into the still-selected device (`0x40` is a valid ADS1220 WREG).

* **Part:** SN74LVC138A (TI SCAS291), on unswitched +3V3; first SN74LVC138APWR, now SN74LVC138ARGYR (see "U32 in VQFN"). At 3.3 V: VIH 2 V, tpd max 6.7 ns from A/B/C and 6.5 ns from G2A, well under the GPIO write time.
* **Control:** A/B/C = GPIO3/44/45, G2A = GPIO8, G1 +3V3, G2B GND. R18 holds G2A high until firmware runs; R17 and R19 keep the GPIO3 and GPIO45 strap levels.
* **Removed:** U30, R178, C127, net `DISP_CS_1V8` (the 1.8 V GPIO47 display CS problem goes away), and the now-redundant pull-ups (old numbers R45, R61, R168). U31 stays for `DISP_DC`. TP41 (STATUS_RGB) was removed at the user's request, for silk room.
* **Firmware:** chip selects are IDs 100-107, handled by strong `pinMode` / `digitalWrite` overrides in `src/spi_select.cpp`. The ceiling is `int8_t`, Adafruit BusIO's CS type.
* **Open, back-feed:** Y outputs drive high from power-on, while the ADS1220, IMU, AD9833 and MCP4921 can sit on jumpered rails. With JP5 (+3V3_CH) or the +3V3_SG jumper out, the line can back-feed through a CS clamp diode, the rev 1 bench finding on ADS1220 CS. Firmware already drove these lines high after boot, so what is new is the time before firmware runs. No series resistors added.
* **Decoupling:** C39 is about 4 mm of 0.3 mm track from VCC pin 16, because the fan-out left no room closer. Check it on the scope.
* **Not verified on hardware:** clean selects during boot and traffic, all 8 devices responding, normal boot with the straps. AD9833, LSM6DSOX and ST7789 chip-select timing was not checked against a datasheet; GPIO writes take far longer than the decoder delay.

## EMC2303 and SC18IS604 replaced (2026-11-04)

Schematic and firmware only; the PCB still has the old parts. The board now has no I2C. Fan and pump run from ESP32 LEDC and PCNT, and an MCP23S08 takes over the bridge's GPIO job plus the two status LEDs. Every GPIO was in use, so this is what freed the pins.

* **PWM:** GPIO9 (fan) and GPIO14 (pump) -> 1 kΩ -> BSS138 gate, drain to connector pin 4. The Intel 4-wire spec allows 5.25 V open circuit on PWM and the ESP32-S3 limit is VDD + 0.3 V, so a GPIO must not connect directly. 25 kHz sits in the spec's 21-28 kHz range.
* **Inverted:** GPIO high = FET on = 0% drive, and firmware writes `255 - duty`. 10 kΩ gate pull-ups to +3V3 keep 0% drive while the GPIO floats at boot, which matters because the pump stalls above about 4400 RPM.
* **Tach:** connector pin 3 -> 4.7 kΩ to +3V3_COOL -> 1 kΩ -> GPIO15 (fan), GPIO21 (pump).
* **MCP23S08:** on +3V3 so a jumper cannot take down the power-good flags or LEDs. The 74LVC1G125 is gone because the datasheet gives SO a disable time (Fig. 2-6, parameter 14: 100 ns max). VIH is 0.8 VDD = 2.64 V; the power-good nodes are 3.3 V when good.
* **Status LEDs:** READY and FAULT now need SPI and the expander. The WS2812B on GPIO38 still shows status if they fail. `PG_15V_N` stays on GPIO43 and the amplifier interlock stays in hardware.
* **Not specified:** the BSS138 datasheet gives RDS(on) at 4.5 V and 10 V only. The load is under 5 mA, so 3.3 V gate drive is not expected to matter; check the PWM low level (0.8 V max) on the bench. The MCP23S08 pin table does not mention the exposed pad; it is tied to VSS, as Microchip's sibling MCP23S09 allows.
* **Footprint:** KiCad's QFN-20 2.7 mm pad version has pad centres at ±1.95 mm against the datasheet's ±2.00 mm land pattern, with the same 0.2 mm pad-to-centre gap. Thermal vias, if used, must be filled or tented.
* Reference numbers of removed parts stay unused; U25 is now the MCP23S08.

## SC18IS604 I2C bridge (2026-10-14, superseded above)

Requested so every ESP32 peripheral is on SPI. The first part named, SC18IS606, bridges the other way (I2C host to SPI devices); the SPI-to-I2C part is the **SC18IS604** (NXP rev. 1.0, 22 Sept 2021, TSSOP16; replaces the discontinued SC18IS600/601).

* Pinout checked from the datasheet: 1 SDA, 2 SCL, 3 INT#, 4 RESET#, 5 GPIO4 (input only), 6 GPIO3, 7 GPIO2, 8 CS#, 9 GPIO0, 10 MOSI, 11 SCLK, 12 VDD, 13 VSS, 14 MISO, 15 VREFP (connect to VDD), 16 GPIO1. VDD 1.71-3.6 V, SPI mode 3 up to 1.2 MHz, at least 8 us between SPI bytes, I2C up to 375 kHz.
* INT# is open-drain and must not be held low at power-on or reset, so it only gets a 10 kΩ pull-up and a test point; firmware polls I2CStat (0xF0 = done, 0xF3 = busy). RESET# has a 10 kΩ pull-up and GPIO9.
* **MISO:** the datasheet does not say MISO is high-impedance while CS is high, and the ACS37800 already showed a part that corrupts a shared bus. A 74LVC1G125 (OE# = CS) gates MISO onto SPI_MISO, so the bridge cannot drive the bus unselected. Remove it only after confirming the behaviour on the bench.
* Unused GPIO0-4 are left open (they are input-only after reset with weak pull-ups; the datasheet gives no unused-pin rule).
* I2C pull-ups (4.7 kΩ to 3.3 V) moved from the root sheet to the bridge sheet; the EMC2303 sheet still connects through the global SDA/SCL nets.
* The datasheet is inconsistent about the I2CTO / I2CStat register addresses (Table 4 says 0x03 / 0x04, Table 8's title says 0x04); the firmware only uses I2CClock (0x02) and I2CStat (0x04, matching Table 4 and the SC18IS600 family). **Verify on hardware.**
* The EMC2303 now costs about a millisecond per register access (SPI command, I2C transfer, status poll, buffer read) instead of a few hundred microseconds on a direct I2C bus.
* The bridge cannot free an EMC2303 that holds SDA low; only cycling the EMC2303's power does.

## Not verifiable from a datasheet I could read

* **LM4040 accuracy grade:** choose the A or B grade for the DAC reference.
* **MIE1W0505 footprint:** your vendor model (SnapEDA); I checked pad names, not the land pattern.
* **SPI modes** (AD9833 mode 2, ACS37800 mode 3, others mode 0/3): set by the firmware libraries.
* **PCB-level items** (creepage between ISO_GND and the logic side, ground returns, copper pours).

## PCB layout open items (updated 2026-10-14)

0. **New this round:** 0.35 mm via-in-pad on 0.5 mm pitch ground pads (U23, U4), 0.075 mm annular ring; the INA239 VBUS joins IN− (adjacent pads); the compressor relay output connector and the bridge sit in the open middle of the board rather than on an edge; the PCB shares a 4-layer stack with 40 test points.

## PCB layout open items (first pass, 2026-10-05)

1. **Terminal rating:** J11/J12 are now SMT TE 2305908-2 / -3 (check their rating against the drawing; first pass used Phoenix MKDS 1.5, about 8-12 A) while the ACS37800 path is a 30 A part; the
   pre-routed copper is a single 2 mm F.Cu trace per side (about 4-5 A at 1 oz). Confirm the real cryocooler current and widen / double-side the copper or use heavier terminals.
2. **12 V copper:** VIN / +12 V / VSW reworked for 4 A total (see `hardware/archive/HANDOFF_145.md`); check with a thermal camera at full load.
3. **Via-in-pad:** U11 pin 4 and U2 pin 2 (GND) use 0.45 / 0.2 mm via-in-pad; order filled/capped vias or move the neighbours.
4. **Isolation:** the ISO_GND island has 1.5 mm keep-out bands, which is a pour/copper gap, not a certified creepage figure; the isolator packages set the real barrier.
5. **USB:** D+/D- are 0.2 mm tracks; impedance (90 ohm) is not verified against the fab stackup.
6. **Not checked:** the MIE1W0505 land pattern (vendor model), antenna clearance beyond the module's keep-out, thermal rise of the AP63205 / ADP5071 copper, silkscreen cleanup (21 overlap warnings).

## LT3097 replaces the ADP7142 / ADP7182, with a power-good interlock (2026-10-20)

* The two LDOs are replaced by one **LT3097** (datasheet Rev. 0, read pp. 1-11, 34-45): dual ±500 mA, INP / INN from the ADP5071 rails (limits ±2 V to ±20 V), ENP/UVP and ENN/UVN tied to their inputs, ILIMP / ILIMN to ground, pins 13 and 19 and exposed pad 23 to GND, exposed pad 24 to INN (-16V5, no ground copper or vias under it).
* **Output voltage:** V = 100 µA × R_SET, so 147 kΩ gives ±14.7 V. +15 V is the top of the positive range (0-15 V), and ±1 % on the resistor and the SET current would land above it with 150 kΩ. The rails are therefore about 0.3 V under the old nominal; every load is rated well above 14.7 V.
* **Capacitors:** the datasheet asks for at least 4.7 µF (INP) / 10 µF (INN) on the inputs and 10 µF *effective* on each output, and its Fig. 129 shows X7R parts losing a large share of their capacitance at 15 V DC. The outputs and the -16V5 input each have two 22 µF / 25 V X7R 1210 in parallel and the +16V5 input has one (no 22 µF / 50 V X7R 1210 could be sourced); they double as the LT8582 outputs. **Not verified:** the ADP5071 loop with the larger output capacitance (RC1 5.6 kΩ / CC1 47 nF, RC2 12 kΩ / CC2 68 nF were set for 10 µF) and the effective capacitance from the maker's DC-bias curve.
* **Start-up:** SETP / SETN get 1 µF / 50 V bypass capacitors; with fast start-up disabled the ramp would take about 2.3 × R × C = 0.3 s, and the PGFB dividers (which also set the power-good threshold) keep fast start-up enabled.
* **Power good:** PGP and PGN are open-collector and pull *low* when bad. A plain pull-up to +3V3 would read "good" with no power, so each pin gets its own node fed from +15 V (`PGP_15V`, `PGN_15V`: 220 kΩ / 62 kΩ, about 3.2 V); with its rail missing a node reads under 0.3 V, which relies on the weak PG_15V pull-up below. PGFBP / PGFBN dividers (432 kΩ / 10 kΩ) trip at about 13.3 V (90 %).
* **One LED per PG pin:** each node gates a BSS138W (SOT-323) that pulls a green 0402 LED (1 kΩ to +3V3) low: D11 = +15 V, D12 = −15 V. A BAT54AW (common anode, SOT-323) with a 470 kΩ pull-up to +3V3 (10 kΩ lifted dead nodes to 2.2 V through their 62 kΩ dividers and read good) ANDs the two nodes into `PG_15V`, so the interlock and flag are unchanged: Schottky forward drop plus the pin's saturation voltage keeps PG_15V well under the BSS138's 0.8 V minimum threshold whenever either node is low.
* **Interlock:** Q9, a second BSS138 in series with the amplifier REM level shifter's source, is gated by `PG_15V`; REM cannot turn on without both rails. Q10 (BSS138W) buffers `PG_15V` into the active-low `PG_15V_N` flag on GPIO43 (1 kΩ series resistor; GPIO47/48 are 1.8 V on this module). The amplifier module logs every change of `PG_15V_N`.
* **Reference numbers:** U21 is the LT3097 and U22 is retired; new parts took numbers above the old highest, so no other reference changed at that time.
* **PCB (done 2026-10-20):** regenerated and routed with Freerouting 2.5.0, then cleaned with `tools/fix_route.py` (see README). Module boxes changed: ±15 V +2 mm down, COLD HEAD TEMP 0.3 mm wider, U16 2 mm lower; the new `power_good` sheet lives in the RAILS ±15V box, in its free bottom-left corner next to the LT3097 it indicates (0402 resistors, SOT-323 FETs and one BAT54AW keep it small; its parts are placed last, and the box's own passives and debug LEDs are frozen at their previous positions in `PLACEMENT`, so adding it moved nothing else), Q9 beside the REM FETs. The LT3097's same-net 0.5 mm-pitch pads are joined by 0.2 mm `PAD_BRIDGES` stubs and its GND pad vias are pre-placed. DRC: 0 unconnected, 0 schematic-parity issues, no copper violations (remaining: the old TP24 / U1 courtyard overlap, silkscreen warnings, one dangling 0.2 mm stub). Gerbers, the JLCPCB zip, renders, BOM and CPL were regenerated. **Not checked:** pad 24 (INN, -16.5 V) clearance to ground copper beyond what DRC covers, and the 22 µF / 50 V parts' real capacitance at 15 V.
* **Other open items:** LT3097 availability and price, and the 1 µF / 50 V part number, are unchecked. Bench: rails read about ±14.7 V, PG rises only after both are good, pulling JP2 drops it and REM cannot be switched on.

## Rev 2: bench fixes, LT8582, display, UCS 125-87 board (2026-11-02)

Driven by the rev 1 bench results in `hardware/TODO.md`.

* **R35 (sine gain stage):** 51k → 22k ∥ 1 nF C0G (the bench fix): gain 7.67, about 2.3 V pk at Vctl = 10 V, pole near 7 kHz. The sim project mirrors it.
* **J3 / J4 (2026-11-03):** right-angle 2.54 mm 3+1 PC fan headers replace JST XH, so standard fan plugs fit. Same pinout (GND, +12V, TACH, PWM). No maker drawing or current rating exists for the part; dimensions come from a CAD model.
* **J5 (2026-11-03):** Wurth 61900311021, right-angle 3-pin locking header, 3 A, replaces JST XH (datasheet rev 002.000).
* **J6 / J7 / J13 (2026-11-03):** Sullins SWR25X-NRTC-S02-RB-BA, right-angle 2-pin, 3 A, replaces the Adafruit 1769 JST PH. Cables need SWH25X housings.
* **R35 (superseded 2026-11-03):** feedback is now R35 47k + R92 2.4k in series (49.4k), with the 1 nF across both: gain 15.97, pole near 3.2 kHz. Bench: 51k gave 10.3 Vpp at Vctl = 10 V, so 49.4k should give about 10.0 Vpp (scaled, not yet measured). Swap R92 to trim.
* **LT8582 replaces the ADP5071** (datasheet `dev/8582f.pdf`, the p.30 "5V to ±12V" circuit at 1.5 MHz, RT 53.6k). VIN1/2 and SHDN1/2 tie to `+5V_PS15` (as on p.32), SYNC1 grounded, CLKOUT1 → SYNC2, GATE1/2 unused (no output-disconnect PMOS). RFBX1 = (16.4 − 1.204) / 83.3 µA = 182k, RFBX2 = (16.5 + 0.007) / 83.3 µA = 198k. Boost L 4.7 µH (XAL6060-472, L_MIN about 2.8 µH at duty 0.72). Inverting: the datasheet's subharmonic limit at duty ≈ 0.80 is L ≥ 5.6 µH (L_MAX about 14 µH), so the coupled inductor is a 10 µH **MSD7342-103** (windings 1-3 / 2-4, dots at VIN and VOUT as in the datasheet), C1 2.2 µF / 50 V (sees VIN + |VOUT|), DFLS240 clamp with its anode on node X. **Not verified:** the VC compensation (datasheet ±12 V values) at ±16.5 V; check both loops' transient response on the bench.
* **Power-good flags:** LT8582 PG1 / PG2 (open drain, 0.5 mA max) pull 20k / 39k nodes from `+5V_PS15` (0.25 mA sink, 3.3 V when good, 0 V when unpowered). The four flags (LT3097 PGP / PGN, LT8582 PG1 / PG2) go to SC18IS604 GPIO1-4 (GPIO4 is input-only; all GPIOs power up as inputs, datasheet Table 4/5). The bridge runs from `+3V3_COOL`, so with JP4 removed the flags cannot be read. The `PG_15V` interlock and `PG_15V_N` on GPIO43 are unchanged.
* **Display:** Phoenix DCT T 2,4 QVGA S RTOUCH (datasheet 109921): ST7789V, 4-wire SPI half duplex, VCC 2.6-3.3 V (3.6 V abs max), FH12-14S-0.5SH, pins 1-4 raw resistive touch (YU, XL, YD, XR). The backlight is 4 parallel LEDs at 3.0 V / 60 mA: +5 V through 39 Ω (0805), low-side BSS138 switched by bridge GPIO0 with a 100k pull-down (off until the firmware enables it). Touch: TSC2046E (TI SBAS417B) on the shared bus; DOUT and BUSY are high-Z with CS high, internal VREF needs no bypass, VBAT / AUX grounded. GPIO45 (touch CS) and GPIO46 (display RESET) are strapping pins: 10k pull-downs keep their default levels. **Open:** whether pin 1 of the display's FFC lands on pin 1 here depends on the cable's contact sides (same-side vs opposite); check against the cable before ordering.
* **J14 RJ45:** the three jacks listed in the TODO are all MagJacks (integrated LAN transformers), which would block the DC power and SPI to the IMU. Replaced by the plain shielded SMT Amphenol **RJSSE-5380** (drawing P-RJSSE-5380 rev E, footprint generated by `tools/make_footprints.py`). T568B pairs: 1-2 SCK / GND, 3-6 MOSI / MISO, 4-5 +3V3 / CS, 7-8 INT1 / INT2; shield to GND. The far end needs a matching RJ45-to-breakout adapter.
* **J11 / J12:** 3-way MKDS 1,5/3-5,08; pin 3 of each is a protective earth passed straight through (`EARTH`, 1.5 mm net class), nothing else on the board touches it. J8 / J9 (amp REM and signal) became 3.5 mm Phoenix PT 1,5/2-3,5-H.
* **Jumpers / LEDs / passives:** JP1-JP5 are Keystone 5110 "true zero ohm" 0603 jumpers on standard 0603 pads (catalog p.60). Single-colour LEDs are 0402 at about 1 mA (1.5k on 3.3 V, 3.3k on 5 V, 13k on 15 V; green for good, red for faults); the 5 V (yellow) and ±15 V (white) indicators are now green. Resistors default to 0402 (the CL25 LED resistors keep 0603, see the standby-LED open item), caps ≤ 100 nF are 0402 50 V, 1 µF 0603.
* **Test points:** labelled with their net names on the silkscreen; new ones on DDS_SINE (raw AD9833 output). IMU INT1/2, ESP_EN and ESP_BOOT test points were dropped for space (the last two are reachable on the RESET / BOOT buttons). The SCK, MOSI, MISO, A_MISO, chip-select (TP18-TP28) and SCL (TP31) test points were removed on 2026-11-03; those numbers stay unused and SDA (TP30) stays.
* **J11 / J12 / J8 (2026-11-04):** TE 2305908-2 and 2305908-3 (SMT, drawing C-2305908 rev A1) and Phoenix 1821698 (MC 0,5/2-G-2,54 SMD, drawing 00783144 rev 02). The SMT joints take the plugging force; J11 and J12 have no pegs. 3D: maker STEP files for all three.
* **MCP23S08 board (2026-11-04):** U30 / U31 SN74LV1T34 (VIH 1.36 V at 3.3 V) lift the 1.8 V GPIO47/48 for the display. L1 SRP6050CA-4R7M, L2 SRP7050TA-4R7M, L3 MSD7342-103 kept; the SRP powder cores need a bench check at 1.5 MHz. See `hardware/archive/HANDOFF_145.md`.

## Smaller analog packages (2026-11-05)

Three SOIC-8 parts move to smaller packages at the same board centres, front side.

* **U5:** OPA1656ID (dual, unit B spare) → OPA1655DBVR, the single version, SOT-23-5 (TI SBOS901C). Pins 1 OUT, 2 V-, 3 +IN, 4 -IN, 5 V+. The SPICE project still uses TI's OPA1656 model.
* **U9:** OPA188AID → OPA188AIDBVR, SOT-23-5. Pins 1 OUT, 2 V-, 3 +IN, 4 -IN, 5 V+. It is ordered from Digi-Key, so it leaves the Mouser list; check live stock.
* **U7:** MCP4921-E/SN → MCP4921-E/MC, 3x2 mm DFN-8. Footprint checked against Microchip land pattern C04-2123A. The exposed pad (pin 9) ties to GND with a via (DS22248 3.8). VOUT and VSS keep their pin numbers.
* **Board:** `tools/small_packages_board.py` swaps the parts and rips their nets. New routing, plus three new GND stitching vias around U5 and U9. Three short segments near these parts sit about 1-2° off 45° (AD9833_FSYNC, +15V, -15V).

## U32 in VQFN (2026-11-05)

* **U32:** SN74LVC138APWR (TSSOP-16) → SN74LVC138ARGYR (RGY VQFN-16, 3.5x4 mm), same centre and rotation. Pins 1-16 keep their functions (TI SCAS291). KiCad's stock RGY footprint covers TI's RGY0016A land pattern: EP 2.05x2.55, pads extend 0.2 mm further out.
* **Exposed pad:** tied to GND with one 0.2 mm drill via. TI requires it soldered but this datasheet doesn't name a net; G2B (pin 5) and GND (pin 8) join it on F.Cu.
* **Silk:** the `138` part name is gone, because the exposed pad leaves no room for it.
* **Board:** `tools/u32_rgy_board.py`. The chip-select nets total 50 vias and 514 mm, was 49 and 510. C39 is 4.4 mm from pin 16, was 3.1.

## U27 in VQFN (2026-11-05)

* **U27:** TSC2046EIPWR (TSSOP-16) → TSC2046EIRGVT (RGV VQFN-16, 4x4 mm, 250-piece reel), same centre, back side. Both are TI Last Time Buy. Pins renumbered from TI SBAS417 (5 +VCC, 6 X+, 7 Y+, 8 X-, 9 Y-, 10 GND, 11 VBAT, 12 AUX, 13 VREF, 14 IOVDD, 15 PENIRQ, 16 DOUT, 1 BUSY, 2 DIN, 3 CS, 4 DCLK, 17 exposed pad).
* **ESD:** the part rates X+, X-, Y+ and Y- to ±15 kV IEC contact, so no TVS is added. TSC2046IRGVR is the active fallback: same pins and footprint, but no IEC rating.
* **Exposed pad:** tied to GND with one via, joined to pins 10-12 on B.Cu. TI says analog ground or floating, kept off digital ground if possible; this board has one GND.
* **Footprint:** stock Texas_RGV0016A covers TI's RGV0016A land pattern (drawing in the INA3221 datasheet; the TSC2046E sheet only shows the outline). EP 2.1 vs (2.16), pads extend further out.
* **Decoupling:** C36 (100 nF) moves to (52.7, 11.6) with `tools/c122_move.py`, 3.2 mm from pin 14 and 7.1 mm from pin 5, was 9.1 and 8.2. C47's reference is hidden because there is no room for it.
* **Board:** `tools/u27_rgv_board.py`. Pads 2, 3, 7 and 15 are via-in-pad. Rotation stays 0, so SPI moves to the west side and the panel lines to the north, and SPI_SCK / SPI_MOSI gain 4 and 2 vias.

## TL6800AF260QJ power button (2026-11-05)

* **SW3:** TL3342F160QG → E-Switch TL6800AF260QJ. SPST, 50 mA / 12 VDC (same rating), 260 gf, 500,000 cycles, IP67, 3.1 mm high.
* **Land pattern:** datasheet Recommended PCB Layout, 9.5 x 5.4 mm overall with a 4.0 x 2.6 mm inner gap, so four 2.75 x 1.4 mm pads at (±3.375, ±2.0). The footprint is our own, `SW_E-Switch_TL6800AF`.
* **Pins:** the datasheet joins 1-2 and 3-4. As on the stock TL3342 footprint, pads "1" are pins 1 and 2 and pads "2" are pins 3 and 4, to match `Switch:SW_Push`.
* **Circuit:** unchanged, contact from LTC2954 PB and J7 pin 1 to GND.

## PTS810SJM250SMTR LFS reset and boot buttons (2026-11-05)

* **SW1, SW2:** TL3342F160QG → C&K PTS810SJM250SMTR LFS (Littelfuse datasheet rev 02/02/26). SPST NO, 50 mA / 16 VDC, ≤ 500 mΩ, 1.6 N ± 0.5, 150,000 cycles, grey actuator, 2.5 mm high, listed as available for ordering.
* **Land pattern:** datasheet Recommended PCB Layout, 5.2 x 2.8 mm overall with a 3.1 x 1.5 mm inner gap, so four 1.05 x 0.65 mm pads at (±2.075, ±1.075). The footprint is our own, `SW_CK_PTS810`.
* **Pins:** the datasheet joins 1-2 and 3-4. Pads "1" are pins 1 and 2, pads "2" are pins 3 and 4, as on SW3.
* **Circuit:** unchanged, contact from ESP_EN (SW1) or ESP_BOOT (SW2) to GND.

## EVQ-P2F02K reset and boot buttons (2026-11-06)

* **SW1, SW2:** C&K PTS810SJM250SMTR LFS → Panasonic EVQ-P2F02K (catalog ANCTB19E 202507, `dev/sw_lt_eng_4735s.pdf`, printed p.3). 4.7 x 3.5 mm body, 5.5 mm across the terminals, 2.5 mm high. 5.0 N, black plate, 200,000 cycles. Rated 10 µA at 2 V to 20 mA at 15 V DC resistive, bounce 10 ms max.
* **Force:** 5.0 N is about three times the PTS810's 1.6 N. It's the user's choice.
* **Rating:** pressing a button discharges C42 (1 µF) or C14 (100 nF) through the contact, which goes over 20 mA for a moment. The rating is for resistive loads. Not tested.
* **Land pattern:** the catalog's reference pattern, 6.6 mm overall with a 3.7 mm inner gap and 2.7 mm overall with a 0.7 mm gap, so four 1.0 x 1.45 mm pads at (±0.85, ±2.575). GND land 0.65 x 1.4 mm, 1.7 to 2.35 mm from centre.
* **Pins:** the catalog joins 1-3 and 2-4, so pads "1" are the left column and pads "2" the right. The GND land is pad "2" as well, which only works because pin 2 is GND on both switches. The ground terminal isn't plated, so solder won't wet it; the catalog recommends connecting the land to GND for ESD. Each land has a 0.45 mm via to In1.
* **Circuit:** unchanged, contact from ESP_EN (SW1) or ESP_BOOT (SW2) to GND.
* **Model:** `dev/EVQ-P2F02K.step` is the series file. In it the terminals are at ±0.85 mm, as the catalog draws them. Position measured from a GLB export: x 63.75-69.25, y 8.675-12.175, height 0-2.5 for SW1.
* **Datasheet link:** no Panasonic PDF URL could be confirmed, so the part's Datasheet field points at the Mouser listing.

## WS2812B-2020 status LED (2026-11-06)

* **D13:** Adafruit 1655 (5050) → Adafruit 4684, a WS2812B-2020 (WorldSemi V1.3, `dev/WS2812B-2020_V1.3_EN.pdf`). 2.2 x 2.0 x 0.84 mm. The QBLP1515AB-RGB2A was considered first and dropped: it has no driver, so it needs three control lines.
* **Supply:** VDD 3.7 to 5.3 V, on `+5V`. Note the lower 5.3 V limit. 12 mA per channel.
* **Pins:** 1 DO, 2 GND, 3 DI, 4 VDD, a different order from the 5050. KiCad's `LED:WS2812B-2020` symbol and `LED_WS2812B-2020_PLCC4_2.0x2.0mm` footprint match it.
* **Land pattern:** datasheet p.2, 0.7 x 0.7 mm pads with a 1.13 mm gap across and 0.4 mm between rows. KiCad's footprint has the same pads, turned 180° from the datasheet drawing, with pin 1 at the silk chamfer.
* **Circuit:** unchanged. U24 and the 330 Ω stay. The datasheet gives VIH 2.7 V, so the shifter may no longer be strictly needed, but its input rating (VDD - 0.3 to VDD + 0.7 V) reads oddly, so it stays.
* **Firmware:** this part needs T0H 220-380 ns and T1H, T0L and T1L 580-1000 ns. `neopixelWrite()` sends T0H and T1L of 400 ns, outside both limits, so `indicator.cpp` now sends 300/800 ns and 800/600 ns. It also needs 280 µs of low to latch, and the loop was writing every pass, so frames now go out only on a colour change. Not tested on the part.
* **Model:** seated by GLB measurement at x 67-69, y 33.9-36.1, height 0-0.86. The green bar sits beside pads 1 and 2, as the datasheet's back view shows its polarity mark.

## Rev 3: parts, protection and simplification (2026-11-06)

The PCB is rev 3 as well. Status, PCB notes and bench list are in `../HANDOFF_rev3.md`. Rules for each changed part are in `tools/datasheet_rules.py`.

**Read from the maker's datasheet:** ADP5071, AD5453, LTC2954, TPS2116, TPS62822, ISOW774x, ADS1220, AONR21307, SRP4020TA, ECS-2520MV, TPD4E05U06 / TPD1E05U06, BZT52C15, MMBZ family, TSC2046E, ACS37800, NUF6401MN.

**Not verified from a maker's datasheet:**
* BLM18PG121SN1D and EEE-FK1V101P: secondary sources only.
* BLM15EX331SN1D: named by TI's ISOW7741 datasheet, Murata's own sheet was not read.
* AD9833: the fetch failed twice, so the 100 nF on CAP/2.5V stands from memory.
* TPS62822 footprint: KiCad's stock pads are 0.8 x 0.25 mm, the datasheet shows 0.6 x 0.25 mm. Check this at layout.

**Findings that changed the design:**
* **AD5453 VREF and RFB are limited to ±12 V**, and U5 and U9 run from ±14.7 V. D16 (MMBZ9V1ALT1G, back to back) clamps VREF: 9.66 V peak in simulation with the input well above normal. RFB only exceeds ±12 V if the feedback loop is broken.
* **AD5453 gain:** U5 is 1 + 50.6k/3.3k = 16.33, and R39 (220 Ω) against the 7-11 kΩ VREF input loses about 2.4 %. Simulated 9.96 Vpp at full code, 0 V at code 0, and linear between them. The VREF tolerance means this needs a bench calibration.
* **AD5453 interface:** C1,C0 = 11 changes the data clock edge, so firmware never sends it. It powers up at zero scale.
* **Q1 gate:** a gate-drain capacitor alone (C80) would couple hot-plug edges into the gate and turn Q1 on. C84 (470 nF gate-source) was added beyond the plan to hold it off. R20 and D17 (15 V) keep the gate inside the ±25 V limit.
* **Q1 part:** AONR21307 replaces AONR21305C, which you could not buy. Same -30 V rating and same pinout. 11 mΩ max at -10 V instead of 6.5 mΩ, about 0.38 W at 5 A hot instead of about 0.25 W, and 28 W instead of 42 W at 25 °C case. Turn-on estimate with about 154 µF on +12V: about 2.8 A for about 0.7 ms, about 34 W peak, against about 70 W for 1 ms in its Fig. 10. Its datasheet names the package DFN 3x3 EP, the same as the AONR21305C, but has no outline drawing. The footprint is still the AOS DFN3x3A_8L_EP1 pattern, so check it against the part in hand or a drawing from AOS.
* **LTC2954 INT# can pulse for only 32 ms**, so firmware uses an interrupt rather than polling. C41 = 470 nF gives about 3 s forced off (ported from rev 4 on 2026-12-29; scaled from the datasheet's 1 µF = 6.4 s example, formula not re-read, not timed on a rev 6 board), and the firmware's 2.5 s limit sits under the nominal figure.
* **LTC2954-2 DFN pinout differs from TSOT-23** (VIN is pin 4, not pin 1).
* **TSC2046E PENIRQ** has an internal pull-up (nominal 50 kΩ), so GP7 needs no pull-up. It is disabled during a conversion, and the last control byte needs PD0 = 0.
* **ACS37800-015B5:** ±15 A, 1833.3 LSB/A, 6.15 LSB/mW at 5 V, voltage 110 LSB/mV. **The amplifier current range halves from ±30 A.** `AMPLIFIER_MAX_CURRENT_A` is 5 A.
* **ISOW7741:** 5 V to 5 V gives 110 mA at most, and FB1 and FB2 follow TI's EMI layout.

**J14 filter replaces R52-R57 and the two clamps:** `NUF6401MNT1G` (onsemi NUF6401/D rev 5, active) puts a 100 Ω series resistor (85-115 Ω), 17 pF (20 pF max) and an ESD clamp on each side of six channels in a 3.0 x 1.35 mm DFN12. U36 carries all six J14 signals; it replaced two NUF4001MU (U36, U37, two channels spare), so U37 is retired.
* Compared with the TPD4E05U06 it replaces: ±15 kV IEC contact instead of ±12 kV, and 5 V working voltage instead of 5.5 V, which is fine on 3.3 V signals.
* It adds 34 pF per line (40 pF max). The 110 MHz cut-off is far above the 1 MHz IMU SPI clock.
* 100 mW per resistor, 600 mW per package: logic signals only.
* The operating range is -40 to 105 °C.
* `OnSemi_DFN-12-1EP_506AD` is drawn from the case 506AD soldering footprint (0.479 x 0.265 mm pads, 0.5 mm pitch, 2.352 x 0.351 mm ground pad). Its 3D model is a plain 3.0 x 1.35 x 1.0 mm envelope. **At layout:** the 0.351 mm ground pad can't hold a 0.45 mm via, so route it out from its ends.
* EMI5204MU was also considered (7 pF, ±8 kV), but onsemi marks EMI5204MUTAG and EMI5206MUTAG discontinued as of June 2025.

**Decisions to review:**
* **R44** (100 kΩ USB VBUS bleed) was removed in addition to the plan's list. It was only needed for the old LM66100 CE pin, which the TPS2116 replaces.
* **Tach clamps (U33) sit on the GPIO side of the 4.7 kΩ resistors**, because J3-J5 have 12 V next to the tach pin. At layout, put the resistor at the connector and the clamp straight after it.
* **Back-feed:** the decoder's Y outputs drive high from power-on. U3 and U4 now share `+3V3_SG` with the AD5453. The note under "SN74LVC138A chip-select decoder" still applies, with AD5453 in place of MCP4921.
* **+3V3 now comes from a buck** (U16) rather than an LDO. FB3 isolates `+3V3_CH` from it, and the AD9833 noise needs checking on the bench.
* **The AD5453 replaces a calibrated chain with an unproven one.** The old chain's bench values do not carry over.

**J11 / J12 stay SMT:** rev 3 briefly moved them to through-hole Phoenix MSTBA headers. They are back on TE 2305908-2 / -3 (15 A) at their rev 2 positions, by your decision, so the 2026-11-04 notes above still apply: the SMT joints take the plugging force, with no pegs. One listing shows -3 as Last Time Buy, another as in production, and no TE notice was found, so confirm stock when ordering.

**Superseded:** the MCP4921, AD633, LM4040 reference, LT8582, MIE1W0505, ISO7741, LD1117, LM66100 pair, IRF4905S, SG-8002CA and CL25N8 notes above describe rev 2 and earlier.

## UCS 125-87 board: smaller buttons and bi-colour LEDs (2026-11-08)

**SW1, SW2:** Panasonic EVQ-P2F02K → EVP-AA802Q (catalog ANCTB18E, No. 1, your pick). 3.5 x 2.9 x 1.7 mm with J-bent leads, against 4.7 x 3.5 x 2.5 mm. Same 5.0 N force and 20 mA / 15 V DC rating; grey actuator; life 100,000 cycles instead of 200,000. No ground terminal.
* Land pattern: four 1.15 x 0.4 mm pads, 4.5 mm overall with a 2.2 mm gap, rows 2.5 mm overall. Pads 1-1′ (one row) and 2-2′ (the other) are common, so each row is one pin. Footprint `SW_Panasonic_EVP-AA`.
* 3D model: a plain 3.5 x 2.9 x 1.4 mm body with a 2.2 x 1.5 x 1.7 mm actuator (`EVP-AA_envelope.step`).

**Indicators:** every LED but D13 is now a Kingbright APGB0607G22R23C (datasheet rev V.3A): green and red dies in a 0.65 x 0.65 x 0.25 mm package with four 0.25 mm pads. The dies are independent: 1 green anode, 2 green cathode, 3 red cathode, 4 red anode.
* Ratings: green VF 2.85 V typ / 3.3 V max, red 1.95 V / 2.3 V max at 5 mA; 10 mA DC max per die; VR 5 V; 35 mW. MSL 3. Every die here runs at about 0.5-2 mA.
* **The green die can't run from +3V3** (VF up to 3.3 V), so every green die is fed from +5V.

| LED | Green | Red |
|---|---|---|
| D7 STATUS (was D7 standby + D8 3V3 + D9 5V) | on: 2.2k from +5V, ~1 mA | standby: 13k from VIN, shorted once +3V3 is up. Both lit = +5V up but +3V3 missing |
| D2 AMP, D3 COMP | output on: +12 V bus → green → 2.2k → +5V, ~1.9 mA | output off: +5V → 2.2k → red → bus → 4.7k pull-down, ~0.45 mA |
| D11 PG +15V, D12 PG −15V | node good: the existing BSS138W pulls GK low | node bad: a second BSS138W (Q51, Q52), gated by the first one's drain with 100k to +3V3, pulls RK low; 1.5k from +3V3 |
| D6 ALERT | unused | INA239 ALERT low, 1.5k from +3V3 (as before) |
| D10 ISO 5V | ISO_5V, 3.3k to ISO_GND (as before) | unused |

* D2/D3 dies are anti-parallel, so each one's reverse voltage is the other's VF (under 3.3 V, inside the 5 V VR).
* Off, the AMP and COMP buses still sit at about 2.1 V through the red die and the 4.7k pull-down, as with the old 1206 part.
* When the ±15 V rails are switched off, D11 and D12 show red.
* Retired: D8, D9 and their resistors. New: R401-R405, Q51, Q52 (numbered above every other range so nothing else shifts).
* Footprint `LED_Kingbright_APGB0607` (the datasheet pattern, 0.15 mm pad gaps, matching the board's 0.15 mm clearance). 3D model: a 0.65 x 0.65 x 0.25 mm envelope.
* **Sourcing:** DigiKey 22561020. JLCPCB stock not checked; it may need to be supplied for assembly.
* **Labels:** the LEDs are the only labelled parts on this board: a column on the front (STATE, PWR, +15V, −15V, AMP, COMP, ALERT) and ISO 5V beside D10 in the isolated island.

## AD9837 in place of the AD9833 (2026-11-08)

**U4:** AD9833BRMZ (MSOP-10, 3 x 4.9 mm with leads) → AD9837BCPZ-RL7 (ADI AD9837 rev A, LFCSP-WD-10 CP-10-9, 3 x 3 mm), your pick. The datasheet says it "has the same register settings as the AD9833/AD9834", and the pin numbers match: 1 COMP, 2 VDD, 3 CAP/2.5V, 4 DGND, 5 MCLK, 6 SDATA, 7 SCLK, 8 FSYNC, 9 AGND, 10 VOUT.
* **Exposed pad to ground** (Figure 4). The project symbol `AD9837BCPZ` is KiCad's AD9833 symbol with pin 11 (EP) added; it carries the locked via-in-pad that pins 4 and 9 had.
* **MCLK is 16 MHz max (B grade), against the AD9833's 25 MHz.** U3 is now ECS-2520MV-160-BN-TR: same family, footprint and pinout as the 25 MHz part, 1.6-3.6 V. The A grade is 5 MHz, so order the B grade.
* **Firmware:** MD_AD9833 assumes 25 MHz, so `initWaveform()` calls `setClk(AMPLIFIER_DDS_MCLK_HZ)` (16e6) after `begin()`. Without it the sine would come out at 60 x 16/25 = 38.4 Hz. 28-bit resolution at 16 MHz is 0.06 Hz.
* **Output:** VOUT 37 mV to 0.645 V, the same ~0.6 V p-p sine into the OPA1655 gain stage, so the 16.3 gain and the ~10 Vpp at full code stand. SNR -64 dB, THD -68 dBc at fMCLK/4096 (B grade).
* VDD 2.3-5.5 V, -40 to 125 °C. Footprint `Package_CSP:LFCSP-WD-10-1EP_3x3mm_P0.5mm_EP1.64x2.38mm` (drawn from CP-10-9) with KiCad's STEP model.
* **Sourcing:** DigiKey 2700194; JLCPCB stock not checked.

## D6 and D10 single-colour LEDs (2026-11-20)

**D6, D10:** APGB0607G22R23C (one die each unused, against the part-selection rule) → Kingbright APHHS1005, 1.0 x 0.5 x 0.5 mm. D6 (INA239 ALERT) is APHHS1005SURCK (datasheet V.18A: hyper red AlGaInP, VF 1.95 V typ / 2.5 V max at 20 mA, 30 mA max DC, VR 5 V); D10 (isolated 5 V rail) is APHHS1005LZGCK-V (V.6B: green InGaN, VF 2.65 V typ / 3.0 V max at 2 mA, 25 mA max, VR 5 V, 450 V HBM).

* Pin 1 is the cathode on both (the datasheet symbol). Circuits unchanged: D6 about 0.9 mA (+3V3, 1.5k, cathode on the open-drain ALERT), D10 about 0.7 mA (ISO_5V, 3.3k, cathode on ISO_GND).
* Footprint `LED_Kingbright_APHHS1005` from the recommended soldering pattern: two 0.7 x 0.5 mm pads, 0.2 mm gap; cathode bar on the silk. 3D model: a 1.0 x 0.5 x 0.5 mm envelope.
* Board: each LED stands vertically over the two pads the used die had, so the existing track ends land in the new pads; no track or via moved. D6 sits 0.125 mm right of its old pads to keep 0.15 mm from the INA239_ALERT via and track. Pours refilled; DRC with parity 0 / 0 / 0.

## SP3422-04UTG ESD clamps (2026-11-08)

**U33, U35:** TPD4E05U06DQAR (USON-10, 2.5 x 1.0 mm) → Littelfuse SP3422-04UTG (rev GD, DFN-5, 1.0 x 0.6 mm), your pick. U33 clamps FAN_TACH, PUMP_TACH, FLOW_TACH and NTC_ADC on the GPIO side of the 4.7 kΩ tach resistors; U35 clamps the four J10 PT1000 lines.
* **Pins:** I/O 1, 3, 4, 5 to GND 2; no supply pin, no NC pins. Land pattern: 0.34 x 0.175 mm pads, 0.35 mm pitch (the datasheet's soldering pad layout, the same as Littelfuse's DFN_04UTG_LTF). STEP model is Littelfuse's.
* **Ratings:** 5 V working voltage (the lines stay under 3.3 V), 0.2 pF, +22/-10 kV IEC contact, 2 A 8/20 µs.
* **Leakage is the one step back:** 20 nA typical, 1 µA max at 5 V, against the TPD4E05U06's 10 nA max at 2.5 V. On the RTD only the RTD-to-Rref line matters (about 1 V at 250 µA); the typical figure is about 0.01 % (0.02 K). The 1 µA bound would be 0.4 %, but it is set at 5 V, not 1 V. On NTC_ADC (10 kΩ divider) 1 µA is at most 10 mV.
* **Semtech RClamp7524T (considered):** 5 A and ±25 kV contact, and 100 nA max leakage at 5 V, in a 1.3 x 0.8 mm flow-through package. These lines only see ESD, so the extra current rating isn't needed; switch to it if the RTD leakage bound matters more than the size.
* **Sourcing:** DigiKey 7897437, LCSC C1974549.

## 74AHCT1G125GM level shifter (2026-11-08)

**U24:** SN74AHCT1G125DBVR (SOT-23-5) → Nexperia 74AHCT1G125GM,115 (rev 15.1, XSON6 SOT886, 1.0 x 1.45 mm), your pick. Same function: 3.3 V GPIO38 to 5 V for the WS2812B data line.
* **Pins differ from the SOT-23-5:** 1 OE, 2 A, 3 GND, 4 Y, 5 n.c., 6 VCC. OE and GND to ground, VCC +5V, pin 5 left open.
* **Levels:** TTL inputs, VIH 2.0 V at VCC 4.5-5.5 V, so a 3.3 V input drives it. The CMOS output swings to the 5 V rail into the WS2812B's high-impedance input (0.7 x VDD = 3.5 V).
* **Footprint:** Nexperia's SOT886 reflow footprint (package information, 1 June 2022): 0.40 x 0.30 mm lands, 0.60 mm column pitch, 0.5 mm row pitch. 3D model: KiCad's 1 x 1.45 mm USON-6 STEP (same body, 0.63 mm tall against 0.5 mm).
* **Sourcing:** DigiKey 2606148.

## 74LV1T34GX display buffer (2026-11-08)

**U31:** TI SN74LV1T34DBVR (SOT-23-5) → Nexperia 74LV1T34GXH (74LV1T34 rev 4, X2SON5 SOT1226-3, 0.8 x 0.8 mm). You asked about the 74AUP1G34GX4Z, but at VCC 3.0-3.6 V it needs VIH 2.0 V and GPIO47/48 only reach 1.8 V. The 74AXP1T34 and 74AUP1T34 need a 1.8 V supply the board doesn't have, and TI's SN74LV1T34 comes only in SOT-23-5 and SC70.
* **Same function as the TI part:** single-supply translator, VIH 1.37 V at VCC 3.0-3.3 V (-40 to 125 °C), inputs to 5.5 V, same pin numbers (1 n.c., 2 A, 3 GND, 4 Y, 5 VCC).
* **Footprint:** Nexperia's SOT1226-3 reflow footprint: 0.32 x 0.26 mm corner lands on a 0.64 x 0.5 mm grid and a 0.28 mm square GND land turned 45° in the centre; corner lands are cut 0.16 mm from it.
* **Land orientation:** the sot1226-3_fr drawing is turned 90° from the datasheet's pin configuration (Fig. 5). In Fig. 5's top view the terminals sit on the left and right body edges (1 and 2 on the left, 5 and 4 on the right), so the lands run out past those edges. The first version of this footprint had them past the top and bottom edges, about 0.07 mm off each terminal. That was caught against the package outline and the vendor model before routing, and fixed.
* **Pin 1 is grounded.** The centre GND land is boxed in by the four corner lands, so no 0.15 mm track or 0.45 mm via fits. A 0.15 mm copper bridge (a second pad 3, copper only, under the solder mask) joins it to pad 1, which is not connected inside the part. Bridge-to-pin-2/5 clearance is 0.2 mm or more.
* **3D model:** `SOT1226-3.step` (SamacSys model of the 74LV1T34GXH, your file), 0.38 mm tall, placed by its terminals with the notched pin 1 terminal on pad 1. Its top dot is at the corner opposite pin 1, which is an error in the model; the silkscreen dot marks pin 1.
* **Sourcing:** Nexperia orderable part 74LV1T34GXH; DigiKey and JLCPCB stock not checked.

## SRL05P7 USB ESD clamp (2026-11-08)

**U2:** ST USBLC6-2SC6 (SOT-23-6) → MCC SRL05P7-TP (DFN1510-6, 1.5 x 1.0 x 0.55 mm, 0.5 mm pitch), your pick for a leadless package.
* **Same pin functions** (MCC rev 3-5): 1, 3, 4, 6 data lines, 5 VBUS, 2 GND, with 1-6 and 3-4 joined inside, so the pass-through wiring stays (connector on 1/3, ESP32 on 6/4). It reuses the stock USBLC6 symbol.
* **Ratings:** 5 V working, breakdown 6.1-9.6 V, leakage 0.9 uA max at 5.25 V, clamp 12 V at 1 A and 17 V at 5 A (8/20 us), 0.6 pF typ / 1 pF max line to GND, ±15 kV contact / ±20 kV air.
* **Footprint:** MCC's suggested pads, 0.20 x 0.35 mm, rows 0.65 mm apart; pin 1 bottom left as in the datasheet's top view.
* **3D model:** a 1.5 x 1.0 x 0.55 mm STEP block (no vendor model).
* **Sourcing:** JLCPCB C3713451 (extended); DigiKey 12177202. Stock not checked.

## OPA2991 dual for U5 and U9 (2026-11-08)

**U5:** TI OPA1655DBVR (U5) and OPA188AIDBVR (U9), both SOT-23-5 → one TI OPA2991IDSGR (WSON-8 DSG, 2 x 2 mm), your call to save board space. U9 is retired; its two 100 nF decoupling caps went with it. This replaces your 2026-11-05 OPA1655 choice for the gain stage.
* **Pinout** (TI SBOS969, DSG): A 1 OUT, 2 -IN, 3 +IN; B 5 +IN, 6 -IN, 7 OUT; 4 V-, 8 V+, thermal pad 9 to V- (datasheet note). The symbol is a copy of KiCad's TLV9062xDSG, which has the same pinout.
* **U5A** is the DDS gain stage (gain 16.3, as before); **U5B** is the AD5453 output stage.
* **Ratings:** 2.7-40 V supply (here ±14.7 V), 4.5 MHz GBW, 21 V/us, 10 pA bias, 750 uV max offset, rail-to-rail in and out. Offset and bias are DC, and the output is AC-coupled (100 ohm + 10 uF), so they don't reach SIG_SINE. It is noisier than the audio-grade OPA1655; at about 10 Vpp that isn't expected to matter, but it wasn't quantified.
* **C86 (datasheet C1): 2 pF → 22 pF C0G.** With the 9k RFB and 13-28 pF on IOUT1 (plus about 10 pF op-amp input), a two-pole op-amp model in ngspice peaks 5.7-7.6 dB at 2 pF and is flat at 22 pF; 22 pF puts the feedback pole at about 800 kHz, far above 60 Hz. (The OPA188 also peaked 3.8-5.6 dB with 2 pF in the same model.) Not yet checked with TI's OPA2991 SPICE model; `sim/` still models the OPA1656 / OPA188.
* **Footprint:** generated from the datasheet's DSG land pattern (0.5 x 0.25 mm pads on 1.9 mm row centres, 0.9 x 1.6 mm pad); KiCad's stock DSG0008A footprint has 0.6 mm pads. 3D model: KiCad's WSON-8 2 x 2 mm STEP.
* **Sourcing:** stock and price not checked.

## Micro-Lock Plus J14 in place of the RJ45 (2026-11-08)

**J14:** Amphenol RJSSE-5380 SMT RJ45 → Molex Micro-Lock Plus **505448-0891** (1.25 mm, 2x4, right angle, SMT, positive lock), your call to free space on the UCS 125-87 board. It takes 10.2 x 10.2 mm of the right edge instead of 19.4 x 17.6 mm.
* **Drawing** 5054480003-SD rev C1 (`dev/5054480891_sd.pdf`; the layout was measured from Molex's 1:1 DXF): pads 0.8 x 2.0 mm at 1.25 mm, rows 7.4 mm apart (odd pins on the back row, even pins at the mating face); solder nails 1.0 x 4.85 mm, 8.15 mm apart, unconnected. Body 9.6 wide, 8.43 deep plus 0.42 mm tails, 8.95 mm high. Rated 1.5 A, 50 V, 30 mating cycles.
* **Pins** keep the RJ45 numbering (1 SCK, 2 GND, 3 MOSI, 4 +3V3, 5 CS, 6 MISO, 7 INT1, 8 INT2), so the schematic, the U36 filter and the rules carry over; the shield pin is gone. The cable no longer has twisted pairs, so keep it short.
* **Placement:** face 0.2 mm inside the right edge (mating-side pads 0.3 mm clear). The plug sticks out past the board edge, so the housing wall needs a slot for it (about 10 x 9 mm), or a gland with the plug inside.
* **Mating parts:** a 505432 series 8-circuit dual-row receptacle housing and its crimp terminals (not in the BOM).
* **3D:** plain 9.6 x 8.43 x 8.95 mm envelope; Molex's STEP isn't in the repo.
* **Sourcing:** stock and price not checked.

## IMU board (2026-11-11)

**New board:** the Adafruit LSM6DSOX breakout (product 4438) → its own 18 x 18 mm, 2-layer board in `imu/`, your call. It keeps the demo board's sensor circuit without I2C, cabled to J14 through the same Molex 505448-0891 with the same pin map (cable wired pin for pin). Checked against ST DS12814 rev 3; the rules are `RULES_IMU` in `tools/datasheet_rules.py` (25, all pass).
* **Mode 1, 4-wire SPI** (Section 3.1, Table 1): CS 12, SPC 13, SDI 14, SDO 1. SDx (2) and SCx (3) to GND ("connect to VDDIO or GND"); OCS_Aux (10) and SDO_Aux (11) unconnected ("leave pin electrically unconnected and soldered", Table 1 note 2; internal pull-ups, Table 20). VDD 8 and VDDIO 5 on +3V3, GND 6 and 7.
* **Decoupling:** 100 nF at VDD (C1) and at VDDIO (C2), the "recommended 100 nF filter capacitor" (Table 1 note 1); 10 uF (C3) at J1 for the supply that arrives over the cable.
* **INT1 at power-up:** "INT1 must be set to '0' or left unconnected during power-on" when I2C/SPI is used (Table 20, note 2). J1 adds no pull-up. On the main board INT1 runs through U36 (NUF6401) to GPIO 2 with no resistor on either side (checked in the netlist), and the firmware sets GPIO 2 to `INPUT_PULLDOWN` (`imu.cpp`). The ESP32-S3's GPIO 2 state before the firmware runs was not checked. A rule (`nores`) keeps a pull-up off pin 4.
* **CS pull-up:** 10k (R1) keeps U1 deselected while the cable is hot-plugged, as on the earlier on-board design.
* **Dropped from the demo board:** the STEMMA I2C connectors and SCL/SDA pull-ups, the BSS138 level shifters, the AP2112K LDO, the CS diode and pull-up, the SDO address jumper and pull-down, and the pin headers. None is needed with 3.3 V supply and logic from the main board.
* **Footprint:** KiCad's stock `LGA-14_3x2.5mm_P0.5mm_LayoutBorder3x4y`. Its pads (0.35 x 0.625 mm, 0.5 mm pitch) cover the 0.25 x 0.475 mm lands of Figure 28, and its pin order and pin 1 match Figure 4 (bottom view, mirrored). 3D model: the matching KiCad STEP.
* **Axes:** from Figure 4 (top view): on the board (U1 at 90°) +X points to the mounting hole, +Y to the left edge, +Z out of the top face. The front silk carries the glyph.
* **Layout:** no top-layer tracks or vias under U1, equal 0.2 mm stubs leaving each pad, top pour kept off its pads, and U1 kept clear of the screw head. **Unverified:** these follow ST's community summary of TN0018 ("How to optimize your PCB design for MEMS sensors"); TN0018 itself couldn't be downloaded.
* **Not on the board, firmware follow-up:** while CS is high the I2C block stays active and sees the shared SPI traffic on SCL/SDA. DS12814 Section 5.1.1 says to write `I2C_disable = 1` in CTRL4_C (13h). The firmware doesn't set it today (this applies to the breakout too).
* **Not checked:** no bench test; stock and price not checked; the mating cable is not in the BOM.

## Rev 4: shared-bus ACS37800, general-purpose I/O, new connectors (2026-11-12)

Branch `ucs-125-87-rev4`. Not built or bench tested.

**ACS37800 on the shared SPI bus (U41, U42):** frees GPIO 11, 12 and 13. The chip select stays on GPIO17, because all eight U32 decoder outputs are in use.
* **Datasheet (Allegro ACS37800, "Communication Interfaces"):** "The ACS37800 MISO pin continues to drive the MISO line when CS goes high", and it recommends being the only device on the bus. It says nothing about SCLK activity while CS is high. tCS 50 ns, tCHD 5 ns, 0.1-10 MHz.
* **U42** passes the isolator's MISO output (U17 pin 5) to `SPI_MISO` only while `ACS_CS` is low. It sits on the logic side because U17's output also drives all the time.
* **U41** passes `SPI_SCK` to U17 pin 3 only while `ACS_CS` is low, with 10 kΩ (R501) pulling its output high when closed: the mode-3 idle level. This was not in `TODO.md`; it is there because the datasheet doesn't promise that clocks are ignored with CS high, and the probe in `initAcs()` leaves register writes unlocked. MOSI goes straight to U17 pin 2; without clocks it does nothing.
* **Part:** TI SN74LVC1G125DRYR (SCES223, SON-6 DRY, 1.45 x 1.0 mm): 1 OE, 2 A, 3 GND, 4 Y, 5 n.c., 6 VCC; output off while OE is high; ten 5.3 ns and tdis 5 ns max at 3.3 V; 1.65-5.5 V. Footprint `Package_SON:Texas_USON-6_1x1.45mm_P0.5mm_SMD` (KiCad's DRY land pattern). The Nexperia 74LVC1G125GM named in `TODO.md` shares the pinout, but its datasheet could not be fetched, so the TI part was used.
* **R502** (10 kΩ) holds `ACS_CS` high while GPIO17 floats, so both gates start closed.
* **Not verified:** that the ACS37800 tolerates the gated clock edge timing through U17 on real hardware.

**General-purpose I/O (J16-J20):** GPIO 5, 7, 11, 12 and 13, each on a 2-pin header (pin 1 signal, pin 2 GND).
* Per pin: ESD clamp at the header, 100 Ω in series, and a 100 kΩ / 100 kΩ divider to GND whose tap feeds the LED driver. Clamps: one TPD1E05U06 per pin (U45-U49, a part already on the board), each beside its own header. A four-line SP3422 for IO5, IO7, IO11 and IO12 was tried first; on the board its pin order tied the four header nets into a knot between RN3 and the header pads.
* **ADC:** only GPIO5 and GPIO7 are ADC1. GPIO11-13 are ADC2, which the ESP32-S3 can't use while WiFi runs.
* **3.3 V only.** The 5 V clamps and 100 Ω do not make the pins 5 V tolerant.
* **The 200 kΩ to GND** holds an open pin low and loads a source: 0.1 % error for a 100 Ω source, 5 % for 10 kΩ.

**I/O LEDs (U43, U44, D81-D85):** one OPA4990 section per pin drives the green die of an APGB0607 with half the pin voltage across 3.3 kΩ, the LED inside the feedback loop: I = Vpin / 6.6 kΩ, 0.5 mA at 3.3 V.
* **Part:** TI OPA4990IRUCR (SBOS933, X2QFN-14 RUC, 2 x 2 mm), your pick in place of the out-of-stock TLV9004IRUCR. Table 5-5: IN+ 2 / 4 / 9 / 11, IN- 1 / 5 / 8 / 12, OUT 14 / 6 / 7 / 13, V+ 3, V- 10. Same pin numbers as KiCad's TLV9004xRUCR symbol and RUC0014A footprint.
* **Supply: `+5V_OR`, not +12V.** Absolute maximum ratings, note 3: "Input pins are diode-clamped to the power-supply rails", 10 mA max beyond them. `+5V_OR` is up whenever `+3V3` is, including on USB alone, so a driven pin never sits above the op amp's supply. On +12V (the first draft) a GPIO driven high on USB power would have fed the dead 12 V rail through that diode. The LEDs also work on USB this way.
* **Divider:** the op amp input is the tap, so it sits behind 100 kΩ (33 µA worst case into a clamp diode) and sees at most 1.65 V. The output then needs 1.65 V + VF (2.85 V typ, 3.3 V max): inside the 5 V supply at the typical figure, and it only flattens the top of the range at the worst-case VF or a sagging USB supply.
* **Inputs:** rail to rail, ±10 pA bias, rated for differential voltages up to the supply ("MUX-friendly"). That matters here: with the LED off the loop is open and the inputs sit apart.
* **Split over two packages:** U43 drives IO11 and IO12 (sections 3 and 4), U44 drives IO7, IO13 and IO5 (sections 1, 2 and 4). All four pins on one package did not route: the IN- pins are the four corner pins, and the front copper around U43 leaves no room for eight vias.
* **LED resistors R506-R510** (3.3 kΩ, 0402) sit on the front, one just below each LED (IO12's beside it), so an LED net needs no more than its two vias. A shared array would need all the cathode nets to meet in one place.
* **Spare sections** are followers with IN+ on the supply pin next to it: U43 sections 1 and 2 on V+ (pin 3), U44 section 3 on GND (pin 10). Electrical characteristics: common-mode range (V-) - 0.2 V to (V+) + 0.2 V, so either rail is a valid input.

**Multi-element parts:**
* **RN1-RN5:** Yageo YC124 (4 x 0402, 2.0 x 1.0 mm, 0.5 mm pitch, 1/16 W, 25 V working; datasheet V.9). RN1 4.7 kΩ: fan and pump tach pull-ups and series resistors (were R41, R42, R46, R47). RN2 10 kΩ: fan and pump PWM pull-ups and the flow pull-up (were R3, R4, R5); its fourth element is spare, both ends on +3V3_COOL. RN3 100 Ω, RN4 and RN5 100 kΩ (the divider): IO5, IO7, IO11, IO12. IO13 uses discretes (R503-R505). The arrays are 5 %, the parts they replace were 1 %; none of these values is critical.
* **Q61:** Diodes BSS138DW-7-F (ds30203, SOT-363) replaces Q26 and Q27. Top view: D2 G1 S1 over S2 G2 D1, so one FET is pins 1 S / 2 G / 6 D and the other 4 S / 5 G / 3 D. VGS(th) 0.5-1.5 V, as the BSS138.
* **Q5 / Q6 (BSS138 + BSS84) were left as they are.** The BSS8402DW's N-FET is a 2N7002 type with no RDS(on) figure at a 3.3 V gate.
* **No capacitor arrays.** No four 100 nF capacitors sit together in the reworked areas, and each new IC keeps its capacitor at its own pin.

**Headers: XKB X2510WRS (J3-J6, J13, J16-J20):** right-angle, all-SMD, 4 A. X2510WRS-04-9TSN for the fan, pump and flow sensor (pin 4 unused: there is no 3-pin part), X2510WRS-02-9TSN for the rest. This reverses the MODDIY CO975, Würth 61900311021 and Sullins SWR25X choices, at your request.
* **Drawing X-X2510WRS-02-9TSN rev A0** (covers 2, 4 and 5 poles): signal pads 1.2 x 4.0 mm; hold-down pads 1.1 x 3.4 mm, 1.73 mm outside the end pins; 13.6 mm from tail tip to pin tip; body 4.35 mm deep, (N + 1) x 2.54 mm wide, 5.51 mm high.
* **Scaled, not dimensioned:** how far the tails sit inside the signal pads (about 0.44 mm). The mating end's position is good to about ±0.3 mm for that reason.
* **Overhang:** pin tips 3.0 mm past the board edge, level with J11 and J12.
* **Plugs:** X2510H housings with X2510T terminals. The latch wall runs the full width, so PC fan plugs and the Alphacool 3-pin plug will most likely not push on; the leads are to be re-housed. Not checked against a sample.
* **Sourcing:** LCSC C908467 (2-pin), C908468 (4-pin). Not stocked by DigiKey.

**USB-C: GCT USB4205-GF-A (J1):** flag type, standing on its side, 3.71 mm wide, 12.5 mm above the board, in place of the USB4105-GF-A.
* **Drawing USB4205 rev A2:** two columns of eight pads 1.05 mm long, outer edges 2.80 mm apart; GND and VBUS pads 0.45 mm wide, CC / SBU / D pads 0.35 mm; rows at 2.6 / 1.8 / 1.05 / 0.35 mm from the centre. Four 0.60 x 1.20 mm plated shell slots, two Ø0.80 mm pegs. The footprint matches GCT's own KiCad footprint in `dev/USB4205_GF_A` for every pad position.
* **Shell slots are plated and grounded** here. GCT's KiCad footprint draws them unplated, which would leave the shell floating.
* **Board edge:** GCT draws it 2.70 mm past the front slots, which leaves the mouth 4.3 mm past the edge. Here the mouth is 3.0 mm past it, level with the other wall connectors, so the board runs 1.3 mm further under the shell. The shell's underside is about 3 mm above the board, so nothing touches.
* **3D model:** a 3.71 x 14.0 x 12.5 mm envelope. The STEP in `dev/USB4205_GF_A` is not placed.

**J7 removed.** SW3 is the only power button. U34 stays on the button line, which is now named `PWR_BTN`.

## Rev 5 schematic: 74HC154 decoder and ADT7320 ambient sensor (2026-11-14, branch `rev5-schematic`)

Schematic only. No PCB work has been done for rev 5.

* **Reversal:** U32 changes from the SN74LVC138A (8 outputs, "SN74LVC138A chip-select decoder", 2026-11-05) to a 74HC154BQ (Nexperia, DHVQFN24 SOT815-1, 16 outputs) so more SPI devices can be added. Y0-Y7 keep their devices, Y8 is the ADT7320, Y9-Y15 are spare (IDs 109-115).
* **74HC154 (Nexperia 74HC_HCT154 rev 9):** pins 1-11 Y0-Y10, 12 GND, 13-17 Y11-Y15, 18 E0, 19 E1, 20-23 A3-A0, 24 VCC. E1 is grounded and the CS_EN_N pull-up stays on E0. The exposed pad is not a supply pin: floating or VCC, so it is left floating. The datasheet tabulates VIH only at 2.0, 4.5 and 6.0 V, so the 3.3 V threshold is **not verified**; the ESP32's 2.64 V minimum high level should clear the roughly 2.3 V expected.
* **Footprint unverified:** the datasheet has no land pattern. `Nexperia_SOT815-1_DHVQFN-24-1EP_3.5x5.5mm_P0.5mm` uses the outline (pin positions, 4.1 x 2.1 mm pad) with the pad style of KiCad's SOT764-1 footprint. Check it against Nexperia's reflow drawing before layout. No 3D model yet.
* **Address bit D:** GPIO47 is 1.8 V on this module, so a 74LV1T34GX (the display buffer part) lifts it to `CS_ADDR_D`; its 100 k input pull-down keeps D at 0 while the GPIO floats at boot. The decoder stays disabled until firmware drives CS_EN_N.
* **ADT7320UCPZ (Analog Devices rev 0, CP-16-17):** 1 SCLK, 2 DOUT, 3 DIN, 4 CS, 9 INT, 10 CT, 11 GND, 12 VDD, pins 5-8 and 13-16 NC (not bonded), pad 17 floating or GND (grounded). SPI mode 3 (DIN clocked on the rising edge, DOUT changes on the falling edge, SCLK idles high); DOUT is released 10-80 ns after CS rises (t7), so it shares SPI_MISO. VDD 0.1 uF; INT and CT are open drain with 10 k pull-ups, wired to MCP23S08 GP2 and GP3. Accuracy: +/-0.20 C typ -10 to +85 C at 3.0 V.
* **ADT7320 footprint:** KiCad's stock `UQFN-16-1EP_4x4mm_P0.65mm_EP2.6x2.6mm` matches the body, pitch and pad size of CP-16-17; ADI's own land pattern was not compared.
* **Placement (for layout):** board edge, far from the compressor drive, amplifier, regulators and the INA239 shunt; consider a slot around it.
* **Now unused:** the SN74LVC138A symbol and BOM entry, and the older decoder scripts that name it, are dead for rev 5. Left in place until you confirm.
* **Not verified:** ERC (0 violations), 408 datasheet rules and the GPIO map pass; clean selects at boot and ADT7320 readings are untested (no hardware).

## Rev 5 schematic: off-board Waveshare display on CAN (2026-11-15, branch `rev5-schematic`)

Schematic only. Firmware and PCB are unchanged.

* **Reversal:** the on-board display is gone. The Phoenix 2.4" ST7789V display (J15 FH12-14S, "Rev 2: ... display", 2026-11-02), its TSC2046, the BSS138 backlight switch and the GPIO48 D/C buffer ("74LV1T34GX display buffer", 2026-11-08) are removed. A Riverdi RVT70HSBNWC00-B (BT817Q) on the shared SPI bus was drawn first on 2026-11-15 and dropped the same day: it kept the UI in the controller firmware and hung a 150 mm FFC on the SPI bus, and it could not turn the controller on.
* **Waveshare ESP32-S3-Touch-LCD-4.3B (product page, wiki and schematic PDF, read 2026-11-15):** its own ESP32-S3-WROOM-1-N16R8, 4.3" 800 x 480 IPS, 550 cd/m2, capacitive touch. Supply 7-36 V on a terminal (or USB-C), "5V 450mA". CAN on GPIO15 (TX) / GPIO16 (RX) through a TJA1051T/3, not isolated, with a switchable 120 R. RS485 on GPIO43 / GPIO44 (SP3485, automatic direction). DO0 / DO1 come from the CH422G expander (OD0 / OD1) through a PC817 into an NPN transistor: open collector to the board's own ground, 100 nF from the output to GND, rated 5-36 V and 450 mA. So they are not isolated from the display's ground, and they can pull a low-voltage line such as the LTC2954 PB pin (about 1.9 V) to ground.
* **Link: CAN.** Either side can send at any time, with CRC and retransmission, and both ESP32-S3s have the controller on chip. RS485 (half duplex, own framing), I2C (shared with the display's touch and RTC, and the controller has none) and USB (the controller's console) were rejected.
* **TCAN3414DRBR (TI SLLSFS8A, DRB):** 1 TXD (pull-up inside), 2 GND, 3 VCC 3.0-3.6 V, 4 RXD, 5 SHDN (high = shutdown, pull-down inside), 6 CANL, 7 CANH, 8 STB (high = standby, pull-up inside), pad to GND. STB and SHDN are tied to GND (normal mode whenever +3V3 is up). 100 nF at VCC (datasheet 8.4). TXD dominant time-out 1.2 ms minimum, bus fault protection +-58 V, IEC ESD +-10 kV on the bus pins, bus pins high impedance when unpowered. A 10 k pull-up holds `CAN_TX` recessive while GPIO17 floats. 120 R (1206) terminates the bus at this board; the display's own 120 R switch must be on. The stock `VSON-8-1EP_3x3mm_P0.65mm_EP1.65x2.4mm` footprint matches the DRB0008B outline numbers (0.65 mm pitch, 1.65 x 2.4 mm pad); TI's land pattern was not compared pad by pad.
* **Pins:** `CAN_TX` GPIO17, `CAN_RX` GPIO12. GPIO17 was the ACS37800 chip select, which moves to decoder output Y5 (free since the TSC2046 went). GPIO12 was the IO12 general-purpose header: J19, its clamp U49, LED D84 and R509 are removed, and IO13 takes over the fourth elements of RN3-RN5, so its discrete R503-R505 go too. GPIO46, GPIO48, decoder Y4 and expander GP4 / GP7 are now spare.
* **Reversal: ACS37800 chip select on the decoder.** Rev 4 kept it on GPIO17 ("Rev 4: shared-bus ACS37800", 2026-11-12) because the 8-output decoder was full. The two bus gates still take their /OE from `ACS_CS`. The decoder drives the line push-pull and holds it high while disabled, so the 10 k pull-up R502 is removed. The decoder can select only one device at a time, which the ACS37800 never needed otherwise. Not bench tested; the rev 4 shared-bus ACS37800 has not been tested either.
* **Power and reset from the display (J21, drawn on the Power Button sheet):** DO0 across the power button line (`PWR_BTN`) and DO1 across `ESP_EN`, each through 100 R with a TPD1E05U06 clamp on the cable side. A tap is a button press (on, or a clean shutdown request through INT#); holding it 6.4 s cuts power even if the firmware has hung. With 100 R against the 10 k EN pull-up, EN reaches about 0.03 V.
* **Display supply (J15):** `VIN`, ahead of the power switch Q1, so the display runs while the controller is off (about 0.2 A at 12 V; not measured by the INA239). J15 pins 1 and 2 match the fan headers (GND, 12 V).
* **Not verified / open:**
  * The state of the display's DO0 / DO1 while its ESP32 boots or resets (CH422G default output state). If an output is on at power-up it presses the power button or holds the controller in reset. Check on the bench before wiring J21.
  * The display feed has no fuse of its own: a shorted cable is cleared only by F1 (5 A, soldered). A small fuse or PTC on J15 pin 2 is worth adding.
  * No common-mode choke or TVS on the CAN pair beyond the transceiver's own protection.
  * J15 and J21 are the same 4-pin header as the fan, pump and flow headers, and as each other. Keying or different pin counts would stop a wrong plug.
  * Terminal order, from Waveshare's "What's On Board" back-view picture (read 2026-11-15): with the board landscape and seen from the back, the strip runs along the bottom edge, left to right VIN, GND, VOUT, GND, SDA, SCL, L, H (CAN), B, A (RS485), DO0, DO1, DI COM, GND, DI0, DI1. The Display sheet draws this view with the strip as an off-board symbol (DS1, not in the BOM, netlist or board) carrying the cable nets: 1 VIN, 2 GND, 7 CAN_L, 8 CAN_H, 11 DO0 = DISP_PWR_BTN, 12 DO1 = DISP_RESET, 14 GND. The other parts in the drawing are placed by eye, and the DO transistor part number was not read; wire by the terminal labels.
* **Firmware not updated:** `pin_config.h` still describes rev 4 (`ACS37800_CS 17`, `AUX_IO12_PIN`, the ST7789V / TSC2046 display pins, `EXPANDER_PIN_DISP_BL`, `EXPANDER_PIN_TOUCH_IRQ`). `TOUCH_CS_PIN` is decoder ID 5, the output the ACS37800 now uses, so the old display module has to go before this firmware runs on a rev 5 board. `tools/verify_netlist.py` checks the schematic against its own table, which has the rev 5 pins.
* **Now unused, left in place until you confirm:** the firmware display module (`src/modules/display.cpp`, `include/modules/display.h`), the Adafruit ST7789 library dependency, and the older PCB scripts that name the 14-pin FPC or the TSC2046.
* **Checks:** ERC 0 violations, 397 of 397 datasheet rules, GPIO map and symbol checks pass. Nothing is tested on hardware.

## Rev 5 schematic: universal I/O, expansion and part replacements (2026-11-15, branch `rev5-schematic`)

Schematic only. No board yet; nothing is bench tested. The rev 5 board goes back to the 120 x 100 mm UCS 145-125 outline.

* **Reversal: the four 3.3 V general-purpose headers (J16-J18, J20, "Rev 4: ... general-purpose I/O") are replaced** by eight software-configured channels, each on a 3-pin header (1 sensor supply, 2 signal, 3 GND; see "Surface-mount ports" below for the connector). The OPA4990 LED drivers, RN3-RN5 and the header clamps are removed. J8 (amplifier REM, hardware ±15 V interlock) and J13 (compressor relay) stay as they are.
* **Output (changed twice on 2026-11-16: the OPA593 had no stock anywhere, and an OPA4990 quad gave only about 20 mA):** DAC60508Z (TI SLASEL1D; 12-bit, 8 channels, zero scale at reset, SDO released with CS high) -> one section of a TSB582 dual (ST DS13378 rev 2, DFN8 3 x 3 mm; four packages for eight channels) at gain 1 + 191 k / 49.9 k = 4.83 from `+12V` -> one section of a TMUX7412F (two packages) -> the pin. On 3.3 V the DAC reference needs the divider on and gain 2 (0-2.5 V); until firmware writes that, the reference alarm holds all outputs at 0 V. Feedback is taken ahead of the switch, so the amplifier stays in regulation while the switch is open. `OUT_EN` (100 k pull-down) closes the switch. TSB582: 4-36 V (42 V max), inputs from the negative rail to VCC - 1.5 V, 150 mA minimum output with current limit and thermal shutdown, 3 MHz, at least 22 nF at the supply pin; exposed pad to GND. **Up to 100 mA per output, set by the switch rating.** At 100 mA the pin is about 10.6-10.9 V from a 12.3 V rail (0.55 V typical in the amplifier, read off a typical curve; about 1 V in the 8-11 ohm switch): enough for most 12 V relay coils, not for 150 mA ones. There is no per-channel fault flag: each switch's FF (pin forced past the rails) goes to one expander input per four channels (`IO_OUT_FLT_A_N` on channel 1's bit 5, `IO_OUT_FLT_B_N` on channel 5's), and firmware compares the ADC reading of each pin with its set level.
* **Input:** pin -> 100 k -> ADS124S08 input (TI SBAS660C; PGA bypassed, since a ground-referenced input is outside the PGA range on one supply; internal 2.5 V reference). A 20 k leg to ground through a TMUX1111 gives 0-15 V; opening it (DIRECT) gives 0-2.5 V. The switch never sees the pin voltage. With the driver off the pin sees only switch leakage and, in the 0-15 V range, the 120 k divider.
* **Channel 1 DIRECT pin:** moved from expander 0 GPA1 to expander 1 GPB5 (a spare) so the board could be routed on 4 layers; GPA1 is now spare. Firmware: `IO_EXPANDER1_PIN_CH1_DIRECT` in `pin_config.h`.
* **4-20 mA and contacts:** 120 R (2512, 2 W, so 12 V on the pin does not damage it) to ground through a CSD17381F4; 10 k to +3V3 through a TMUX7412F (blocks in both directions, so a pin above 3.3 V is not loaded).
* **Sensor supply:** TPS26625 (TI SLVSDT4F) per channel from 5 V or 12 V, chosen by which of two 0603 jumpers is fitted (5 V fitted, 12 V land empty: fitting both shorts the rails). ILIM 53.6 k = 124 mA, SHDN held low by 22 k, UVLO to IN through 1 M, OVP to RTN.
* **Mode bits:** four MCP23S17 (addresses 0-3, A2 low on all for the HAEN errata), one port per channel; RESET on `ESP_EN`. Every control line has a pull resistor to its off level, so a channel is high impedance with its supply off until firmware configures it.
* **Fast channels 1-4:** GPIO5 / 7 / 11 / 13 select between the DAC level and ground at the driver input (SN74LVC1G3157), and read the pin back through 1 M, a clamp diode to +3V3 and an SN74LVC1G125.
* **Protection:** a TVS1800 (18 V standoff, 24.7 V clamp) on the signal and supply pin of every connector. Everything behind it is rated above the clamp. The output switch opens when the pin passes a rail, powered or not, so 12 V applied from outside no longer back-feeds `+12V`.
* **RS-485:** SC16IS750 (NXP rev 7.1; SPI mode 0 only, 4 MHz max) + THVD2410. RTS is high after reset, so a FET inverts it onto DE: receive until the UART sends. CTS grounded (not a datasheet instruction). No bias resistors or clamp: the THVD2410 has a fail-safe receiver, +-70 V bus fault tolerance and +-12 kV IEC ESD. Clock: a second ECS-2520MV-160-BN-TR (16 MHz, the signal generator's part, at your request on 2026-11-16). Divisor = 16 MHz / (16 x baud): 9600, 19200 and 38400 baud are 0.16 % off; 57600 (2.1 %) and 115200 (3.5 %) are outside what a UART tolerates.
* **SPI expansion header:** 100 R in series with SCK, MOSI and the two chip selects; MISO returns through two buffers, each open only while its chip select is low.
* **Display connector:** J15 and J21 merged into one 6-pin connector (see "Surface-mount ports" below); resettable fuse F2 (MF-MSMF050/24X) in the feed and an ESD2CAN24 clamp. No common-mode choke (short cable inside the system).
* **Reversal: 12 V input sized for 10 A (2026-11-16).** Fans and pump can draw 1.3-4.2 A, and with the display (0.2 A), the 5 V buck (about 0.3 A), the relay (0.13 A) and the universal I/O (up to about 1.2 A) the worst case is 6-7 A, over the 5 A the jack and fuse allowed.
  * J2: the 5.5 x 2.1 mm barrel jack (5.5 A) is replaced by a Molex Mini-Fit Jr 2 x 2 right-angle header pinned as the ATX 12 V (CPU) connector: circuits 1 and 2 ground, 3 and 4 +12 V (9 A per circuit). Pad numbering from the KiCad footprint, which cites Molex drawing 039300020; the ATX pin assignment from a motherboard manual, not the ATX specification itself. **Check the cable's polarity with a meter before first use:** a reversed plug makes the TVS conduct and blows F1.
  * F1: 0453010.MR (10 A), same series and land as the 5 A part.
  * INA239 shunt: 4-terminal Vishay WSK2512R0100FEA, 10 mOhm, 1 W (was 15 mOhm): 0.56 W at 7.5 A and 1 W at the 10 A fuse rating. Sense pads are nets of their own and VBUS sits on `+12V`. Full scale is now 16.4 A; firmware has to use 10 mOhm.
  * Q1 (AONR21307, 11 mOhm max): about 0.6 W at 7.5 A cold and more when hot, in a 3 x 3 mm package. Needs generous copper; check on the bench.
  * Layout: the 12 V path (J2, F1, Q1, shunt, fan and pump headers) needs pours sized for 10 A, not the 0.8 mm class width used so far.
  * Fans and pump stay on the switched `+12V` rail, so they stop with the controller. A separate unswitched branch would leave them at full speed when the controller is off (their PWM lines float high).
* **Reversal: ISOW7741 -> ISOW7841AQDWERQ1** (TI SLLSFG1B; no ISOW7741 variant was in stock). One supply pin sets the logic thresholds (VIH = 0.7 x VCC), so it runs from 3.3 V (`+3V3_ISO`, JP3), which limits the isolated 5 V to 40 mA (derated 2 mA/°C above 80 °C). Load: ACS37800 15 mA max plus about 1 mA of LED. FB1, FB2 and the EN/FLT pull-up are gone (ISOW774x-specific).
* **Auto power-on (optional, jumper not fitted):** 2.2 uF on `PWR_BTN` with a discharge diode to VIN. Not verified that the LTC2954 treats PB low from power-up as a turn-on.
* **Reversal: LT3097 -> LT3045 (+15 V) + LT3094 (-15 V)** (2026-11-16; ADI LT3045 rev D and the LT3094 datasheet, read from the PDFs in `dev/`). They are the LT3097's two halves, so every external part and value carries over: 147 k SET (100 uA), 432 k / 10 k PGFB (+-300 mV threshold, 13.3 V), ILIM to GND, EN/UV to IN, 2 x 22 uF outputs (10 uF minimum). LT3045HMSE: 12-lead MSOP (the package Mouser had in stock; Digi-Key stocks the DFN only as LT3045EDD-1, a different part with its own datasheet that was not read; 1-3 IN, 4 EN/UV, 5 PG, 6 ILIM, 7 PGFB, 8 SET, 9 GND, 10 OUTS, 11-12 OUT, pad GND), 20 V max input, 0-15 V output. LT3094HDD: 12-lead 3 x 3 mm DFN (1-2 IN, 3 EN/UV, 4 PG, 5 PGFB, 6 ILIM, 7 VIOC floating, 8 SET, 9 GND, 10 OUTS, 11-12 OUT). **Its exposed pad is IN (-16.5 V), not ground.** Footprints match the LTC drawings 05-08-1666 and 05-08-1725. The -15 V power-good guard stays: an unpowered LT3094 cannot pull PG low.
* **Precision sensor ports (2026-11-16):** two 4-pin connectors (1 excitation, 2 IN+, 3 IN-, 4 GND) on the ADS124S08's spare inputs (port A AIN8 / AIN9, port B AIN10 / AIN11), each input through 2.2 k and 10 nF with 100 nF across the pair and a TVS1800 at the connector. For bridges (load cells), RTDs, thermocouples and millivolt sensors: gain, the 10 uA-2 mA current sources, the thermocouple bias and burn-out detection are ADC registers. One TPS26625 switches 5 V excitation to both ports (`PREC_EXC_EN` on I/O expander 3 port A bit 7, fault flag on port B bit 7); the excitation and its ground return through 1 k to REFP0 / REFN0, so a bridge is read ratiometrically.
  * **The ADC analog supply moved from 3.3 V to 5 V** (`+5V_IO` from `+5V` through FB4 and JP6; AVDD 2.7-5.25 V allowed, DVDD and IOVDD stay 3.3 V) so a bridge gets 5 V excitation within the reference range. The two TMUX1111 moved with it (VIH 1.49 V at 5 V, so the 3.3 V selects still work). The ADC is unpowered on USB alone.
  * Inputs must stay within 0-5 V. 12 V on a pin puts 3 mA into the ADC clamp (10 mA allowed): no damage, but every ADC reading is disturbed while it lasts.
  * RTDs are not ratiometric here: REFP0 / REFN0 are on the excitation, not across a reference resistor, so an RTD reading depends on the current source accuracy and needs calibrating.
* **Not verified:**
  * Digi-Key stock for every new part (bot check). Mouser on 2026-11-15: TMUX7412F 32 (4 needed; 0 at Digi-Key), TVS1800 50 (21 needed; Digi-Key has over 1,000, checked by the user on 2026-11-16); the rest in stock.
  * TSB582: its datasheet was read from a third-party copy of ST DS13378 rev 2 (st.com refused the fetch). The low level at light load has no table value (bench check that a low reads under about 50 mV). Stability with the 191 k / 2 pF feedback, the switch resistance and a cable on the pin is not characterised (the datasheet shows about 30 degrees of margin at 500 pF at unity gain): simulate before layout. A shorted output dissipates about 2.5 W and relies on thermal shutdown.
  * Land patterns taken from KiCad's library by package name, not re-read against the maker's drawing: MCP23S17 QFN-28.
  * The 2 W 120 R (Bourns CRM2512) was not checked at a distributor. 
  * Test points for the new ICs are not drawn yet.
* **Part count:** 615 parts, about twice rev 4. Superseded: see "Rev 5: I/O cut to four channels" below (490 parts; 4 layers only).
* **Surface-mount ports (2026-11-16, your decision: as many surface-mount parts as possible, ports included, stacked front and back as on rev 4).** This replaces the through-hole Phoenix PTSM 2.5 mm terminals (your earlier pick over the 3.5 mm ones) and the 6-way 3.5 mm display terminal. The through-hole version is kept on the local branch `backup/rev5-tht-terminals`.
  * J34-J41 (I/O) and J32 (RS-485): XKB X2510WRS-03-9TSN. J30 / J31 (precision ports): X2510WRS-04-9TSN, the fan and pump part. J15 (display): X2510WRS-06-9TSN. J33: surface-mount 2 x 5 pin header (KiCad `PinHeader_2x05_P2.54mm_Vertical_SMD`).
  * Cost: cables now need crimped X2510H housings instead of taking bare wire. I/O and RS-485 share the 3-pin housing, and the precision ports share the 4-pin housing with fan, pump and flow, so a cable can go in the wrong port; a sensor plugged into the fan or pump header sees 12 V on pin 2.
  * **Not verified:** the -03 and -06 parts are in XKB's X2510 series list, but no distributor listing or stock was found (only -02, -04 and -05 at LCSC). Their footprints follow the 2 / 4 / 5-pole drawing's rule and were not checked against a drawing of their own. Fallback: -04 for the I/O ports and -04 plus -02 for the display.
  * **Still through-hole:** J2 (Mini-Fit Jr 2 x 2; no surface-mount right-angle version was found, the "reflow capable" 46991 parts still have through pins), J12 (TE 643228-1, your part) and the shell stakes of J1.
* **Now unused, left in place until you confirm:** `ISOW7741DFMR` symbol and `ti_dfm0020a` footprint, the `LT3097ADJC` symbol with its `DFN-22` footprint and 3D envelope, the `OPA593DNT` and `OPA4990IRUC` symbols and the OPA4990 BOM entry, the Tensility 54-00164 jack footprint and `POWER_JACK` constant, the BLM15EX331SN1D and WSL2512 BOM entries, the `('X2510WRS-04', ...)` 4-pin header footprint if no other sheet uses it.
* **Checks:** ERC 0 violations, 634 of 634 datasheet rules, GPIO map and symbol checks pass, firmware builds.

## Rev 5: I/O cut to four channels, pressure ports added (2026-11-16, branch `rev5-schematic`)

Schematic only. Your decision, after Freerouting could not close the 615-part board on 4 layers (6 layers ruled out on cost): plan the ports for known sensors instead of eight universal channels.

* **Reversal: eight universal channels -> four** (J36-J39). The cell is unchanged, so each of the four is still an analog input (0-15 V, 0-2.5 V, 4-20 mA, contact) or a 0-12 V output set in software (3.3 V, 5 V, 12 V or anything between, up to 100 mA). Channels 1 and 2 keep the PWM gate and pulse buffer on GPIO5 / 7. **Cost:** four fewer ports; channels 3 and 4 lose PWM and pulse input; GPIO11 and GPIO13 are now spare (not connected).
* **Removed:** two TSB582, one output TMUX7412F, one pull-up TMUX7412F, one TMUX1111, two MCP23S17, four TPS26625 and the four channel cells. One of each remains (two TSB582, two MCP23S17). DAC60508 outputs 4-7 and ADS124S08 AIN6 / AIN7 are left open (ADS124S08 section 10.1.5 allows open analog inputs; the DAC outputs are amplifier outputs with nothing to load them, not a datasheet instruction).
* **Expander map:** expander 0 = channels 1 / 2, expander 1 = channels 3 / 4. Bit 7 of channels 3 and 4 carries `RS485_IRQ_N` and `EXP_INT_N`; bit 5 of channel 2 is `PREC_EXC_EN` and of channel 3 `PREC_EXC_FLT_N` (bit 5 of channel 1 stays the output switch fault). `pin_config.h` updated.
* **Pressure ports J32 / J33 (new):** for the two 3-wire 0.5-4.5 V transmitters on 5 V (100 psi ahead of the nitrogen membrane, 30 psi in the dewar). Pin 1 is the switched 5 V excitation shared with the precision ports (TPS26625, 124 mA limit), 2 signal, 3 GND. Signal -> 2.2 k -> ADC AIN4 / AIN5 with 10 nF and 100 k to ground, TVS1800 at the connector. Read against REFP0 / REFN0 (the same excitation) with the PGA bypassed, so the reading is ratiometric. An unplugged port reads 0 V, below the 0.5 V of a working sensor.
* **Planned use of the precision ports:** J30 load cell (dewar weight), J31 O2 cell (OOM202). 
* **Not verified:**
  * The pressure transmitters have no datasheet, only the listing text you sent (output, wiring colours, 2 % accuracy). Supply current and output drive are unknown; the 100 k pull-down and 2.2 k series are light loads for a typical amplified sensor.
  * OOM202: output 13-16 mV in air and a 3-pin Molex plug come from a reseller page, not the Honeywell datasheet; its load resistor requirement was not found. Check before wiring it to J31.
  * The ADC's absolute input range with the PGA bypassed at 4.5 V on a 5 V AVDD was taken from the earlier reading of SBAS660C (AVSS - 0.05 V to AVDD + 0.05 V), not re-read today.
* **Checks:** ERC 0 violations, 599 of 599 datasheet rules, GPIO map and symbol checks pass. 490 parts, 370 nets. Firmware does not use the changed defines.
* **Reversal: no X2510WRS-03 or -06 (2026-11-16, your finding: XKB does not make them).** The 3-wire ports use the 4-pin X2510WRS-04 with pin 4 not connected: J32 / J33 pressure, J34 RS-485, J36-J39 I/O. The display cable ends in two headers: J15 (4-pin: 1 CAN_H, 2 CAN_L, 3 power button, 4 reset) and J21 (2-pin X2510WRS-02: 1 GND, 2 fused 12 V), back to back on the bottom edge. Every wafer on the board is now a -02 or -04, both listed at LCSC (C908467, C908468). **Cost:** eleven ports share the 4-pin housing with the fan and pump headers (12 V on their pin 2), and J21 shares the 2-pin housing with J6 and J13, so cables need labelling. 606 of 606 rules, 491 parts.

## Rev 5 board: routed on 4 layers with a 0.1 mm clearance exception (2026-11-17, branch `rev5-schematic`)

* **Board:** UCS 145-125 outline (120 x 100 mm), 4 layers (F.Cu signal, In1 GND plane with no tracks, In2 signal and +3V3 pour, B.Cu signal), 491 parts on both sides. 6 layers were ruled out on cost.
* **Clearance:** 0.15 mm board-wide. The last nets would not route at 0.15 mm, so the owner approved 0.1 mm for them on 2026-11-16. The nets are listed in the `tight_*` rules in `cryocooler.kicad_dru`, and `min_clearance` in `cryocooler.kicad_pro` is 0.1 mm so those rules can apply. `tight_12v_links` covers `+12V` only beside C416, R624 and the `IO3_DRV` pad.
* **How much uses it:** 214 track-segment pairs between 0.10 and 0.15 mm, none below 0.10 mm and none at a via (counted with `kicad-cli pcb drc --all-track-errors` and the `tight_*` rules removed; `backup_rev5_routing_wip/tight_list.py`). All but two places are universal I/O control lines against each other or a pad. The two others: the U22 SET track 0.10 mm from U22 pin 7 (unconnected), and SPI_MOSI 0.12 mm from the SPI_MISO pad of U14.
* **Fab limits (jlcpcb.com/capabilities/pcb-capabilities, read 2026-11-16):** 4-layer minimum track spacing 0.09 mm and pad to track 0.1 mm, so 0.1 mm is inside the limit with little margin. The same page's 0.2 mm row is titled "Via hole to Track" (re-read 2026-11-17; the page does not define the reference further). Read as hole edge to track, the board meets it: `min_hole_clearance` is 0.2 mm and DRC passes. The `via_in_pad_clearance` rule carried over from rev 4 still lets a 0.2 mm-hole via's pad sit 0.1 mm from other copper, so if JLCPCB means the pad edge, their DFM check will flag it, as it would have on rev 4.
* **+12V feeds:** the 10 A path (J2, F1, Q1, R78, J3 / J4) is locked wide copper. Narrowest track feeding each other load: U15 (5 V buck), U23 and U102 0.3 mm; JP13 0.25 mm; JP15 / JP17 / JP19 0.2 mm; U103, U104 and U106 0.15 mm (`backup_rev5_routing_wip/bottleneck.py`). **Not checked:** the TMUX7412F supply current against its datasheet.
* **Sections:** 27 parts sit outside their floorplan rectangle (most by 1-3 mm; the fan / pump level-shift parts Q7, Q8, R15, R16, R30, R31 and R51 are beside the ESP32). They were left in place, since moving routed parts would reopen the routing.
* **Labels:** 0.8 mm silk references on 375 parts. 116 parts have no label, by the owner's decision of 2026-11-17: no free spot is nearer to them than to a neighbour.
* **Connector pin names:** printed beside the pads of J2, J11, J12, J15, J21 and J35 (22 names; J35 pad 9, a second GND, is left out for R514). The other connectors have parts directly behind their pads, so only the function name is printed; their pin order is on the fab-render callouts.

## Rev 6: UCS 237-195 board, JST PH headers, AUX header (2026-11-18, branch `rev6-schematic`)

* **Housing and outline:** Phoenix UCS 237-195 (PCB drawing 2203457, 212 x 170 mm at most). The board is 212 x 84 mm: the full width along one long wall, cut back in depth for board price (your decision). Bottom corners on the housing mounts, top corners on glue domes. The glue-dome screw size against the 3.2 mm holes is not checked.
* **Connectors (your decisions):** every wall connector on the front, none back to back; connector wall at the bottom; 12 V in, cryocooler and amp out on the left wall, power button and the signal ports on the right. J12 keeps its ground pin at the top, away from its isolated pins, so the left wall reads J12, J11, J2 from the top and the isolated island sits beside J12 and J11. J14 stays a Micro-Lock Plus and J2 the 2 x 2 Mini-Fit Jr (the 2-pin 39-30-0020 was considered: 13 A only with HCS terminals and 16 AWG).
* **In-board top-entry JST PH headers** (B*B-PH-SM4-TB, JST ePH.pdf: 2 A, 100 V, 6.6 mm tall, 8.6 mm mated): J15 display (6-pin; J21 is gone), J34 RS-485, J35 SPI expansion (10-pin, same pin numbers as the 2 x 5 header), J40 AUX. They sit on the front: the housing has 10 mm under the board. Land patterns are KiCad's stock footprints; 3D models are envelopes.
* **J40 AUX (new):** GPIO11 (module pin 19) and GPIO13 (pin 21), each through 100 R with a TPD1E05U06 clamp and an unfitted 4.7 k pull-up, plus +5V, +3V3 and GND. ESP32-S3 datasheet: GPIO11 is TOUCH11 / ADC2_CH0, GPIO13 is TOUCH13 / ADC2_CH2, and ADC2 cannot be used with WiFi on. JTAG stays on the USB pins (GPIO19 / 20); GPIO39-42 carry the IMU interrupt and the SPI bus.
* **LT3045EDD** (10-lead 3 x 3 mm DFN, exposed pad 11 GND) replaces the LT3045HMSE. Same datasheet (rev D): 1-2 IN, 3 EN/UV, 4 PG, 5 ILIM, 6 PGFB, 7 SET, 8 GND, 9 OUTS, 10 OUT; land pattern LTC 05-08-1699, KiCad `DFN-10-1EP_3x3mm_P0.5mm_EP1.65x2.38mm`. E grade, 125 C junction.
* **Stock (2026-11-18):** LT3045EDD and LT3094HDD in stock (you confirmed); ISOW7841AQDWERQ1 41 at Mouser, none at Digi-Key.
* **Rules:** signal classes 0.15 mm track, 0.15 mm clearance, 0.45 / 0.2 mm vias; rev 5's four `tight_*` rules are gone and nothing on the board is under 0.15 mm apart from vias beside surface-mount pads (0.1 mm, `via_in_pad_clearance`, now against pads only). `Power12V` is 0.5 mm for the router (was 0.8; you were told, not yet confirmed); the locked 10 A input copper and the fan / pump feed are as on rev 5. New `iso_barrier` rule: 1.5 mm between the isolated nets and everything else, the keep-out width, **not a certified creepage figure**.
* **Routing:** Freerouting round 1 left 96 open (rev 5: 128), then `gridroute.py`, `plane_ties.py` and a rip-up loop, then hand work at the chip-select decoder U32. DRC with schematic parity: **0 errors, 0 unconnected, 0 parity**, 12 warnings (6 `silk_edge_clearance` at J2 and J11, 4 `silk_over_copper` at U32, 2 `lib_footprint_mismatch` at U1 and U18). 1,442 vias, 7,212 track segments.
* **Deviations to know about:**
  * **A 2 mm track on In1** (the GND plane) for `IMU_CS` at (119.8, 27.5-29.55). All three signal layers are fenced by chip-select lines there. It leaves a 2 mm slot in the plane under slow chip-select nets.
  * **U51 and C13 moved 3.6 mm right** after placement was approved: U51 sat on the front over U32's pads on the back, which left no room for a via.
  * A via in U36 pad 4 (`IMU_CS`), with the In2 `Net-(J14-Pin_3)` track jogged round it, and a ground via in U32 pad 19.
* **Not done:** 73 parts have no label and 9 connectors no pin names (J3, J5, J9, J35, J36-J39, J40); ten parts sit outside their section (C33 C34 D13 D15 Q22 R13 R52 R83 R84 R88); no vendor STEP for the PH headers; JLCPCB stock for the 5-pin and 10-pin headers and a price for this outline; what goes in the housing lid window and which side walls are used; a standards-based spacing for the 120 VAC nets; the board ID stamp.


## Rev 6.1: Qwiic / STEMMA QT and CAN pass-through headers (2026-11-22, branch `rev6.1-schematic`)

* **Why:** an I2C port for later add-ons and a way to carry the CAN bus past the display. Both added to the routed rev 6 board without a re-route (`tools/rev61_headers_board.py`, hand-drawn tracks).
* **J41 Qwiic / STEMMA QT** (JST BM04B-SRSS-TB, SH 1.0 mm, top entry; JST eSH.pdf: 1 A, 50 V). Pinout 1 GND, 2 V+, 3 SDA, 4 SCL from SparkFun's Qwiic page and Adafruit's STEMMA QT technical specs (Adafruit follows the Qwiic order), so one header takes both. V+ is +3V3 (both specs allow 3-5 V). SDA = GPIO11, SCL = GPIO13, the ESP32-S3's own I2C on the same lines as J40, sharing the 100 R, the TPD1E05U06 clamps and the unfitted 4.7 k pull-ups R693 / R695: fit those for I2C unless the module carries its own.
* **J42 CAN out** (JST B3B-PH-SM4-TB): 1 CAN_L, 2 CAN_H, 3 GND, in parallel with J15 on the bus side of the D101 clamp. On the board CAN_L joins R516 pin 2 and CAN_H joins J15 pin 3.
* **JP20** (0603 0 R link, fitted) in series with the 120 R terminator R516: the board stays a bus end by default; remove JP20 when the bus runs on through J42.
* **Board changes:** J41 sits right of J40 (the space left of it belongs to the cooling section), J42 top left of the Display section, JP20 beside R516. The only copper removed is the short R516-to-CAN_H track on the front and seven GND stitching vias under J42 and JP20; J41's +3V3 reaches R695's pad through a via, as the +3V3 plane stops short of it. J15's pin names moved below its pins (J42 covers the space above), with `J15 DISPLAY` beside them; the Display title and R515's label moved clear of J42. J41 and J42 have no pin names on the board yet. J41 and J42 use JST's own STEP models (the user's BM04B-SRSS-TB.STEP and B3B-PH-SM4-TB.STEP), both Y-up and turned -90 about x; the B3B file also takes a half turn about z and the B6B pose's offset. Close-up renders show the tails on the signal pads and the fittings on the MP pads. DRC with schematic parity: 0 errors, 0 unconnected, 0 parity.
* **Schematic:** F2 and its VIN symbol now sit right of the J15 feed (drawing only; netlist identical).

## Rev 6: USB PD sink, 5 V guard, indicators (2026-12-29)

Schematic only; the board is not updated. Sheet `usb_pd` ("USB Power Input").

**Parts.** U125 Infineon CYPD3177-24LQXQ (PD sink), Q105 AONR21307 (PD switch), U126 TI TPS25200DRVR (5 V guard), D119 / D120 DFLS240 (OR diodes into the 5 V buck), D121 / D122 green LEDs.

**Datasheet facts used.**
* CYPD3177 (002-25383 Rev *C): voltage and current are set by resistor dividers from VDDD; VBUS_MIN = VBUS_MAX = 12 V (5.1k / 2.4k) asks for 12 V only; ISNK_COARSE 5.1k / 1k and ISNK_FINE to GND = 1 A. VBUS_FET_EN drives only after a contract in range. D+ / D- are left unconnected. It has Rd on CC1 / CC2 (dead-battery Rd included), so R23 / R24 are removed. VBUS_IN and VDC_OUT absolute maximum 30 V. It does not enforce the current limit; the load has to stay within it.
* TPS2116 (SLVSFG1A): VIN absolute maximum 6 V, hence the guard between VBUS and VIN2.
* TPS25200 (SLVSCJ0F): output clamp 5.25 / 5.4 / 5.55 V, OVLO 6.8 / 7.6 / 8.45 V, IN absolute maximum 20 V, EN pulled to IN through 300k or more (470k fitted; EN leakage is 2 uA max). ILIM 80.6k = 1.11-1.30 A.
* AONR21307: Vgs +-25 V, so 12 V needs no gate Zener.
* DFLS240: 40 V, 2 A, Vf 0.52 V typical at 1 A.

**Changes of behaviour.**
* The +5V buck U15 is now fed from `+5V_BUCK_IN` through a diode (D119 from +12V), so it sees about 0.5 V less.
* A PD charger now powers +5V (and so the +-15 V stage). Before, USB never powered +5V. The +12V rail is still never powered from USB.
* J1 VBUS (`USB_VBUS`) is 5 V or 12 V. U2's supply pin and U28 VIN2 moved to the guarded `USB_5V`.
* **Single FET** in place of the datasheet's back-to-back pair: D120 blocks reverse flow. The datasheet figure's gate soft-start parts (10k and 1 uF to the gate, Zener) are not fitted; a 10k bleed to GND on PD_12V is added.
* LED resistors 20k (+3V3) and 200k (PD 12 V) are estimated for about 50 uA; not bench values.

**Values ported from rev 4.** R38 / R83 / R84 / R401 50k, R60 / R61 15k, C41 470nF, firmware power-off timeout 2.5 s.

**Not verified.**
* Stock for all new parts.
* What the CYPD3177 does with a non-PD Type-C source, beyond VBUS staying at 5 V.
* Inrush when Q105 turns on (no gate capacitor), and whether the +5V loads stay within 12 V / 1 A.
* The ESP32 is expected to reset once when a 12 V contract is made (USB_5V drops before the buck starts).
* Footprints: the CYPD3177 datasheet gives a package outline only (body, pitch and 2.75 mm pad match KiCad's QFN-24). KiCad's WSON-6 pads (0.375 x 0.4 mm, 1.775 mm apart) differ from TI's DRV0006A example (0.45 x 0.3 mm, 1.95 mm apart).
* Nothing bench tested.
* Board: the new parts are unplaced; nets `USB_5V`, `USB_CC1`, `USB_CC2`, `+5V_BUCK_IN` and `PD_12V` need renaming or routing, R23 / R24 need removing, and `USB_VBUS` moved to the `Power12V` net class.

## Status expander (rev 6) (2026-12-29)

U25 changes from an MCP23S08 (QFN-20, 8 pins) to an MCP23S17-E/ML (QFN-28 6 x 6, 16 pins). On the board it sits on the back at (86.5, 12.0) mm, rotated 90 degrees.

**Why.** One chip for every status input, and more signals were wanted than the 8 pins could take. It is the same part as U107 / U108, so there is no new footprint or BOM line. This reverses no part the user chose: the MCP23S08 came from the design tooling, and the user asked for the swap.

**Connections.** Same chip select (decoder Y3, `EXPANDER_CS`), SPI mode 0 on the main bus, unswitched +3V3, A0-A2 grounded (IOCON.HAEN off), RESET tied to +3V3, INTA / INTB not connected. All used pins are inputs. Datasheet: Microchip DS20001952C.

**Pin map.** The order follows the board: each side of the chip faces the nets it reads.

| Pin | Net | Pin | Net |
|---|---|---|---|
| GPA0 | `USB_5V_FLT_N` | GPB0 | `AMBIENT_CT` (ADT7320 CT) |
| GPA1 | `PG_3V3` | GPB1 | `IO_EXP_INT_N` |
| GPA2 | `PWR_ON_USB_N` | GPB2 | `IO_ADC_DRDY_N` (ADS124S08) |
| GPA3 | spare | GPB3 | `INA239_ALERT` |
| GPA4 | `PD_FAULT` (active high) | GPB4 | spare |
| GPA5 | `PGP_15V` | GPB5 | spare |
| GPA6 | `PGN_15V` | GPB6 | spare |
| GPA7 | `AMBIENT_INT` (ADT7320 INT) | GPB7 | spare |

Firmware should enable the internal pull-ups on GPB4-GPB7.

**New status sources.**
* `USB_5V_FLT_N`: TPS25200 (SLVSCJ0) U126 FAULT, pin 3, open drain, active low; R715 100k to +3V3. Low on overcurrent, overtemperature, or USB input above about 7.6 V.
* `PG_3V3`: TPS62822 (SLVSDV6) U16 PG, pin 8, open drain, 1 mA max sink; R717 100k to +3V3. High while +3V3 is in range.
* `PWR_ON_USB_N`: TPS2116 (SLVSEH8) U28 ST, pin 8, open drain, high when VIN1 feeds; R716 100k to +3V3. Low while the logic runs from USB instead of the +5V rail.
* `PD_FAULT`: CYPD3177 (Infineon EZ-PD BCR datasheet) U125 FAULT, pin 9, a driven output, through R712 1k with R713 100k to GND. High when there is no 12 V PD contract, which includes any plain 5 V port (the source cannot give the requested voltage or current, or VBUS is 20 % out of range). It also drives the red "NO PD" LED D123 through R714 10k.

**Dropped input.** The fault flag FF of the I/O pull-up switch U106 (TMUX7412F pin 10) was a sixth candidate. Its pad cannot be escaped on the routed board, and the flag is fast and unlatched, so a polled expander could miss it. It stays unconnected, as before.

**Drawing fault found and fixed.** On the Rails 5V 3V3 sheet the new PG wire shared a column with the feedback wire, which shorted U16 PG to FB in the schematic. The schematic reviewer found it. The datasheet rules had not caught it.

**Not verified.**
* Nothing bench tested.
* The TI datasheets do not state the pin state of the three status outputs (TPS25200, TPS62822, TPS2116) with their part unpowered.
* The firmware has no MCP23S17 driver for U25 yet (only the MCP23S08 one, `src/gpio_expander.cpp`).

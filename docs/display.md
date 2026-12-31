# Touch display

The Phoenix 2.4" display in the housing lid (ST7789V, 320 x 240) and its TSC2046
touch controller share the main SPI bus. The code is in `src/display/`, apart from
the sensor and actuator modules in `src/modules/`; it is still a normal module
(`display::Module`, registered in `src/main.cpp`). The hardware-free parts (touch
calibration maths, slider value, chart history and scaling) are in
`include/display/display_ui.h` and tested in `test/test_native/test_display_ui.cpp`.

| File | Holds |
|------|-------|
| `display.cpp` | `init()` / `service()`, the page table, the draw scheduler, the navigation bar |
| `page_home.cpp`, `page_trends.cpp`, `page_system.cpp`, `page_imu.cpp`, `page_control.cpp`, `page_console.cpp` | One page each |
| `panel.cpp` | The panel, the text canvas and text cells |
| `header.cpp` | The header drawn on every page |
| `charts.cpp` | The scrolling charts used by the Trends and IMU pages |
| `touch.cpp` | Touch reading, calibration, and passing touches to the page |
| `display_internal.h` | What those files share; private to the folder |

Each page file exports one `PageDef` (tab icon, draw steps, optional touch and
timing hooks). To add a page, write a `page_*.cpp`, declare its `PageDef` in
`display_internal.h`, and add it to `Page` and to `PAGES` in `display.cpp`.

![The display pages](display-pages.png)

*Host render of the drawing code with made-up readings (Home, Plot, Sys, IMU,
Ctrl, Log), not a photo of the panel. Regenerate it with
`scripts/display_preview/render.sh`, which compiles `src/display/` against host
stubs (run a firmware build first so the libraries are in `.pio/libdeps`).*

## Pages

A bar at the bottom switches between six pages. Each tab is an icon drawn by its
page (`drawIcon`, about 24 x 20 px): house, chart, chip, pulse, sliders and terminal
for HOME, PLOT, SYS, IMU, CTRL and LOG. The header is on every page:
the FSM state (coloured by state), WiFi signal bars, the name of the joined
network, cut to 19 characters (or `WiFi off` / `WiFi not connected`), RSSI and
uptime. The dashboard address and the IP are on the SYS page.

| Page | Shows |
|------|-------|
| HOME | Cold-head temperature (C and K), cooldown progress to the setpoint, cooling rate, run time, a gauge of the commanded drive level, measured output V / A / W. The fault reasons appear here in the Fault state. |
| PLOT | Scrolling charts of cold-head temperature and output power. One sample every 2 s, 304 columns, so about 10 minutes. A missing reading is a gap. |
| SYS | Coolant temperature and flow, fan and pump speed, supply voltage and power, drive frequency, back-EMF, +/-15 V rail flags, free heap, and the dashboard address (`<HOSTNAME>.local`) with the IP address (both `--` when not connected). |
| IMU | The overstroke interrupt (the IMU's tap detector on INT1): a box that turns red and reads `TRIGGERED` for 3 s after each new interrupt, and the count since boot. Below it, a 1-minute chart of the acceleration magnitude (one sample every 200 ms). Shows `IMU NOT FOUND` and `--` when the IMU is absent. |
| CTRL | START, STOP, OFF, CLEAR FAULT, REBOOT, SHUT DOWN, and a slider with an AUTO button each for the drive output, the fan and the pump. A value is amber while a manual level is held. |
| LOG | The newest lines of the firmware log (the same 64-line buffer the web console shows): 17 rows of 52 characters, newest at the bottom, long lines wrapped. Errors are red, warnings amber, `[OK]` replies green, received commands blue. No scrolling and no input. |

A missing reading (NaN) is shown as `--`, never as 0.

## Controls

The CTRL page runs console commands through `commands::processWebLine()`, so each
control does exactly what the typed command does, with the same checks, and the
command's `[OK]` / `[ERR]` reply is shown on the page for 4 s.

| Control | Command |
|---------|---------|
| START | `start` |
| STOP | `stop` |
| OFF | `off` |
| CLEAR FAULT | `clear fault` |
| REBOOT | `reboot` (second tap needed) |
| SHUT DOWN | `shutdown` (second tap needed; cuts power until a manual power-on) |
| DRIVE slider | `set vout <0-100>%` |
| DRIVE AUTO | `set vout auto` |
| FAN slider | `set cooling fan <0-100>%` |
| FAN AUTO | `set cooling fan auto` |
| PUMP slider | `set cooling pump <0-100>%` (normalised, 100 % is `COOLING_PUMP_MAX_DUTY_PCT`) |
| PUMP AUTO | `set cooling pump auto` |

A button acts when the finger lifts while still on it; sliding off cancels.
REBOOT and SHUT DOWN turn into `SURE?` on the first tap and run only on a second
tap within 3 s. A
slider sends its command once, on release, not while dragging.

AUTO hands the level back: the fan and pump return to their temperature tables at
once. The drive output returns to what the state machine wants: its cooldown
target in the cooldown states, the level it had before the manual one in the other
running states, and a ramp to 0 when stopped. STOP and OFF also release a manual
drive level when the state machine is already stopped.

## Touch calibration

The calibration (a 6-value affine map from raw readings to pixels) is stored in
NVS, namespace `display`, key `touch_cal`. Without one, touch positions are
unknown, so no control reacts: the first touch starts the calibration instead.
Tap the three crosses; a tap needs about 0.1 s of contact. It gives up after 30 s
without a touch and keeps the previous calibration. `run touch calibration`
starts it again from the console.

There is also a hidden gesture on the panel itself: ten taps on empty screen
within 5 seconds start the calibration. A tap on a tab, a button or the slider
starts the count again, so normal use can't trigger it. It relies on the stored
calibration to tell empty screen from a control, so if the calibration is far
enough off that taps land on controls, use the console command.

`TOUCH_PRESSURE_MIN` in `display.cpp` is the touch threshold
(Z1 + 4095 - Z2). Raise it if the screen reacts without a touch, lower it if a
firm touch is missed.

## Drawing without blocking

`service()` draws at most one small item per call. Text is rendered into a 1-bit
canvas and sent as one block, so it does not flicker. Charts are redrawn 38
columns per call and the gauge 9 segments per call, and a page change blanks the
screen 24 rows per call. Values are checked every 250 ms and redrawn only when
their text changes.

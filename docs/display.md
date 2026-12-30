# Touch display

The Phoenix 2.4" display in the housing lid (ST7789V, 320 x 240) and its TSC2046
touch controller share the main SPI bus. `src/modules/display.cpp` draws the
screens; the hardware-free parts (touch calibration maths, slider value, chart
history and scaling) are in `include/display_ui.h` and tested in
`test/test_native/test_display_ui.cpp`.

![The display pages](display-pages.png)

*Host render of the drawing code with made-up readings (Home, Trend, Sys, IMU,
Ctrl, Ctrl waiting for a confirming tap), not a photo of the panel.*

## Pages

A bar at the bottom switches between five pages. The header is on every page:
the FSM state (coloured by state), WiFi signal bars, the IP address (or
`WiFi off` / `WiFi not connected`), RSSI and uptime. The network name is never
shown.

| Page | Shows |
|------|-------|
| HOME | Cold-head temperature (C and K), cooldown progress to the setpoint, cooling rate, run time, a gauge of the commanded drive level, measured output V / A / W. The fault reasons appear here in the Fault state. |
| TREND | Scrolling charts of cold-head temperature and output power. One sample every 2 s, 304 columns, so about 10 minutes. A missing reading is a gap. |
| SYS | Coolant temperature and flow, fan and pump speed, supply voltage and power, drive frequency, back-EMF, +/-15 V rail flags, free heap. |
| IMU | Bubble level from roll and pitch, acceleration bars and values for X / Y / Z, roll / pitch / yaw, motor frequency, die temperature, overstroke tap count, and a 1-minute chart of the acceleration magnitude (one sample every 200 ms). Shows `IMU not found` and `--` when the IMU is absent. |
| CTRL | START, STOP, OFF, CLEAR FAULT, REBOOT, SHUT DOWN, the drive slider and AUTO. |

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
| Slider | `set vout <0-100>%` |
| AUTO | `set vout auto` |

A button acts when the finger lifts while still on it; sliding off cancels.
REBOOT and SHUT DOWN turn into `SURE?` on the first tap and run only on a second
tap within 3 s. The
slider sends its command once, on release, not while dragging.

## Touch calibration

The calibration (a 6-value affine map from raw readings to pixels) is stored in
NVS, namespace `display`, key `touch_cal`. Without one, touch positions are
unknown, so no control reacts: the first touch starts the calibration instead.
Tap the three crosses; a tap needs about 0.1 s of contact. It gives up after 30 s
without a touch and keeps the previous calibration. `run touch calibration`
starts it again from the console.

`TOUCH_PRESSURE_MIN` in `display.cpp` is the touch threshold
(Z1 + 4095 - Z2). Raise it if the screen reacts without a touch, lower it if a
firm touch is missed.

## Drawing without blocking

`service()` draws at most one small item per call. Text is rendered into a 1-bit
canvas and sent as one block, so it does not flicker. Charts are redrawn 38
columns per call and the gauge 9 segments per call, and a page change blanks the
screen 24 rows per call. Values are checked every 250 ms and redrawn only when
their text changes.

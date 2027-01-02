# ESP32-S3 Cryocooler Controller

Firmware for an ESP32-S3 DevKit that automates the cooldown sequence of a cryogenic cooler. The controller manages a compressor-driven cold stage through ten operational states — from a cold start at room temperature (~295 K) down to an operating setpoint of 78 K, with a graceful shutdown sequence — while enforcing thermal safety limits, detecting back-EMF current spikes, streaming live telemetry via Protobuf over WebSocket, and serving a real-time Preact dashboard over WiFi.

---

## Hardware

| Component | Part | Interface | Address / Pin | Purpose |
|-----------|------|-----------|---------------|---------|
| Microcontroller | ESP32-S3 DevKitC-1-N32R16V | — | — | Host MCU (32 MB flash, 16 MB PSRAM) |
| Cold-stage sensor | ADS1220 + PT1000 RTD | SPI mode 1 (main bus) | CS: decoder Y6 | Cold-stage temperature (4-wire, ratiometric) |
| Waveform generator | AD9837 DDS (AD9833 register set, 16 MHz clock) | SPI (main bus) | FSYNC (CS): decoder Y0 | 60 Hz sine wave for compressor |
| DAC | AD5453 14-bit multiplying | SPI mode 1 (main bus), write only | SYNC: decoder Y1 | Amplifier amplitude control |
| Power monitor | INA239 + 15 mΩ shunt | SPI mode 1 (main bus) | CS: decoder Y2, ALERT: expander GP6 | 12 V rail voltage, current and power |
| IMU | LSM6DSOX on the cryocooler: its own 18 x 18 mm board (`hardware/kicad/imu/`, not yet built) or the Adafruit breakout it replaces | SPI (main bus) via header J14 | CS: decoder Y7, INT1: GPIO 2, INT2: GPIO 39 | Vibration / overstroke detection |
| Fan / pump | 4-pin PWM through a BSS138DW dual driver | LEDC PWM + PCNT tach | PWM: GPIO 9 / 14, tach: GPIO 15 / 21 | Cooling fan + pump |
| Current sensor | ACS37800-015B5 (±15 A) behind an ISOW7741 isolator | SPI mode 3 (main bus, through two gates) | CS: GPIO 17 | Amplifier AC current monitoring |
| Compressor relay | BSS138 → BSS84 high-side +12 V switch (130 mA max) | GPIO | GPIO 16 | Compressor relay on/off |
| Amplifier relay | BSS138 → BSS84 high-side switch | GPIO | GPIO 6 | Amplifier REM line on/off |
| Coolant flow sensor | Alphacool ES (Hall-effect) | GPIO | GPIO 18 | Coolant flow pulses |
| Coolant temperature | NTC thermistor | ADC | GPIO 4 | Coolant temp via voltage divider |
| Status LED | WS2812B-2020 RGB | GPIO | GPIO 38 | Fault / Ready indication |
| Expander | MCP23S08 | SPI (main bus) | CS: decoder Y3 | ±15 V flags, backlight, INA239 ALERT, touch IRQ, 3 spare pins |
| Power button | LTC2954 INT# / KILL# | GPIO | GPIO 1 / GPIO 10 | Tap turns on; a 0.5 s hold ramps down, then cuts system power |
| General-purpose I/O | 2-pin headers J16-J20 (signal, GND), each with an LED that follows the pin voltage | GPIO; ADC on IO5 / IO7 only | GPIO 5, 7, 11, 12, 13 | Spare 3.3 V inputs or outputs (sensors, relay triggers, LEDs) |

**I2C:** none. Every peripheral is on SPI or a GPIO.

**Main SPI bus:** CLK → GPIO 42, MOSI → GPIO 41, MISO → GPIO 40. Devices: AD9837, AD5453, the LSM6DSOX (on a cable, header J14), INA239, ADS1220, MCP23S08, display, touch controller and the ACS37800. Their chip selects come from the SN74LVC138A decoder, driven from GPIO 3, 44, 45 and 8. The INA239, ADS1220 and AD5453 use SPI mode 1, and the INA239 and ADS1220 data outputs are high-impedance while CS is high. The ADS1220 DRDY pin is not wired to the MCU.

**ACS37800:** on the main SPI bus, with CS on GPIO 17 (a plain GPIO, not a decoder output). The ACS37800 keeps MISO driven when CS is high, so two SN74LVC1G125 gates connect it only while CS is low: one passes SCK to the isolator, the other passes its MISO to the bus. See [`docs/acs37800.md`](docs/acs37800.md) for its SPI frame and bring-up gotchas.

**General-purpose I/O:** each of the five pins has 100 Ω in series, 200 kΩ to ground (the LED driver's divider) and an ESD clamp, and is 3.3 V only. GPIO 5 and 7 are ADC1 and can read analog with WiFi on; GPIO 11-13 are ADC2, so digital only. The firmware defines the pins (`AUX_IO*_PIN`) but does not use them yet.

**Fan and pump:** each PWM GPIO drives a BSS138 (GPIO high = PWM line low = 0 % drive), because the fan PWM line can reach 5.25 V. A 10 kΩ gate pull-up holds 0 % drive during boot. Each tach line has a 4.7 kΩ series resistor, a clamp on the GPIO side, and a 4.7 kΩ pull-up to 3.3 V.

**INA239 ALERT:** drives its red LED only; it is not wired to the MCU, and the firmware does not read it.

### Circuit board

![Front of the controller PCB (3D render)](hardware/kicad/fabrication/circuit-board-render-front.png)

The 130 x 110 mm 4-layer board is generated from the KiCad schematic in [`hardware/kicad/`](hardware/kicad/README.md). Each module has its own outlined, labelled box on the silkscreen, and the sections with their own supply jumper and LED can be switched off one at a time.

### System wiring

![How the board, the amplifier, the cryocooler and the coolant loop are cabled](hardware/kicad/artwork/system-wiring.png)

Every off-board connection except the GPIO headers J16 to J20. The order of the parts in the coolant loop is assumed. Redraw it with `python3 hardware/kicad/tools/gen_wiring_diagram.py`.

---

## Architecture

All subsystem modules follow a standardised lifecycle pattern built on a CRTP base class (`ModuleBase<T>`) with compile-time interface enforcement. Modules are registered in declarative arrays and initialised/serviced via generic helpers — adding a new module is a one-liner. See [`docs/modules.md`](docs/modules.md) for the full module authoring guide.

```mermaid
flowchart TD
    subgraph Persistent ["Persistent Modules (init once at startup)"]
        HW[hardware<br/>SPI buses]
        IMU[imu<br/>LSM6DSOX accelerometer]
        CMD[commands<br/>Serial console]
        DASH[dashboard<br/>WiFi + Preact SPA + WebSocket]
        TEL[telemetry<br/>Protobuf frame builder]
        SYS[sysinfo<br/>INA239 power monitor]
        OTA[ota<br/>HTTP firmware updates]
    end

    subgraph Control ["Control Modules (re-init on every Initialize state)"]
        COOL[cooling<br/>PWM fan + pump<br/>software LUT]
        CH[cold_head<br/>ADS1220 PT1000 RTD]
        AMP[amplifier<br/>AD9837 + AD5453 DAC + ACS37800]
        COMP[compressor<br/>relay GPIO]
        IND[indicator<br/>WS2812 RGB LED]
    end

    subgraph FSM ["Core Logic"]
        SM[state_machine<br/>Pure FSM — no hardware calls]
    end

    CH  -->|tempC, coolingRate, stalled| SM
    AMP -->|rmsV, electrical overstroke| SM
    IMU -->|overstroke| SM
    SYS -->|sysVoltage| SM

    SM -->|dacTarget| AMP
    SM -->|compressorRelay, amplifierRelay| COMP
    SM -->|faultIndMode, readyIndMode| IND
    SM -->|Output| TEL

    TEL --> DASH
    TEL --> CMD

    classDef persistent fill:#dbeafe,stroke:#3b82f6,color:#1e3a5f
    classDef control    fill:#dcfce7,stroke:#16a34a,color:#14532d
    classDef fsm        fill:#fef3c7,stroke:#d97706,color:#78350f

    class HW,IMU,CMD,DASH,TEL,SYS,OTA persistent
    class COOL,CH,AMP,COMP,IND control
    class SM fsm

    style Persistent fill:#eff6ff,stroke:#93c5fd
    style Control    fill:#f0fdf4,stroke:#86efac
    style FSM        fill:#fffbeb,stroke:#fcd34d
```

---

## Module Reference

### hardware

Initialises the main SPI bus (`SPI.begin(...)`), which the ACS37800 shares.

---

### state_machine

The core of the controller. Ingests sensor readings every tick and outputs a complete set of actuator targets. Contains no hardware calls — pure logic, fully unit-testable on the host PC.

**States:**

| # | Name | Description | FAULT LED | READY LED | DAC |
|---|------|-------------|-----------|-----------|-----|
| -1 | Off | System powered down | Off | Off | 0 |
| 0 | Initialize | Power-up self-check; ends in Off at power-up, Idle after `reinit` | Solid Amber | Solid Amber | 0 |
| 1 | Idle | Warm standby | Solid Red | Off | 0 |
| 2 | CoarseCooldown | Cooling above 85 K | Flash Fast Red | Off | proportional to temp |
| 3 | FineCooldown | Cooling below 85 K | Flash Fast Red | Flash Slow Green | proportional to temp |
| 4 | Overshoot | Below setpoint, settling | Flash Fast Red | Flash Fast Green | 0 |
| 5 | Settle | In setpoint band; Normal relay | Flash Fast Red | Flash Fast Green | 0 |
| 6 | Baseline | Collecting pre-run baseline (5 min) | Off | Solid Green | 0 |
| 7 | Operating | Normal cryogenic operation | Off | Solid Green | 0 |
| 8 | Shutdown | Graceful shutdown; DAC ramps down | Off | Off | ramps → 0 |
| 9 | Delay | Timed hold; resumes at configured next state | Solid Amber | Solid Amber | 0 |
| 127 | Fault | Terminal fault state | Flash Fast Red | Off | 0 |

**Key configuration** (all in `config.h`):

| Constant | Default | Description |
|----------|---------|-------------|
| `SETPOINT_C` | -195.15 °C (78 K) | Target cold-stage temperature |
| `COARSE_FINE_THRESHOLD_C` | -188.15 °C (85 K) | Coarse/Fine transition boundary |
| `SETPOINT_TOLERANCE_C` | 3.0 °C | Band around setpoint for settle/overshoot logic |
| `SETTLE_DURATION_MS` | 60 000 ms | Time stable before advancing to Baseline |
| `BASELINE_DURATION_MS` | 300 000 ms | Baseline collection window |
| `SHUTDOWN_DURATION_MS` | 5 000 ms | Graceful shutdown ramp duration |
| `STALL_DETECT_WINDOW_MS` | 600 000 ms | Stall detection observation window |
| `STALL_MIN_DROP_C` | 2.0 °C | Minimum temp drop required in the window |
| `BACKOFF_MAX_COUNT` | 10 | Max overstroke events before TooManyBackoffs fault |
| `MOTOR_COIL_RESISTANCE_OHM` | 3.5 Ω | Motor coil resistance, for the back-EMF estimate |
| `MOTOR_COIL_INDUCTANCE_H` | 2.5 mH | Motor coil inductance, for the back-EMF estimate |
| `BACK_EMF_LIMIT_VRMS` | 0 (off) | Estimated back-EMF that raises an overstroke backoff |
| `BACK_EMF_IMPEDANCE_DROP_FRACTION` | 0 (off) | Sudden load-impedance drop that raises an overstroke backoff |
| `BACK_EMF_MIN_CURRENT_A` | 0.3 A | Below this current no back-EMF estimate is made |
| `RESUME_AFTER_RESET` | `false` | `true`: restart cooling by itself after a power cut if it was running (see [`docs/state_machine.md`](docs/state_machine.md)); `false`: always power up in Off |

---

### cold_head

Reads the PT1000 RTD via the ADS1220 24-bit ADC over SPI (mode 1, chip select GPIO 44). The ADC is configured for 4-wire ratiometric measurement (gain 1, PGA bypassed, 20 SPS with simultaneous 50/60 Hz rejection) with 250 µA IDAC excitation and a 3854 Ω external reference resistor. Raw ADC counts are converted to resistance, then to temperature via the Callendar-Van Dusen equation (above 0 °C) and AN709 polynomial (below 0 °C).

**Ice-point calibration:** put the sensor in a stirred bath of crushed ice and a little water (distilled, contacts kept dry), wait for `show pt1000` to settle, then set `PT1000_R0` in `config.h` to the *Measured* resistance and reflash. Every reading is then scaled by `1000 / PT1000_R0`, including the one the setpoint and fault checks use. This removes a scale error (sensor tolerance, reference resistor) at all temperatures, but not a fixed offset. The build rejects a value outside 990 to 1010 Ω.

Uses a non-blocking two-phase state machine: start single-shot conversion → wait out the 50 ms conversion time (DRDY is not wired) → read the 24-bit result. Maintains a ring buffer of `TEMP_HISTORY_SIZE` timestamped samples for cooling-rate calculation (°C/min), stall detection, and cooldown progress (0–100 %).

The temperature is reported (telemetry, dashboard, run history, display) only once it has settled: `COLD_HEAD_STABLE_READINGS` consecutive readings, each within `COLD_HEAD_STABLE_BAND_C` of the one before (about 2 s after boot, and again after any sensor fault). Until then it is sent as "no reading" instead of 0. This gate is for reporting only; the state machine's sensor-fault check is unchanged.

| Function | Returns |
|----------|---------|
| `getLastTempK()` | Cold-stage temperature in Kelvin |
| `getLastTempC()` | Cold-stage temperature in Celsius |
| `getCoolingRateCPerMin()` | °C/min, positive = cooling |
| `isStalled()` | True if stall threshold exceeded |

---

### amplifier

Drives the AD9837 DDS (60 Hz sine wave, through the MD_AD9833 library set to a 16 MHz clock), the AD5453 14-bit multiplying SPI DAC (amplifier amplitude), the amplifier relay (GPIO 6) and the ACS37800 current sensor. Provides two ramp modes:

- `rampTo(fraction, rampRate)` — smooth ramp, `rampRate` DAC counts per tick (default `AMPLIFIER_RAMP_RATE_SLOW`)
- `rampTowardShutdown()` — fast ramp to 0, full scale in `AMPLIFIER_SHUTDOWN_RAMP_MS`

**Electrical overstroke detection:** the module estimates the motor back-EMF from the ACS37800 voltage, current, real power and lead/lag bit, using the coil constants `MOTOR_COIL_RESISTANCE_OHM` / `MOTOR_COIL_INDUCTANCE_H` (`include/back_emf.h`). `hasElectricalOverstroke()` fires when the smoothed estimate exceeds `BACK_EMF_LIMIT_VRMS`, or the load impedance drops by `BACK_EMF_IMPEDANCE_DROP_FRACTION` below its baseline. Both thresholds are 0 (off) until set from measured runs; the estimate is reported as `amplifier.back_emf_v`. See [`docs/state_machine.md`](docs/state_machine.md).

---

### imu

Drives the LSM6DSOX 6-DOF IMU over SPI (CS GPIO 1) in FIFO mode. The accelerometer runs at 3333 Hz so the chip's single-tap overstroke detector sees impact vibration up to about 1.67 kHz; the gyroscope runs at 833 Hz, and the FIFO stores both at 833 Hz. The sensor is mounted on the cryocooler, so it sees the cooler body's vibration. It is cabled to header J14: the IMU board (`hardware/kicad/imu/`, not yet built) or, until then, the Adafruit breakout (product 4438); pinouts are in `hardware/kicad/README.md`. The SPI clock is `LSM6DSOX_SPI_FREQUENCY_HZ`. A missing cable is non-fatal: the module reports unavailable. On `init()` the module sets `I2C_disable` in CTRL4_C (13h) right after the driver's `begin_SPI()`, so the IMU's I²C block ignores traffic for the other devices on the shared SCK/MOSI lines (DS12814 §5.1.1; the driver only disables I3C). The sensor is then configured and a one-time blocking calibration collects samples to compute per-axis offsets (gravity is removed from the Z offset).

Each `service()` call applies calibration offsets, runs a first-order low-pass filter, and computes roll/pitch from filtered acceleration. Motion / overstroke is flagged when acceleration magnitude deviates from 9.81 m/s² by more than `ACCEL_THRESHOLD_MPS2`; it clears after `MOTION_TIMEOUT_MS` of stillness.

A periodic FFT (`calculateFrequency()`) detects the compressor vibration frequency in the 45–75 Hz band using 256 samples at 833 Hz, with Hann windowing and quadratic peak interpolation.

| Function | Returns |
|----------|---------|
| `isInitialized()` | True if sensor was found and configured |
| `hasOverstroke()` | True after a single-tap interrupt (INT1, 2 g) until the main loop clears it |
| `getRoll()` / `getPitch()` | Orientation angles in degrees |
| `getAccelMag()` | Calibrated acceleration magnitude (m/s²) |
| `getFrequencyHz()` | Detected compressor frequency (Hz), or NAN |
| `getTemperature()` | IMU die temperature (°C); mounted on the cooler, this is the cooler-body temperature and also feeds the "ambient" value |

---

### sysinfo

Reads the 12 V rail voltage, current and power from the INA239 power monitor over SPI (15 mΩ shunt, 10 A calibration; GPIO 3 chip select) and exposes `getVoltage()`, `getCurrent()` and `getPower()`. SPI has no ACK, so each tick first reads the INA239 manufacturer and device ID registers; after 3 consecutive failures (for example when 12 V drops) the module stops reading, then looks for the chip again every 2 s and resumes when it answers. It also tracks CPU load, heap and PSRAM.

---

### cooling

Controls the cooling fan and pump directly from the ESP32: LEDC generates 25 kHz PWM and PCNT counts the tach pulses. With `COOLING_FAN_START_KICK_ENABLED` or `COOLING_PUMP_START_KICK_ENABLED` (in `config_advanced.h`, both off by default) that channel gets full drive for `COOLING_START_KICK_MS` each time it starts from 0. Also samples the Alphacool ES flow sensor and NTC coolant temperature.

**Software LUT:** Each channel has an independently-configured temperature-to-duty lookup table with hysteresis, evaluated once per second from coolant temperature. Entries are sorted ascending by temperature; the evaluator only writes to the chip when the active row changes.

**Run-state gating:** The pump and fan run only while the state machine is in a cooling state or Shutdown, and afterwards until the coolant is below `COOLING_OFF_BELOW_COOLANT_TEMP` (30 °C). While they are wanted the pump never drops below its lowest LUT row, so coolant keeps moving past the temperature sensor; the fan stays off below 30 °C. At power-up they stay off unless the coolant is already at 30 °C or more. A manual fan or pump speed is not gated.

**Fault detection:** A channel with drive applied and no tach pulses for `COOLING_TACH_STALL_MS` raises `hasFanFault()`. It is reported in telemetry and logs and does not fault the state machine.

**Pump normalisation:** User-facing pump speeds are 0–100 % normalised, mapped to 0–`COOLING_PUMP_MAX_DUTY_PCT` (raw 0–255) at the hardware boundary. The pump stalls above ~16 % effective duty (~4400 RPM).

**Tracking monitors:** Score-based monitors for fan duty, coolant temperature, and flow rate detect sustained deviations from expected values.

| Function | Returns |
|----------|---------|
| `getCoolantTemperature()` | Coolant temperature in °C |
| `getCoolantFlowRate()` | Coolant flow rate in L/min |
| `getFanSpeed()` | Fan duty (0–255) |
| `getFanRPM()` | Fan tachometer RPM |
| `getPumpSpeed()` | Pump speed (normalised 0–100 %) |
| `getPumpRPM()` | Pump tachometer RPM |
| `hasFanFault()` | True while a driven channel has no tach pulses |
| `getFanFaultDurationMs()` | Duration of current fault episode |

---

### compressor

Manages the compressor relay (GPIO 16 → high-side +12 V switch) with timed-run support. `start compressor <duration>` energises the relay for a specified duration (e.g. `1h30m`, `45s`), clamped to `COMPRESSOR_MAX_RUN_MS`. Can be disabled at compile time with `ENABLE_COMPRESSOR false`.

---

### indicator

Drives the on-board WS2812 RGB LED (GPIO 38) according to the state machine's requested `Mode`. All flash timing is non-blocking — `update(nowMs)` is called every loop iteration.

| Mode | Colour | Rate |
|------|--------|------|
| `SolidRed` | Red | — |
| `SolidGreen` | Green | — |
| `SolidAmber` | Amber | — |
| `FlashFastRed` | Red | 2 Hz |
| `FlashSlowGreen` | Green | 1 Hz |
| `FlashFastGreen` | Green | 2 Hz |

At power-on the LED first runs a startup sequence: blue (held while `setup()` runs), then cyan, magenta and white for `INDICATOR_STARTUP_STEP_MS` (300 ms) each. The state colours take over when it ends. The `indicator.fault` / `indicator.ready` telemetry reports the state indication throughout.

---

### dashboard

Connects to WiFi and serves a Preact single-page application with real-time telemetry:

- **HTTP** (port 80): serves the embedded SPA (`index.html`, `app.js`, `style.css`, `favicon.ico`), a JSON telemetry endpoint at `GET /api/telemetry`, the console command list at `GET /api/commands`, and the run history at `GET /api/history` (see run_recorder)
- **WebSocket** (`ws://<hostname>/ws` on port 80): streams Protobuf-encoded telemetry frames at 1 Hz. A text frame from the browser is one console command line (see [commands](#commands)); the reply appears in the log
- **Network menu** (header): shows the joined WiFi network and signal bars; click it for hostname, IP address and signal strength, from the `network.*` telemetry group
- **mDNS**: `cryocooler.local` by default. Change `HOSTNAME` in `include/config/config.h`; the firmware and the dashboard build both read it, so rebuild both (a full `pio run`).

The dashboard frontend uses Preact + MUI + Vite and is bundled into firmware flash at build time via `scripts/embed_web.py`. The curve button in the header switches the line charts, sparklines and Quick Read tile trends between straight segments and a smooth curve through the same samples (off by default, remembered per browser); missing data stays a gap either way. WiFi credentials are set from the serial console (`set wifi network`) and saved in NVS flash; see [WiFi credentials](#wifi-credentials).

---

### run_recorder

Keeps the last 6 h of 33 measured telemetry channels, plus the FSM state, in a ring buffer in PSRAM (21,600 samples at 1 Hz, about 3.1 MB of the 16 MB). The length is `RUN_RECORDER_HOURS` in `include/config/config_advanced.h`; each hour costs about 0.5 MB, and the dashboard build reads the same value, so rebuild both (a full `pio run`). It samples through `telemetry::fillFrame()`, so the values match the WebSocket frames. `GET /api/history?from=<seq>` streams the samples as length-delimited Protobuf (`RunHistoryHeader`, then `HistorySample` messages). The dashboard loads it on every (re)connect, fetching only the gap after a drop-out, and its time-range toggle (2 min / 30 min / 4 h / All) charts the whole run. The history lives in PSRAM. A soft reboot (OTA update, `reboot`, a crash) keeps it: the buffer is reserved first thing in `setup()` so it has the same address every boot, each sample carries a checksum, and `init()` keeps the samples that are intact and in the same layout (capacity, period and channel list). The charts then show the earlier data with a gap for the reboot. A power cycle or EN-pin reset clears it, as does a firmware that changes the channel list. The boot log says which happened (`Kept N samples from before the reboot` or `History starts empty`).

---

### display

Touch dashboard on the 2.4" lid display (ST7789V, 320 x 240, TSC2046 touch), with six pages picked from the bar at the bottom: **Home** (cold-head temperature, cooldown progress, drive gauge, V / A / W), **Trends** (10-minute charts of temperature and power), **System** (coolant, fan, pump, supply, rails), **IMU** (overstroke interrupt and count, vibration chart) **Control** (START / STOP / OFF, clear fault, reboot, shut down, and drive, fan and pump sliders) and **Log** (the tail of the console log). The code is in `src/display/`, one file per page. The header shows the FSM state and the WiFi link (signal bars, network name, RSSI); the dashboard address and IP are on the System page. The Control page runs the same console commands as the serial port (`start`, `stop`, `off`, `clear fault`, `reboot`, `shutdown`, `set vout`, `set cooling fan`, `set cooling pump`, each with `<n>%` or `auto`). The first touch on an uncalibrated panel starts the touch calibration. Ten quick taps on empty screen start it again. Details: [`docs/display.md`](docs/display.md).

---

### ota

HTTP OTA firmware update endpoint. `GET /ota` serves an upload form; `POST /ota` flashes new firmware. Enabled with `ENABLE_OTA true` in `config.h`. Every `/ota` request needs the OTA login; see [Passwords](#passwords).

---

### commands

Non-blocking USB serial command handler. `service()` feeds each byte to the line editor. `processLine()` dispatches one line; the serial console and ESP-NOW call it, as do the unit tests with a stub `Print`.

The dashboard can send commands too: the Console view has an input line (Enter sends, up and down arrows recall earlier lines until the page reloads, and the input takes focus again after a reconnect; a sent line shows as `sending …` at the bottom of the log until the next log line arrives), and panel title bars carry small buttons: Start / Stop / Off on Cooldown and Clear fault on Fault History (Overview), Reinit on Health and Shutdown / Reboot on System Resources (System view). Start, Off, Shutdown and Reboot ask for a second click. The input suggests matching commands as you type (Tab completes, a click picks one, Escape or a click elsewhere hides the list, and the `autocomplete on` chip in the console header turns it off); the list comes from the board at `GET /api/commands`, which leaves out the serial-only commands. Each line goes to the board as a WebSocket text frame, is queued, and runs on the loop task through `processWebLine()`; the reply shows in the console log. The firmware numbers each command and stamps the lines logged while it runs (`cmd` in the `logs` array, `logger::CommandScope`), so the console can tell a command's echo and output from the rest of the log: click any line of a command, or press Enter on its first line, to highlight that command and dim everything else; click it again, click elsewhere or press Escape to clear. Output a command causes later, such as a state change, is not part of its block. Every log line also carries a sequence number (`seq`) and, when the 127-character line limit cut it, a `cut` flag: the console marks such a line *… truncated*, and when the board logged more lines than its 64-line buffer holds between two fetches it shows *… N lines lost* where they are missing. Anyone who can open the dashboard can send them, so set a dashboard password on a shared network. The commands that ask for a secret or a confirmation on the next line (`set wifi network`, `set dashboard password`, `set ota password`, `run ota update`) and `show wifi networks` stay on the USB serial console, and a web line is refused while the serial console has such a prompt open.

Commands are verb-first (`<verb> <item> [value]`), with single spaces between words. The USB serial console has line editing, history (up arrow) and Tab completion of the verb via the [embedded-cli](https://github.com/funbiscuit/embedded-cli) library, and runs a command on Enter, so the serial monitor must send a line ending. `help` prints one line per verb with the items it takes, generated from the command table (`show  status | summary | fsm [history] | …`; items that share a first word are merged, and brackets mark a part that can be left out). `help <verb>`, or a bare verb such as `show`, lists that verb's commands with their descriptions. On the USB serial console the line editor answers `help` itself with the verbs and a one-line summary of each.

| Command | Action |
|---------|--------|
| `start` | Begin cooldown (from Off or Idle) |
| `start compressor <dur>` | Start timed compressor run (e.g. `1h30m`) |
| `stop` | Abort and return to Idle |
| `stop compressor` | Stop the compressor immediately |
| `off` | Power off the system entirely |
| `reboot` | Reboot the MCU |
| `shutdown` | Shut the system down |
| `show status` | Print current state and running flag |
| `show summary` | Full snapshot of all sensor and actuator values |
| `show board` | Print compile-time board/platform info |
| `show fsm` | Print current FSM state with time-in-state |
| `show fsm history` | Print recent FSM state transitions |
| `show fault history` | Print fault log with reason and clear method |
| `show pt1000` | Print the PT1000 raw ADC count, and its resistance and temperature before and after the ice-point correction |
| `show wifi` | Print WiFi on/off state, saved settings, link, signal, TX power and last disconnect reason |
| `show wifi networks` | List visible networks with RSSI, channel and security (serial port only) |
| `show passwords` | Show whether each password is set (never prints them) |
| `show vout` | Get current DAC output voltage |
| `show bemf` | Show the back-EMF estimate and the limit in force |
| `show relay` | Show current state of both relays |
| `show compressor` | Show compressor state and remaining time |
| `show ota` | Print OTA partition and firmware version info |
| `show mock` | Print the sensor mock values |
| `set fault <reason>` | Push a fault record: a reason name or a bit mask 1–255 |
| `set cooling fan <N>` | Set fan: raw duty (0–255), percent (0–100%), or `auto` to resume the LUT |
| `set cooling pump <N>` | Set pump: raw duty (0–255), percent (0–100%), or `auto` to resume the LUT |
| `set wifi network <ssid>` | Save a network; the passphrase is asked for on the next line |
| `set wifi onboot <on\|off>` | Save whether WiFi starts at boot (also `true`/`false`/`1`/`0`); no argument prints the setting |
| `set wifi txpower <dBm>` | Set max WiFi TX power until reboot; retries if not connected |
| `set dashboard password` | Set or remove the dashboard password; asked for on the next line (`none` removes it) |
| `set ota password` | Set the OTA update password; asked for on the next line (`default` restores the default) |
| `set vout <V>` | Set DAC output voltage (0–120 V, 0–100 %, or `auto`) |
| `set bemf limit <V>` | Temporary back-EMF overstroke limit (V RMS) until reboot. It can only tighten the check; `0` removes it |
| `set relay amplifier on/off` | Control amplifier relay |
| `set relay compressor on/off` | Control compressor relay |
| `set log level <L>` | Set runtime log level (0–5 or off/error/warn/info/debug/verbose) |
| `set dac raw <N>` | Raw SPI write to the AD5453 (0–16383), bypassing firmware DAC management |
| `set mock ...` | Sensor mock values: `temp`, `rate`, `rms`, `current`, `voltage`, `stall`, `coldhead`, `ramp`, `relay` |
| `enable telemetry` / `disable telemetry` | Enable / disable telemetry output |
| `enable telemetry serial` / `disable telemetry serial` | Enable / disable the tab-delimited telemetry dump on USB Serial (off by default) |
| `enable telemetry delta` / `disable telemetry delta` | Delta-only or full frames for the serial dump |
| `enable cooling` / `disable cooling` | Enable / disable cooling system |
| `enable wifi` / `disable wifi` | Turn WiFi on or off until reboot |
| `enable dashboard` / `disable dashboard` | Enable / disable dashboard WebSocket broadcasts |
| `enable mock` / `disable mock` | Enter / leave sensor mock mode |
| `clear fault` | Clear an active fault and return to Idle |
| `clear wifi network` | Erase the saved network and disconnect |
| `clear dashboard logins` | End every dashboard login, including remembered ones |
| `run reinit` | Re-initialise all or named modules |
| `run wifi retry` | Start a new WiFi connection attempt now |
| `run touch calibration` | Calibrate the display touch panel (tap three crosses) |
| `run ota update` | Flash new firmware via HTTP upload |
| `help` | List the verbs and their items; `help <verb>` lists one verb's commands in full |

---

### telemetry

Snapshots all module values each tick into a `FrameBuilder`. The WebSocket path encodes frames as Protobuf binary via Nanopb; the HTTP `/api/telemetry` endpoint returns JSON. The schema source of truth is `proto/telemetry.proto`.

`TELEMETRY_ENABLED` (in `config.h`) sets whether telemetry output is on at power-up; `enable telemetry` / `disable telemetry` change it until the next reset. With `EMIT_TELEMETRY_WHEN_IDLE` false, the Idle state sends one frame on entry and then nothing until the state changes, so a dashboard opened while Idle shows no data. Neither setting affects the run recorder or the ESP-NOW link.

---

### frame_builder

Format-agnostic telemetry frame with a fluent field API. Renders to a tab-delimited serial line or `JsonDocument` from the same snapshot.

---

### conversions

Header-only pure-math utilities with no hardware dependencies — safe for native unit tests.

| Function | Description |
|----------|-------------|
| `resistanceToTemperaturePT1000(R)` | PT1000 Ω → °C (Callendar-Van Dusen / AN709) |
| `tempCToDacValue(...)` | Temperature → 12-bit DAC mapping |
| `tempCToFraction(...)` | Temperature → cooldown fraction [0.0, 1.0] |
| `msToHHMMSS(ms, buf)` | ms → `HH:MM:SS` string |
| `parseDurationMs(str, ...)` | Human duration string → ms (e.g. `1h30m`) |
| `formatDurationMs(ms, buf, len)` | ms → compact human string (e.g. `1h 30m 00s`) |

---

### sensor_mock

Injects synthetic sensor values into all modules for hardware-free FSM testing. When `sensor_mock::isActive()`, `read()`/`service()` in each module pull from `sensor_mock::get()` instead of hardware. Activated via the `enable mock` serial command.

---

## Transition Triggers

### Normal Operation Flow

`start()` selects the resume state from `tempK` and is valid from both **Off** and **Idle**. `Delay` is reachable from any non-Fault state via `startDelay()` — see [Global Transitions](#global-transitions).

```mermaid
stateDiagram-v2
    direction TB

    [*] --> Off
    Off  --> Initialize : run reinit
    Idle --> Initialize : run reinit
    Initialize --> Idle : init timer
    Initialize --> Off  : init timer (power-up)

    state "Cooldown Phase" as COOLDOWN {
        CoarseCooldown --> FineCooldown : temp < 85 K
        FineCooldown --> CoarseCooldown : temp > 85 K
    }

    state "Approaching Setpoint" as SETTLING {
        Overshoot --> Settle : in band
    }

    state "Stable Operation" as STABLE {
        Baseline --> Operating : baseline timer
    }

    Idle --> CoarseCooldown : start, temp <br/>≥ 85 K
    Idle --> FineCooldown   : start, below <br/>85 K
    Idle --> Overshoot      : start, below<br/> setpoint
    Idle --> Settle         : start, in band

    FineCooldown --> Overshoot : below setpoint
    FineCooldown --> Settle    : in band

    Settle --> Baseline : settle timer

    COOLDOWN --> Shutdown : stop
    SETTLING --> Shutdown : stop
    STABLE   --> Shutdown : stop
    Delay    --> Shutdown : stop
    Shutdown --> Idle     : shutdown<br/>timer

    Delay --> Idle           : timer → Idle
    Delay --> CoarseCooldown : timer → Coarse

    classDef startup  fill:#dbeafe,color:#1e3a5f
    classDef cooldown fill:#ccfbf1,color:#134e4a
    classDef settling fill:#fef3c7,color:#78350f
    classDef stable   fill:#dcfce7,color:#14532d
    classDef shutdown fill:#f1f5f9,color:#334155
    classDef delay    fill:#ede9fe,color:#3b0764

    class Off,Initialize,Idle startup
    class CoarseCooldown,FineCooldown cooldown
    class Overshoot,Settle settling
    class Baseline,Operating stable
    class Shutdown shutdown
    class Delay delay
```

### Fault Conditions

```mermaid
stateDiagram-v2
    direction LR

    state "Cooldown Phase" as COOLDOWN {
        CoarseCooldown
        FineCooldown
    }

    state "Approaching Setpoint" as SETTLING {
        Overshoot
        Settle
    }

    state "Stable Operation" as STABLE {
        Baseline
        Operating
    }

    COOLDOWN --> Fault : temp stall
    COOLDOWN --> Fault : too many backoffs
    SETTLING --> Fault : too many backoffs
    STABLE   --> Fault : too many backoffs
    Delay    --> Fault : too many backoffs

    Fault --> Idle       : clearFault()
    Fault --> Initialize : reinit()

    classDef cooldown fill:#ccfbf1,color:#134e4a
    classDef settling fill:#fef3c7,color:#78350f
    classDef stable   fill:#dcfce7,color:#14532d
    classDef delay    fill:#ede9fe,color:#3b0764
    classDef fault    fill:#fee2e2,stroke:#ef4444,color:#7f1d1d
    classDef startup  fill:#dbeafe,color:#1e3a5f

    class CoarseCooldown,FineCooldown cooldown
    class Overshoot,Settle settling
    class Baseline,Operating stable
    class Delay delay
    class Fault fault
    class Idle,Initialize startup
```

### Global Transitions

These originate from all non-Fault states and are omitted from the diagrams above.

| Trigger | Condition | To |
|---------|-----------|-----|
| `off()` | — | Off |
| RMS overvoltage | `amplifier RMS V > AMPLIFIER_MAX_VOLTAGE_VAC` | Fault |
| Low system voltage | `systemVoltage > 0` and `< MIN_SYSTEM_VOLTAGE_VDC` | Fault |
| State oscillation | Same two states alternate ≥ `FSM_OSCILLATION_MIN_CYCLES` times in window | Fault |
| `startDelay()` | — | Delay |

---

## Build Pipeline

The firmware build runs three pre-build scripts in order before PlatformIO compiles:

### 1. Protobuf compilation (scripts/compile_proto.py)

Compiles `proto/telemetry.proto` into Nanopb C stubs (`src/generated/telemetry.pb.c`, `include/generated/telemetry.pb.h`). Auto-installs the `google.protobuf` Python package if missing.

Skip with `SKIP_PROTO_BUILD=1 pio run`.

### 2. Dashboard build (scripts/build_dashboard.py)

Runs `npm ci` in `dashboard/`, generates protobufjs stubs (`npm run proto:build`), then builds the Vite SPA (`npm run build`) into `data/`.

Skip with `SKIP_DASHBOARD_BUILD=1 pio run`.

### 3. Web embedding (scripts/embed_web.py)

Embeds `data/*.html/css/js` as `PROGMEM const char[]` arrays in `include/web_content.h`. The SPA is served directly from flash — no filesystem needed.

The script also hashes the dashboard's own files (`index.html`, `app.js`, `style.css`) into a build ID. It stamps the ID into the page and the firmware reports it in telemetry as `firmware.dashboard_build`. An open dashboard reloads itself once when the board reports a different ID, so an OTA update that changed the dashboard shows up without a manual refresh; a firmware-only update keeps the ID and causes no reload.

### Quick firmware iteration

```bash
SKIP_DASHBOARD_BUILD=1 pio run          # firmware only, skip npm/vite
SKIP_DASHBOARD_BUILD=1 pio run -t upload  # build + flash
```

---

## Dependencies

### PlatformIO libraries (platformio.ini)

| Library | Purpose |
|---------|---------|
| `majicdesigns/MD_AD9833` | DDS waveform generator |
| `bblanchon/ArduinoJson` | JSON serialisation |
| `mathieucarbou/ESPAsyncWebServer` | Async HTTP + WebSocket server |
| `robtillaart/RunningAverage` | Running average utility |
| `jonblack/arduino-fsm` | Finite state machine |
| `robtillaart/INA239` | SPI power monitor |
| `kosme/arduinoFFT` | FFT for vibration frequency detection |
| `Adafruit_LSM6DS` (jhyland87 fork, via Git URL) | 6-DOF IMU driver |
| `nanopb/Nanopb` | Protobuf C encoder/decoder |
| `wollewald/ADS1220_WE` | 24-bit SPI ADC for the PT1000 RTD |

### Local libraries (lib/)

| Library | Purpose |
|---------|---------|
| `ACS37800` | Pololu-based ACS37800 driver with an SPI transport |

### Dashboard (dashboard/package.json)

| Package | Purpose |
|---------|---------|
| Preact | Lightweight UI framework |
| MUI (Material UI) | Component library |
| MUI X-Charts | Telemetry chart components |
| Vite | Build tooling |
| protobufjs | WebSocket telemetry decoding |

### Platform

```ini
platform = espressif32@5.3.0   ; Arduino Core 2.0.6 + IDF 4.4.x
board    = esp32-s3-devkitc-1-n32r16v
```

---

## Setup

### WiFi credentials

Credentials are set over the USB serial console and saved in NVS flash, so they
survive reboots and firmware updates. A board with nothing saved stays offline.

```text
show wifi networks             list the networks in range
set wifi network My Network    the name is the rest of the line, spaces included
<passphrase>                   asked for next; type "open" for a network without one
```

- The passphrase line is never echoed or logged, and scan results are printed to
  the serial port only, so neither shows in the dashboard's log panel. The
  dashboard's header network menu does show the network the board is joined to.
- `clear wifi network` erases the saved network. `disable wifi` / `enable wifi`
  switch the radio until reboot; `set wifi onboot off` keeps it off at boot.
- NVS is not encrypted: the passphrase is plaintext in flash, readable by anyone
  with physical access to the board.

### Passwords

The dashboard and the OTA update page each have their own password. Both are set
over the USB serial console only and saved in NVS flash.

| | Default | Set with | Protects | Login |
|---|---|---|---|---|
| Dashboard | none (open) | `set dashboard password` | the dashboard page, `/api/*` and the `/ws` WebSocket (telemetry and console commands) | login page and session cookie |
| OTA | `cryocooler123` | `set ota password` | `/ota` (the upload page and the upload itself) | HTTP digest, user `admin` |

- **The OTA password is currently switched off:** `OTA_REQUIRE_PASSWORD` in
  `include/config/config.h` is `false`, so `/ota` takes an upload from anyone on the
  network with no login. Set it to `true` and rebuild to require the OTA password
  again. `show passwords` says which it is.
- Each command asks for the password on the next line. That line is never echoed
  or logged. Passwords are 8-32 characters with no spaces.
- At the prompt, `none` removes the dashboard password and `default` restores the
  OTA default. `show passwords` shows which are set. **Change the OTA default.**

**Dashboard login.** With a password set, the board serves a login page. The
password is not sent: the page returns a keyed hash of a one-time value from the
board. A correct login gets a session cookie.

- Without "Remember me" the session lasts until the board reboots or the browser
  closes. With it, the session is saved in flash and lasts
  `DASHBOARD_REMEMBER_DAYS` (30) days, across reboots. The board stores only a
  hash of the session, and keeps up to four of each kind; a fifth replaces the oldest.
- The header's "Log out" button ends that browser's session. `clear dashboard logins`
  on the serial console ends all of them, as does changing or removing the password.
- Five wrong passwords in a row lock logins for 30 seconds.
- A dashboard session never unlocks `/ota`.
- Scripts can use digest instead: `curl --digest -u admin ... /api/telemetry`.
- Open the dashboard from the board itself (`http://cryocooler.local/` or its IP).
  The Vite dev server can't log in, so `npm run dev` only works against a board
  with no dashboard password.
- No board at hand: run `npm run dev` in `dashboard/` and open
  `http://localhost:5173/?mock`. The dev server then shows generated telemetry
  (`dashboard/src/utils/mockTelemetry.ts`) instead of connecting to a board.

**OTA.** `curl --digest -u admin ...`, or `OTA_PASSWORD=... bash scripts/ota-update.sh`.
While `OTA_REQUIRE_PASSWORD` is `false` no login is checked: use plain `curl -F ...`
with no `--digest -u` (digest sends an empty first request, which the board answers
with 400 "no data received"). The script reads the switch from `config.h` and leaves
the login out.

**Limits.** The connection is plain HTTP. Neither password crosses the network,
but the session cookie does, on every request: someone who can capture traffic on
your network can copy it and use the dashboard until it expires or you run
`clear dashboard logins`. Telemetry and firmware uploads are not encrypted. NVS is not
encrypted either, so both passwords are plaintext in flash.

### Key tuning parameters

All application-level constants live in `config.h`. Hardware pin assignments live in `pin_config.h`. Internal algorithm parameters live in `config_advanced.h`. None have hardware includes, so all are safe to include in native unit tests.

### Git hooks

Turn the hooks on once per clone:

```bash
git config core.hooksPath .githooks
```

`pre-commit` runs `scripts/check_config_usage.py`, which blocks a commit that leaves a
setting in `include/config/` that no code in `src/`, `include/` or `lib/` reads, whether
the setting is new or its last use was removed. Comments, strings and tests do not count
as use. To keep an unused setting, end its line with `// unused-ok: <reason>`. Run the
script without arguments to check the working tree.

It then runs the host unit tests (`pio test -e native`) and blocks the commit if one
fails. They need no board. The run is skipped when the commit stages nothing under
`src/`, `include/`, `lib/`, `test/`, `proto/` or `platformio.ini`. The tests run on the
working tree, so unstaged edits are included.

---

## Testing

Unit tests run on the host PC via PlatformIO's native environment:

```bash
pio test -e native
```

GitHub Actions runs the same command on every branch push (`.github/workflows/test.yml`).

Tests use a minimal Arduino stub (`test/test_native/stubs/`) that provides `millis()`, a `Print` class, and other shims. The state machine, serial command handler, and telemetry modules are compiled and exercised without hardware.

Embedded integration tests (requiring hardware) live in `test/test_embedded/` and run via:

```bash
pio test -e esp32s3
```

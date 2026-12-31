# Cryocooler State Machine

## Diagram

### Normal Operation Flow

`start()` selects the resume state from `tempK` and is valid from both **Off**
and **Idle**; only the Idle transitions are shown to reduce clutter.  `Delay`
is reachable from any non-Fault state via `startDelay()` — see
[Global Transitions](#global-transitions-any-state).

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

    Idle --> CoarseCooldown : start, temp ≥ 85 K
    Idle --> FineCooldown   : start, below 85 K
    Idle --> Overshoot      : start, below setpoint
    Idle --> Settle         : start, in band

    FineCooldown --> Overshoot : below setpoint
    FineCooldown --> Settle    : in band

    Settle --> Baseline : settle timer

    COOLDOWN --> Shutdown : stop
    SETTLING --> Shutdown : stop
    STABLE   --> Shutdown : stop
    Delay    --> Shutdown : stop
    Shutdown --> Idle     : shutdown timer

    Delay --> Idle           : timer → Idle
    Delay --> CoarseCooldown : timer → Coarse
```

### Fault Conditions

Three fault types — **RMS overvoltage**, **low system voltage**, and **state
oscillation** — fire from *any* non-Fault state and are listed in the
[Global Transitions](#global-transitions-any-state) table.  The diagram below
shows the state-specific faults; composite groupings match the normal-flow
diagram.

```mermaid
stateDiagram-v2
    direction TB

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
```

---

## Global Transitions (any state)

These transitions originate from all non-Fault states and are omitted from the
diagram above to keep it readable.

| Trigger | Condition | To | FaultReason |
|---|---|---|---|
| `off()` | — | Off | — |
| RMS overvoltage | `amplifier RMS V > AMPLIFIER_MAX_VOLTAGE` | Fault | `RmsOvervoltage` |
| Low system voltage | `systemVoltage > 0` and `systemVoltage < MIN_SYSTEM_VOLTAGE_VDC` | Fault | `LowSystemVoltage` |
| State oscillation | FSM alternates between same two states >= `FSM_OSCILLATION_MIN_CYCLES` times within `FSM_OSCILLATION_WINDOW_MS` | Fault | `StateOscillation` |
| `startDelay()` | — | Delay | — |

---

## State Reference

| State | Value | Relay | FAULT indicator | READY indicator | DAC target |
|---|:-:|---|---|---|---|
| Off | -1 | Bypass | Off | Off | 0 |
| Initialize | 0 | Bypass | Solid Amber | Solid Amber | 0 |
| Idle | 1 | Bypass | Solid Red | Off | 0 |
| CoarseCooldown | 2 | Bypass | Flash Fast Red | Off | proportional to temp |
| FineCooldown | 3 | Bypass | Flash Fast Red | Flash Slow Green | proportional to temp |
| Overshoot | 4 | Bypass | Flash Fast Red | Flash Fast Green | 0 |
| Settle | 5 | **Normal** | Flash Fast Red | Flash Fast Green | 0 |
| Baseline | 6 | **Normal** | Off | Solid Green | 0 |
| Operating | 7 | **Normal** | Off | Solid Green | 0 |
| Shutdown | 8 | Bypass | Off | Off | ramping to 0 (fast) |
| Delay | 9 | Bypass | Solid Amber | Solid Amber | 0 |
| Fault | 127 | Bypass + **Alarm** | Flash Fast Red | Off | 0 |

The DAC target is computed proportional to how far `tempK` has dropped from
`AMBIENT_START_K` toward `SETPOINT_K`, less the accumulated overstroke backoff
(see Behavioural Notes), and is only non-zero during
CoarseCooldown and FineCooldown.  The amplifier ramps toward the target each
tick; Shutdown uses a faster ramp rate via `amplifier::rampTowardShutdown()`
(full scale to 0 in `AMPLIFIER_SHUTDOWN_RAMP_MS`). The same ramp brings the output
to 0 in a stopped state once a manual `set vout` level is released (`set vout auto`,
`stop` or `off`).

---

## Fault Reference

| FaultReason | Value | Trigger | Originating states |
|---|:-:|---|---|
| RmsOvervoltage | 1 | `amplifier::getLastRmsVoltage() > AMPLIFIER_MAX_VOLTAGE` | Any non-Fault |
| TemperatureStall | 2 | Stall-detect window expired without sufficient temp drop | CoarseCooldown, FineCooldown |
| TooManyBackoffs | 3 | `backoffCount >= BACKOFF_MAX_COUNT` | All running states |
| LowSystemVoltage | 4 | `systemVoltage < MIN_SYSTEM_VOLTAGE_VDC` (0.0 ignored) | Any non-Fault |
| StateOscillation | 5 | FSM oscillation detector fired | Any non-Fault |
| SensorFault | 6 | `cold_head::hasSensorFault()`, or the amplifier RMS voltage / current reading is missing (NaN) | All running states |

Fault is a **terminal state**. The only exits are `clearFault()` to Idle and
`reinit()` to Initialize. Both paths reset `faultReason`, `backoffCount`, and
`backoffDacOffset`.

---

## Behavioural Notes

**Power-up** — `setup()` calls `reinit(State::Off)`: the machine passes
through Initialize (control modules initialised, amber for
`INDICATOR_INIT_AMBER_MS`) and then comes up in **Off** with both indicators
off.  It never starts cooling on its own; the operator sends `start`.  A
runtime `reinit()` still ends in Idle.  The fault checks are the same in
Off, Initialize and Idle, so a fault present at power-up is still raised.

**Resume after reset** — `RESUME_AFTER_RESET` in `config.h` (default `false`).
When `true`, `run_resume` keeps a "was running" record in NVS flash and, at the
next power-up, calls `start(tempC)` from Off by itself. All of these must hold:

- the record is set: the system was running, and was not stopped, turned off or
  faulted before the reset (a low-supply-voltage fault on its own keeps the
  record, because that is how a power cut looks just before the reset);
- the reset reason is power-on or brown-out, not a crash, watchdog, `reboot`
  or OTA restart;
- the machine reached Off with no fault, `cold_head::hasValidTemp()` is true
  and the cooling, amplifier and cold-head modules are initialised, within
  `RESUME_AFTER_RESET_TIMEOUT_MS` (30 s).

The record is cleared as it is read, so one power cut gives at most one
restart. With the setting `false` nothing is written and power-up always ends
in Off.

**start() resume logic** — The starting state is chosen from the current
cold-stage temperature so the system resumes correctly after a power cycle
without triggering spurious stall faults.  `start()` is valid from both Off
and Idle with identical temperature-based branching.

**Settle timer** — The timer only advances while the temperature is inside the
setpoint band (`SETPOINT_K +/- SETPOINT_TOLERANCE_K`).  Any excursion out of
band resets the timer to zero; the full `SETTLE_DURATION_MS` must elapse
continuously in-band before the transition to Baseline fires.

**Overstroke backoff** — Two independent detectors raise an overstroke event,
and `main.cpp` ORs them into `update()`'s `overstroke` argument:

- **IMU tap** (`imu::hasOverstroke()`): the LSM6DSOX single-tap interrupt on
  INT1 (2 g) sees the piston hitting its stop.  The accelerometer runs at
  3333 Hz so the tap detector sees impact vibration up to about 1.67 kHz.
- **Electrical** (`amplifier::hasElectricalOverstroke()`): the amplifier
  module estimates the motor back-EMF from the ACS37800 readings
  (`include/back_emf.h`).  With the current as phase reference,
  `E = (P/I - I*R) + j(Q/I - I*w*L)`, using `MOTOR_COIL_RESISTANCE_OHM` and
  `MOTOR_COIL_INDUCTANCE_H`; the sign of Q comes from the chip's POSANGLE bit.
  At a fixed drive frequency `|E|` is proportional to piston stroke.  The
  estimate is smoothed over `BACK_EMF_SMOOTHING_MS` and is not reported below
  `BACK_EMF_MIN_CURRENT_A`.  Two checks can trip, at most once per
  `BACK_EMF_HOLDOFF_MS`:
  - smoothed `|E|` above `BACK_EMF_LIMIT_VRMS`;
  - load impedance `V / I` falling more than
    `BACK_EMF_IMPEDANCE_DROP_FRACTION` below its slow baseline (a piston that
    hits its stop loses velocity, so back-EMF and impedance drop suddenly).

  **Both thresholds are 0 (off) in `config.h` until they are set from measured
  runs**; the estimate is still reported as `amplifier.back_emf_v`.  The serial
  command `set bemf limit <V>` applies a temporary limit that can only tighten
  the check, for testing the trip at a safe drive level.

Each event, while running, increments `backoffCount`, steps the DAC down by
`BACKOFF_DAC_STEP` at once, and lowers the cooldown drive target by the
accumulated `backoffDacOffset`.  Events less than `BACKOFF_MIN_INTERVAL_MS`
(200 ms) after the last one count once.  Like the OEM controller's back-off
counter (US6098409 FIG 5C, `docs/oem-controller/analysis/OVERSTROKE.md`), the
offset holds for `BACKOFF_HOLD_MS` (30 s) after the last event, then decays
with time constant `BACKOFF_DECAY_TAU_MS` (10 s), so the drive recovers once
overstrokes stop.  `backoffCount` does not decay: at `BACKOFF_MAX_COUNT` events
since `start()` the `TooManyBackoffs` fault is raised.  The offset and counter
both reset on `start()`, `clearFault()` and `reinit()`.

**Delay state** — A generic timed hold reachable from any non-Fault state via
`startDelay(nowMs, durationMs, nextState)`.  The destination is either Idle or
CoarseCooldown; any other value defaults to Idle.  `stop()` can interrupt a
pending delay.

**Fault is terminal** — The only exits are `clearFault()` to Idle and
`reinit()` to Initialize.  Both reset `faultReason`, `backoffCount`, and
`backoffDacOffset`; `reinit()` additionally re-runs all hardware module inits
via the registered `onInitializeCallback`.

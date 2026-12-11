# Power Management Service

Product-specific power management for AirGradient Go. Handles BMS status
polling, battery monitoring, sleep cycle management, RTC state persistence,
and shutdown. Called synchronously by the orchestrator and GoApp boot paths —
no independent task.

[Orchestrator](orchestrator.md) owns application shutdown and service teardown.
[Hardware Initialization](hardware_init.md) owns boot composition and wake-path
sequencing. This document explains the power policy and hardware constraints
those callers rely on.

For AGo, the power service also manages:

- **Session-armed PMID:** `EN_OTG` is armed once during `BQ25629Bms::init()`
  and held for the lifetime of the session. The chip handles buck↔boost
  transitions autonomously on VBUS plug/unplug. `set_pm_power()` drives only
  the EN_PM GPIO for SPS30 I2C bus isolation, never `EN_OTG`. See ["Why PMID is session-armed"](#why-pmid-is-session-armed)
  below for the cell-OCP rationale
- **EDV (over-discharge) trip:** requests ship mode
  (`ShipModeRequest::OverDischarge`) when cell voltage stays below 2.9 V
  for 3 consecutive polls while on battery. The orchestrator's `shutdown()`
  paints `Screen::ShutdownDischarge` before requesting ship mode
- **Battery-temperature protection:** charging is allowed from 0 °C through
  45 °C. After a temperature or invalid-NTC block, charging resumes only from
  2 °C through 43 °C. Discharging is allowed from -10 °C through 60 °C;
  temperatures outside that range request the corresponding
  `ShipModeRequest::UnderTemperature` or `ShipModeRequest::OverTemperature`.
  An invalid NTC reading disables charging only and does not request shutdown
- **Charge completion:** the charger terminates and recharges autonomously on
  V1 and V2. Fuel-gauge percentage and FC do not disable charging
- **BMS watchdog wrapper:** `set_watchdog_timeout_ms()` forwards to the
  HAL without adding policy

## Files

| File | Purpose |
|---|---|
| [`go_power.h`](../main/go_power.h) | `PowerSnapshot`, `PowerService`, configuration, and constants |
| [`go_power.cpp`](../main/go_power.cpp) | BMS polling, sleep entry, RTC state, wake-cause helpers |
| [`go_app.cpp`](../main/go_app.cpp) | Charging-only, timer, button-wake, and interactive boot paths |

## Dependencies

| Dependency | Component | Usage |
|---|---|---|
| `BmsDevice` | `airgradient-bms` (HAL) | BMS telemetry, status, battery %, watchdog reset, PMID, charging, ship mode |
| `FuelGaugeDevice` | `airgradient-bms` (HAL) | Optional fuel gauge runtime polling. Attached via `set_fuel_gauge()` |
| `gpio::Hal` | `airgradient-gpio` | Configure GPIO wake sources and read button levels |
| `watchdog` | `airgradient-watchdog` | Initialize and feed the external watchdog |
| `go_types.h` | product | `RtcAppState`, `WakeCause`, `LockState` |
| `go_settings.h` | product | `GoSettings` for interval-based sleep decisions |
| `esp_sleep.h` | ESP-IDF | `esp_sleep_*` functions (deep and light sleep) |

## PowerSnapshot Fields

`PowerSnapshot` aggregates charger and fuel-gauge data for the orchestrator and
display. Measurements default to invalid sentinels; flags use safe defaults and
charging state starts as `Unknown`. The table covers normal runtime fields;
factory-learning fields are described [below](#fuel-gauge-learning-surface).

| Field | Type | Sentinel | Description |
|---|---|---|---|
| `battery_voltage` | `float` | `-1.0f` | Battery voltage (V) from ADC |
| `charging_voltage` | `float` | `-1.0f` | Charging/bus voltage (V) from ADC |
| `battery_percentage` | `float` | `-1.0f` | Canonical SOC (0--100%). Source depends on `battery_percent_source` |
| `charging_status` | `BmsChargingState` | `Unknown` | Enumerated charging state |
| `critical` | `bool` | `false` | Set when `battery_percentage` is valid and below `BATTERY_CRITICAL_PERCENT` (5 %) |
| `charger_status` | `BmsStatus` | all defaults | Full charger status: power source, regulation flags, fault flags |
| `telemetry` | `BmsTelemetry` | all invalid | Full ADC telemetry: currents, system/PMID voltages, thermistor, die and battery temperature |
| `battery_percent_source` | `BatteryPercentSource` | `Unknown` | Where `battery_percentage` came from: `FuelGauge` or `BatteryCharger` |
| `fg_soc_percent` | `uint8_t` | `255` | FG SOC (0--100%) when a ready fuel gauge is attached |
| `fg_voltage_mv` | `uint16_t` | `UINT16_MAX` | FG battery terminal voltage (mV) |
| `fg_current_ma` | `int16_t` | `INT16_MIN` | FG average current (signed mA) |
| `fg_power_mw` | `int16_t` | `INT16_MIN` | FG average power (signed mW) |
| `fg_remaining_capacity_mah` | `uint16_t` | `UINT16_MAX` | FG remaining capacity (mAh) |
| `fg_full_charge_capacity_mah` | `uint16_t` | `UINT16_MAX` | FG full charge capacity (mAh) |
| `fg_internal_temperature_c` | `float` | `-273.16` | FG die temperature (C) |
| `fg_flags` | `uint16_t` | `0` | Normalized FG flags (decoded via `FgFlags::FC`, `CHG`, `DSG`, etc.) |
| `ship_mode_request` | `ShipModeRequest` | `None` | Non-`None` when a safety trip requires warning and ship mode: `OverDischarge`, `OverTemperature`, or `UnderTemperature`. Invalid NTC alone never sets this field |

### SOC Source Preference

`poll_bms()` prefers the fuel gauge SOC when available:

1. If an FG is attached (`_fg != nullptr && _fg->ready()`) and
   `read_soc_percent()` succeeds: `battery_percentage` comes from the FG,
   `battery_percent_source = FuelGauge`
2. Otherwise, a successful charger percentage read supplies the BQ25629
   voltage-curve estimate and sets `battery_percent_source = BatteryCharger`.
3. If neither source succeeds, percentage stays invalid and its source stays
   `Unknown`. An unavailable charger does not prevent independent gauge reads.

FG telemetry fields are read independently. A partial FG read failure blanks
only the failed field; the remaining FG fields populate normally.

### Logging

`poll_bms()` emits three log lines per poll via `_log_poll_snapshot()`:

1. **Charger status** — percentage, source, voltages, critical flag,
   charging state, power source, regulation/fault flags
2. **BQ25629 ADC telemetry** — input/battery current, system/PMID voltage,
   thermistor, die/battery temperature
3. **FG telemetry** (when FG attached and ready) — SOC, voltage,
   current, power, remaining/full capacity, internal temperature, decoded
   flags (`FgFlags::FC|CHG|DSG|...`), thermal charge-off state. ITPOR
   flag triggers a separate `AG_LOGW`

### FG Flag Decode

`FgFlags` (in `bms_types.h`) uses the BQ27427 bit layout below. V2's BQ27742
driver maps only `DSG`, `CHG`, and `FC` into this shared layout; its raw register
bits must not be interpreted with this table.

| Flag | Bit | Description |
|---|---|---|
| `DSG` | 0 | Discharging |
| `BAT_DET` | 3 | Battery detected |
| `CFGUP` | 4 | Config update mode active |
| `ITPOR` | 5 | Gauge POR / reset detected |
| `OCVTAKEN` | 7 | OCV measurement taken |
| `CHG` | 8 | Charge condition |
| `FC` | 9 | Full Charge |

## Critical Battery Threshold

`BATTERY_CRITICAL_PERCENT` is a fixed 5% threshold for the snapshot's `critical`
flag. A valid percentage below it sets the flag; invalid percentage does not.
The flag itself does not trigger a warning or shutdown in the current
orchestrator. Protective shutdown uses `ship_mode_request`, set by the voltage
and temperature checks in `poll_bms()`.

The voltage check requires valid battery voltage below `EDV_SHIP_THRESHOLD_V`
(2.9 V) for `EDV_SHIP_DEBOUNCE_SAMPLES` (3) consecutive full polls with confirmed
battery operation (`None` or `OtgMode`). A failed read, invalid voltage,
external input, or a reading at or above the threshold resets the counter.
Temperature trips do not use this debounce and take precedence if both checks
request shutdown in the same poll.

## PowerService Config

Passed to the constructor; provides pin assignments and the deep-sleep
threshold:

| Field | Type | Default | Description |
|---|---|---|---|
| `pin_wake_button_power` | `int` | — | GPIO number for Button Power deep-sleep wake |
| `pin_wake_button_boot` | `int` | — | GPIO number for Button Boot deep-sleep wake (`-1` on ESP32-C5 — GPIO28 is not RTC-capable) |
| `pin_ext_wdt` | `int` | `-1` | External watchdog GPIO (`-1` = disabled); pulsed HIGH 20 ms on reset |
| `deep_sleep_threshold_ms` | `int` | `5000` | Minimum sleep duration (ms) to bother entering deep sleep; shorter remaining sleep durations stay awake. AGo sets this to `5000` |
| `pin_pm_power` | `int` | `-1` | SPS30 bus-enable pin on the selected backend (`-1` = disabled) |
| `pm_gpio` | `const gpio::Hal *` | `nullptr` | Borrowed PM backend; null uses native GPIO |
| `sensor_hold_max_sleep_ms` | `uint32_t` | `20000` | Maximum sleep duration (ms) for keeping the SPS30 measuring with EN_PM held LOW. Longer sleeps use the SPS30 sleep command |
| `pm_sleep_threshold_ms` | `uint32_t` | `20000` | Minimum time remaining (ms) before the next measurement to sleep PM while the MCU is awake. Accounts for ~10 s warmup plus minimum off-time |

### Board-Specific Wiring

V1 controls EN_PM through GPIO26; V2 uses TCA6408A P1. Both are active-low
and isolate the SPS30 I2C bus, not its power rail. V2 initializes P1 directly
LOW; subsequent changes use `pm_gpio` in task context.

Charger settings are selected in `GoHardwareBoard::init_bms()`:

| Parameter | V1 | V2 |
|---|---|---|
| Charge voltage | 4,200 mV | 4,200 mV |
| Charge current request | 500 mA | 520 mA |
| Termination current | 15 mA | 50 mA |

The charger's 40 mA charge-current steps round V1's request down to 480 mA;
V2's 520 mA is exact. V2 uses the 2600 mAh cell's standard 0.2C charge rate
and rounds its 52 mA end-of-charge specification to a 50 mA setting.
V1's explicit 15 mA termination setting preserves its previous programmed
threshold, which resulted from an encoding error in the old 20 mA request.

The board also supplies explicit BQ25629 battery-temperature conversion values:

| Parameter | V1 | V2 |
|---|---|---|
| Pull-up resistance | 4,120 Ω | 5,230 Ω |
| Pull-down resistance | 17,330 Ω | 30,100 Ω |
| Thermistor resistance at 25 °C | 10,000 Ω | 10,000 Ω |
| Beta | 3,950 K | 3,380 K |

These values affect reported battery temperature and firmware thermal policy;
they do not change the charger's hardware JEITA configuration.

## Sleep Type Selection

`decide_sleep(settings, lock_state, tracking, awake_ms, wifi_fallback)` is pure
logic (host-testable). It returns `SleepDecision {type, duration_ms}`:

```mermaid
flowchart TD
    Policy{Idle and Wi-Fi off or in fallback?} -->|No| Awake[Return None]
    Policy -->|Yes| Locked{Locked?}
    Locked -->|No| Awake
    Locked -->|Yes| Remaining[Subtract awake time from Idle interval]
    Remaining --> Threshold{At least deep-sleep threshold remains?}
    Threshold -->|No| Awake
    Threshold -->|Yes| Deep[Return Deep with remaining duration]
```

The Idle interval accepts 300–3600 seconds and defaults to 300. Subtracting awake
time keeps the total cycle aligned with the interval when enough time remains.
The orchestrator additionally gates sleep on BLE, setup, measurement, cleanup,
and other active work; see [sleep entry](orchestrator.md#sleep-cycle).

## GPS Sleep and System Reset

Receiver power is independent of MCU sleep. After onboarding, inactive GPS
sleeps for the active measurement interval. Explicit Tracking start can request `PowerService::request_system_power_reset()` if more
than one minute of receiver sleep remains. The one-shot start intent produces a
silent boot and a new tracking session. See the authoritative
[GPS policy](gps_service.md#sleep-policy) and
[tracking restart flow](gps_service.md#starting-tracking-while-gps-sleeps).

## Sleep Entry

`enter_sleep(sleep_duration_ms)` first disables the charger ADC, logging failure.
Charging and power-path configuration remain active. BMS initialization or a
later telemetry read re-enables conversions after wake.

The remaining steps run when `decide_sleep()` returns `Deep`:

1. If `should_hold_pm_sensor(sleep_duration_ms)` is true (sleep < `sensor_hold_max_sleep_ms`
   and `pin_pm_power >= 0`):
   - V1 latches the native output with `gpio_hold_en(pin_pm_power)`; the
     ESP32-C5 hold persists through deep sleep
   - V2 retains the expander output level without ESP32 GPIO hold calls
   - The existing bus-enable level is retained; the fan stays running only if
     the caller left PM measuring
2. Calls `configure_wake_sources(sleep_duration_ms)`:
   - Timer: `esp_sleep_enable_timer_wakeup()` (µs)
   - Buttons: `esp_sleep_enable_ext1_wakeup()` with a combined bitmask for
     both button pins (ESP32-C5 target uses EXT1; no EXT0 support on this chip)
3. Calls `esp_deep_sleep_start()` — does **not** return.

The caller must set `RtcAppFlag::SensorsWarm` using `set_flag()` from PM's actual
state and the hold decision, then call `save_state()` **before** `enter_sleep()`. A fast-path
cycle that already attempted PM sleep saves `SensorsWarm=false`, even if the
final remaining sleep falls below the hold threshold.
The orchestrator waits for PM sleep or preparation to finish before teardown.
Ready PM can be kept measuring for a short sleep with `sleep_pm=false` and
`SensorsWarm=true`; otherwise it receives the sleep command and saves a cold
state. PM that is already asleep also uses `sleep_pm=false`, avoiding another
command through its isolated bus, but always saves `SensorsWarm=false`.
Orchestrator preparation stops the gas heater and input processing. CAP1203
sensing stays active; touch is not a deep-sleep wake source. Timer fast paths
manage gas directly and leave touch unchanged.

### Retained Uptime

The shared `airgradient-common` retained uptime utility stores one
invalid-sentinel-initialized start timestamp in RTC data. `GoApp::run()`
initializes it before boot-path selection. The ESP32-C5 retained monotonic clock
continues through intentional deep sleep, so the reported completed-minute
uptime includes both awake and deep-sleep time without a per-sleep checkpoint or
accumulation of requested sleep durations.

Deep sleep preserves the start timestamp. Power-on, software, OTA, panic,
watchdog, brownout, and other non-deep-sleep resets reload its invalid
initializer and begin a new session. Uptime is not part of `RtcAppState`, and
`PowerService` does not update it during sleep entry.

## Charging-Only Light Sleep

`GoApp::run_charging_only()` keeps the application off while external power is
present. After boot detection initializes the charger, the runner initializes
the fuel gauge, disables PM power, paints `ShutdownCharging` or `ShutdownCharged`
from the boot-detection status, stops the display
worker, and puts the panel to sleep. Each iteration feeds the external watchdog
from the main CPU and calls `enter_light_sleep(2000)`. The LP-core watchdog
feeder is not started, and the charger is not reinitialized on each poll.

`enter_light_sleep()` uses the existing timer and EXT1 button-mask wake setup.
After waking, it disables those wake sources and restores the button pins from
RTC to digital GPIO mode. It returns true for a button wake or a held power
button. If light-sleep entry fails, it logs the error and delays for the
requested interval before returning.

A button result restarts the ESP; software reset bypasses charging-only
detection and enters normal startup. Otherwise, `poll_status()` checks external
input. Failed or invalid status reads leave the charging page in place and
retry on the next iteration. A valid reading without external input triggers
a full `ShutdownUser` refresh, puts the panel to sleep, and calls `shutdown()`.
There is no cable or button recheck after the refresh, so reconnecting during
that refresh does not cancel shutdown.

`NotCharging` or `ChargeTerminationDone` selects "Battery Full" with a filled-battery icon.
Active charging selects "Charging" with a battery-and-bolt icon. The display
refreshes only when the selected page changes and sleeps afterward. This follows
the Home plug-icon condition for known charger states, without checking fuel-gauge
percentage or FC. "Battery Full" therefore also covers inhibited charging; it
is a display policy, not proof of charge completion. Unknown charging state and
failed reads retain the current page. At startup, Charging is the default when
the charging state is unknown. This loop uses status
polling only; `poll_bms()` firmware temperature and voltage protection checks do
not run here. Charger-chip protections and charge termination remain active.
User-requested shutdown with USB attached also enters this boot path through
the one-shot RTC request described under [Shutdown](#shutdown-qon--ship-mode).

## PM Sensor Warm-Hold

For short deep sleeps (< `sensor_hold_max_sleep_ms`, default 20 s), PM that is
ready can keep measuring with its bus-enable signal LOW: V1 uses native `gpio_hold_en()`, while V2
retains the expander output latch. The fan keeps spinning and the sensor
stays in measurement mode. An already-asleep PM sensor stays cold even when
the remaining MCU sleep duration is below this threshold.

On the next timer wake the fast path reads
`state.has_flag(RtcAppFlag::SensorsWarm)`:

| `SensorsWarm` | Behavior |
|---|---|
| `true` | Release the native GPIO hold on V1, then reattach SPS30 without resetting on either board; skip PM warmup |
| `false` | Reset/start SPS30 and allow PM warmup (default 10 s), overlapping gas conditioning |

The same warm flag lets SCD4x reattach to periodic measurement retained across
deep sleep. When an unread sample is ready, the driver skips wake, stop,
reinitialization, and start commands. If retained state cannot be confirmed,
the driver performs clean initialization. The fast path does not add a CO2
readiness wait. S12 requires no special handling, and
STCC4 already detects retained continuous measurement during initialization.

For sleeps ≥ 20 s, active PM receives SPS30's sleep command; already-asleep PM
needs no further command. The app prepares PM again
on wake. Gas conditioning still runs on warm PM wakes because its heater was
turned off before sleep. See [Fast-Path Boot](hardware_init.md#fast-path-boot-goappexecute_fast_path)
for acquisition timing.

`should_hold_pm_sensor(duration_ms)` is pure logic (testable on host):

```cpp
return pin_pm_power >= 0 && duration_ms < sensor_hold_max_sleep_ms;
```

`release_sleep_gpio_holds(pin_pm_power)` is called only on V1 in the
boot path **after** `init_buses()` has configured the pin and selected LOW.
While the hold is active the pad retains its latched level; the GPIO driver
writes the new output configuration to registers underneath. Releasing the
hold then connects the SPS30 bus without interrupting a retained LOW level.

## PM Sensor Sleep

PM power cycling is independent of MCU sleep eligibility. The SPS30 PM sensor
can otherwise run for long periods between measurements, drawing 45–65 mA
of continuous fan current. When the
time remaining until the next scheduled measurement is at or above
`pm_sleep_threshold_ms` (default 20 s), the
orchestrator puts an idle SPS30 with no active hold into its native **Sleep**
mode (`0x1001`) between measurements, then isolates it from the I2C bus via
`set_pm_power(false)`. This also applies with Wi-Fi off and Auto Lock off:
the MCU remains available for interaction while PM sleeps between readings.

### Cycle

```mermaid
stateDiagram-v2
    Ready --> Sleeping: Sleep eligible after result or hold ends
    Sleeping --> Asleep: PmSensorAsleep, isolate bus
    Asleep --> Preparing: Pre-wake or refresh, connect bus and prepare
    Preparing --> Ready: PmPrepared after wake and warmup
    Ready --> Ready: Measurement requested and completed
```

The producer reports `PmPreparationStarted` before `pm_wake()` and schedules
PM-only discard reads in its task loop during warmup (about 10 s by default).
Gas-index sampling continues during this preparation. `PmPrepared` reports
completion; the orchestrator waits for it before requesting a refresh
measurement. Startup still uses blocking warmup to condition the gas sensor
before enabling the sampler. Preparation completion does not guarantee a valid
reading; normal field validation still applies.

### Eligibility

The orchestrator checks PM sleep eligibility at each decision point. After a result,
the argument is the remaining time to the regular deadline, clamped to zero
when overdue:

```cpp
should_sleep_pm_sensor(remaining_ms)
```

A manual refresh does not move that deadline. When the next scheduled reading
is close, PM stays ready rather than sleeping and needing another warmup.
Interval-policy checks use the configured interval when deciding whether PM
should sleep. PM must be ready, with no measurement or refresh pending, no
Peripheral Test active, and no [BLE refresh hold](#ble-refresh-hold).
PM operation state prevents duplicate sleep or preparation
requests. A completed sleep stays in force until preparation is needed; MCU
sleep eligibility alone does not wake PM.

Peripheral Test holds PM awake from entry through its summary and waits for
preparation before reading. Sleep resumes after exit when no read is pending
and the remaining time permits it. A sweep already running at exit retains PM
until `SensorTestDone`. The saved measurement interval is unchanged. See
[Hardware Test](hardware_test.md#peripheral-test).

### BLE Refresh Hold

An accepted Idle BLE refresh on V1 or V2 keeps PM awake for repeated app
readings. The hold starts or restarts when the command is accepted, so warmup
consumes part of its duration. It is separate from the normal PM sleep threshold:

| Symbol | Default | Purpose |
|---|---|---|
| `BLE_REFRESH_PM_HOLD_MS` | `30000` | Hold PM awake from the latest accepted BLE refresh |

Measurement completion, scheduled readings, and physical shakes do not change
the hold deadline. Rejected commands leave it untouched. While the hold is
active, neither measurement completion nor interval changes put PM to sleep.
The regular measurement and pre-wake deadlines remain in force.

Expiry disarms the hold and checks normal PM sleep eligibility. A pending
refresh or in-flight read can finish; a nearby scheduled deadline can also
keep PM awake. The hold is therefore not a promise to stop the fan exactly
30 seconds after every request.

Disconnect, BLE teardown, leaving Idle, or pausing sensing for provisioning or
OTA clears the hold and cancels the BLE request. Scheduled and physical-shake
work retain their normal lifecycle. If cancellation leaves PM warming without
work to serve, preparation completion rechecks sleep eligibility. See
[BLE Refresh](orchestrator.md#ble-refresh) for orchestration and the
[client reference](../go_ble_client.md#refresh-live-readings) for app behavior.

### Pre-Wake Scheduling

While the MCU is awake and sensitive services are not paused, an asleep PM
sensor retains its preparation deadline: one `CONFIG_SENSOR_WARMUP_DURATION_MS`
before the next scheduled measurement. Both the event-loop timeout and timer
execution use this condition. `pm_sleep_threshold_ms` governs PM sleep entry,
not the wake schedule of a sensor already asleep. Wi-Fi policy governs MCU sleep.

For example, disabling Wi-Fi can permit MCU sleep while BLE still keeps the
MCU awake. PM preparation continues at its existing deadline so the next
measurement can proceed after `PmPrepared`; the interval is unchanged. If the
MCU enters deep sleep first, the [boot/wake path](hardware_init.md#boot-path-selection)
takes over sensor preparation. The orchestrator checks MCU sleep eligibility
at the start of each [event-loop iteration](orchestrator.md#event-loop).

### Edge Cases

| Scenario | Handling |
|---|---|
| **Unlock** | Display shows cached data; PM wakes at the next pre-wake timer |
| **Interval shortened below threshold** | Prepare an asleep sensor; a sleeping sensor is prepared after `PmSensorAsleep` |
| **Interval lengthened above threshold** | Request sleep when PM is ready, no read or refresh is pending, Peripheral Test is inactive, and no BLE refresh hold is active |
| **Tracking transition** | Runtime reconciliation prepares PM and requests a measurement at the new cadence |
| **Shake while PM asleep or preparing** | Prepare if asleep, then request the refresh after `PmPrepared` |
| **Shake while PM sleep is in progress** | Wait for `PmSensorAsleep`, then prepare and measure |
| **Refresh completes near the regular deadline** | Keep PM awake when the remaining time is below the existing sleep threshold |

### Methods

`should_sleep_pm_sensor(measure_interval_ms)` is pure logic (testable on
host):

```cpp
return pin_pm_power >= 0 && measure_interval_ms >= pm_sleep_threshold_ms;
```

`set_pm_power(on)` drives only the EN_PM GPIO. No-op when
`pin_pm_power < 0`. EN_PM isolates the SPS30 I2C bus. The SPS30 Sleep command
stops the fan; the GPIO does not switch sensor power.

- `set_pm_power(true)` — drives LOW (`PM_POWER_ON_LEVEL`) to connect the bus
- `set_pm_power(false)` — drives HIGH (`PM_POWER_OFF_LEVEL`) to isolate the bus

PM sleep/wake themselves are owned by the sensor producer:
`request_pm_sleep()` sleeps the SPS30 and posts `PmSensorAsleep` (the
orchestrator then isolates the bus); `request_prepare()` wakes + warms.

`EN_OTG` is **not** touched by `set_pm_power`. It is armed once during
`BQ25629Bms::init()` and the chip handles buck↔boost transitions
autonomously (VBUS present → buck pass-through with `EN_OTG` masked
internally; VBUS absent → boost runs to drive PMID = 5 V from VBAT).

### Why PMID Is Session-Armed

An earlier implementation toggled `EN_OTG` on every PM measurement cycle
to save ~220 µA quiescent on battery when PM was off. This was reverted
because each boost cold-start charges the PMID output capacitance from
~VBAT to 5.1 V with an inrush spike that can exceed 1S cell-protection
OCP. When the cell protection FET opens, VBAT collapses, VSYS collapses,
and the ESP32 fully depowers — observed as `reset_reason=1` (POWERON)
because the brownout detector's RTC-domain latch is wiped along with
everything else. The failure was stochastic per boost cold-start and
correlated with cold-start count rather than SOC or instantaneous load.

The trade is ~220 µA of additional quiescent draw on battery (when PM is
idle) in exchange for indefinite uptime relative to this failure mode.
See [`BQ25629Bms::init()`](../../../components/airgradient-bms/drivers/bq25629/bq25629_bms.cpp)
for the one-shot sequence (HIZ off → TS check on → VOTG=5100 →
EN_BYPASS_OTG=0 → EN_OTG=1 → settle → register-readback verify).

The `BmsDevice::set_pmid_enabled()` HAL primitive is retained for
fault recovery. Normal measurement scheduling uses sensor sleep and bus
isolation rather than toggling the boost supply.

### PMID and Sensor Recovery

Recovery has two distinct triggers in
[`go_power.cpp`](../main/go_power.cpp):

- **Measured rail collapse:** `poll_bms()` calls `rekick_pmid_if_collapsed()`
  only after successful status and telemetry reads. With battery operation
  (`None` or `OtgMode`) and valid PMID below `PMID_HEALTHY_MIN_MV` (4500 mV), it
  disables boost, waits `PMID_REKICK_OFF_MS` (15 ms), and re-enables it.
  `ensure_pmid_healthy()` reads fresh status/telemetry for the same check when
  the orchestrator observes a charging or power-source transition.
- **Persistent invalid PM2.5:** the orchestrator checks failure duration on
  each sensor result. After `PM_RECOVERY_TIMEOUT_MS` (30 s), it calls
  `recover_pm_sensor()`: isolate the bus, disable boost for `PM_RECOVER_OFF_MS`
  (50 ms), re-enable boost, wait `PM_RECOVER_SETTLE_MS` (100 ms), and reconnect
  the bus. The orchestrator then requests PM preparation again. A valid PM2.5
  result resets the failure timer.

The measured-rail path skips external input and unavailable readings. The
persistent-sensor path requires a configured PM pin and charger, but has no
power-source gate. Neither path verifies rail recovery after its writes;
subsequent telemetry and measurements show whether recovery worked. Recovery
is attempted at those call sites, not by an independent retry task.

`poll_bms(bool pm_invalid_hint)` still accepts the caller's hint, but the current
implementation does not use it and does not call `resync_pmid()`.

## Wake Cause Mapping

`get_wake_cause()` maps `esp_sleep_get_wakeup_cause()` to `WakeCause`:

| ESP-IDF cause | `WakeCause` |
|---|---|
| `ESP_SLEEP_WAKEUP_TIMER` | `Timer` |
| `ESP_SLEEP_WAKEUP_EXT0/EXT1/GPIO` | `Button` |
| `ESP_SLEEP_WAKEUP_UNDEFINED` (including software reset) | `PowerOn` |

## Boot Path Routing

`GoApp::run()` selects the boot path via the pure function
`select_boot_path(cause, state, charging_only_eligible)`:

### Charging-Only Boot

After the active factory-learning check, `detect_charging_only_boot()` requires
`is_power_on_reset()` (`esp_reset_reason() == ESP_RST_POWERON`) and a valid BMS
status showing external input. Charge completion does not affect eligibility,
and button state is not checked. Software resets and ordinary deep-sleep wakes
bypass the probe. A one-shot RTC shutdown request allows the probe on its timer
wake and selects `ChargingOnly` even if the input cannot be confirmed. Otherwise,
a true detection result selects `ChargingOnly` before the other boot rules;
see [Hardware Init](hardware_init.md#boot-path-selection) for retry behavior.

Charging-only boot prepares inactive GPS for interval sleep. A pending tracking
start is consumed by the next application boot, after charging-only routing.

### Fast-Path Timer Wake

A timer wake with retained Locked state selects `run_fast_path()`. It either
sleeps or promotes to interactive operation. `execute_fast_path()` returns a
host-testable result carrying completed measurement and display state.

When Wi-Fi is enabled, credentials exist, and the button is not already pressed,
one asynchronous scan starts before GPS sleep preparation and sensor warmup.
Go chooses the scan bands from every saved SSID's last successful band:

| Saved Bands | Timer-Wake Scan |
|---|---|
| All 2.4 GHz | 2.4 GHz only |
| All 5 GHz | 5 GHz only |
| Mixed bands or any `Unknown` | Both bands |

The shared component owns [band persistence](../../../components/airgradient-wifi/README.md#saved-networks-and-auto-connect)
and the [eligible channel sets](../../../components/airgradient-wifi/README.md#scan-bands-and-channels).
Go does not retry on another band if this scan finds no saved SSID. An AP that
moves to the other band can therefore be missed until a later connection
refreshes its saved band. A dual-band SSID contributes only its last connected
band. Normal-startup selection and provisioning scans keep the default of both
bands, subject to the same shared channel limits.

The callback selects the strongest visible saved SSID, breaking RSSI ties by
saved order, and delivers it through a queue. The scan retains its 10-second
budget overlapping warmup; there is no scan polling. The warmup wait can wait
on that result, then stops Wi-Fi before using light sleep for the remaining
warmup time. The pre-broadcast check collects an already-ready result without
adding another scan wait. BLE starts only after the scan is stopped. A failed
radio stop is logged and does not prevent sleep.

A saved SSID found by the scan promotes to the orchestrator, which starts a fresh
30-second connection attempt. The scan does not connect. The completed measurement
is reused. A latched button also promotes unlocked and suppresses the wake press;
insufficient remaining sleep promotes locked. Either promotion allows a fresh
Wi-Fi connection window when enabled with saved credentials, even without a
scan-selected SSID, subject to BLE ownership. See
[orchestrator startup](orchestrator.md#runtime-initialization). No route points
are written here.

When measurement logging is enabled, the fast path appends its raw sample and
closes the log before returning. Sleep and promotion retain the current file
sequence. See [Measurement Logging](orchestrator.md#measurement-logging).

Inactive GPS sleep probing can be retried before final sleep calculation; probe
and teardown time count against the interval. See
[fast-path initialization](hardware_init.md#fast-path-boot-goappexecute_fast_path).

### Button-Wake Path

Button wake selects `run_button_wake_path(state)`. It paints from the retained
display snapshot while peripherals initialize, then enters the unlocked
orchestrator. It does not perform the timer-wake Wi-Fi scan. BLE owns initial
interaction; enabled Wi-Fi with saved credentials gets a fresh connection
window after BLE releases ownership. See
[orchestrator startup](orchestrator.md#runtime-initialization) for connectivity and
[button-wake initialization](hardware_init.md#button-wake-path-goapprun_button_wake_path)
for the four-phase sequence.

### All Other Cases

`GoApp::run_interactive(cause, {})` is called with a default `BootHandoff`.
All init runs via idempotent GoBoard methods.

## RTC State Persistence

Application state and the early-display snapshot are stored separately in RTC
memory. The chart cache and retained-uptime anchor also survive deep sleep.

### App State (`go_power.cpp`)

```cpp
RTC_DATA_ATTR static RtcAppState s_rtc_state;
RTC_DATA_ATTR static bool s_rtc_state_valid = false;
```

- `save_state(state)` — copies `state` into `s_rtc_state` and sets the valid flag.
- `load_state()` — returns a copy of `s_rtc_state` if valid; otherwise returns
  a default-constructed `RtcAppState` (safe starting point for fresh power-on).
- `load_rtc_app_state()` — provides the same load behavior during early boot,
  before a `PowerService` exists.

[`RtcAppState`](../main/go_types.h) stores boolean state in a four-byte
`uint32_t flags` mask with explicit `RtcAppFlag` assignments:

| Flag | Bit | Default | Purpose |
|---|---|---|---|
| `GpsEnabled` | 0 (`1u << 0`) | Set | Cached GPS-enabled setting |
| `SensorsWarm` | 1 (`1u << 1`) | Clear | PM measurement state retained for warm reattachment; not a guarantee that all sensors are ready |
| `ChargingOnlyRequested` | 2 (`1u << 2`) | Clear | One-shot charging-only boot request |
| Reserved | 3–31 | Clear | Future flags |

Call `has_flag(flag)` to read a flag and `set_flag(flag, enabled)` to change
it. Reads have no side effects; updates preserve all other bits, including
reserved bits. RTC save/load copies the complete state, preserving the mask.

`behavior`, `lock_state`, and `tracking_state` are separate
one-byte enums; `tracking_session_id` remains a separate four-byte integer.
Their defaults are Idle, Locked, Idle, and zero respectively.
`measurement_log_sequence` is another four-byte integer, default zero. It
identifies the log to resume after deep sleep; zero means create on the next
eligible append. The saved logging preference remains in NVS. This field uses
the space before the aligned GPS deadline without increasing the structure size.
`tracking_timing` adds four `uint32_t` second-based fields for the original
session start, accumulated recording duration, current recording-segment start,
and last accepted-record time. All default to `TRACKING_TIME_INVALID_S`; zero is
a valid clock value. `gps_wake_deadline_ms` is a `uint64_t` absolute deadline on
the retained monotonic clock; zero means no sleep is scheduled. It survives ESP
deep sleep, while baud is inferred from app state and checked on connection.
The complete structure occupies 40 bytes, including alignment, enforced by a
size assertion in host and firmware builds.

The structure carries tracking fields, but application boot initializes a new
Idle session instead of restoring them. Normal sleep eligibility requires Idle,
so timer wakes do not resume a route. The fast path updates PM
warm state, the measurement-log sequence, and the GPS deadline. Tracking timing
uses retained monotonic time rather than GPS/system UTC.
The timing data is not persisted in route files and does not migrate an active
session through a cold boot or firmware update.

`RtcAppFlag::ChargingOnlyRequested` defaults to clear. User shutdown with
confirmed USB power sets it before a brief timer-woken deep-sleep reboot.
Charging-only mode saves a default-constructed state before polling,
consuming the request. The next Power-button software restart therefore
starts the application normally. `RTC_DATA_ATTR` state survives deep sleep
but is reinitialized on software restart, so the handoff does not use
`esp_restart()`.

Under `TEST_HOST`, `RTC_DATA_ATTR` is defined away so the variables become
ordinary statics — `save_state()` / `load_state()` work identically.
[Power-service host tests](../tests/go_power.tests.cpp) cover defaults,
independent flag updates, all eight flag combinations through both loaders,
reserved-bit preservation, invalid-state fallback, and recording/paused timing
persistence. [Boot tests](../tests/go_app.tests.cpp) verify timing handoff through
Sleep/Promote, and that charging-only mode consumes its request before polling
and the next restart boots normally.

### Display Snapshot (`go_display.cpp`)

```cpp
RTC_DATA_ATTR static RtcDisplaySnapshot s_rtc_display_snapshot;
RTC_DATA_ATTR static bool s_rtc_display_snapshot_valid = false;
```

Saved by `save_rtc_display_snapshot(values)` in `prepare_for_sleep()` after
the final display update. Loaded by `load_rtc_display_snapshot(out)` in
`run_button_wake_path()` before the early paint.

Contains the sensor values, battery state, status flags, and rendering settings,
including the altitude unit, from the last displayed frame. Allows the
button-wake path to render a meaningful Home screen without reading NVS or
sensors.

### RTC Memory Budget

| Region | Size / Definition | Location |
|---|---|---|
| `RtcAppState` + valid flag | 40 B + 1 B, excluding linker alignment | `go_power.cpp` |
| `PayloadCacheStorageData` | Depends on configured payload type and cache capacity | [`payload_cache_types.h`](../../../components/airgradient-payload-cache/hal/payload_cache_types.h) |
| `RtcDisplaySnapshot` + valid flag | Snapshot fields plus alignment and validity flag | [`go_display.h`](../main/go_display.h) and `go_display.cpp` |
| Retained uptime anchor | One `uint64_t` | [`retained_uptime.cpp`](../../../components/airgradient-common/retained_uptime.cpp) |

These are data allocations, not a complete RTC-memory total. Check the firmware
linker map when changing them; LP-core program reservation and alignment also
consume the available memory.

## LP Core Watchdog Feed (Deep Sleep)

During deep sleep no code runs on the main CPU.  The pre-sleep
`reset_ext_watchdog()` pulse buys one timeout window (~6 min).  For sleep
intervals longer than that, the LP Core takes over.

### Files

| File | Purpose |
|---|---|
| `products/go/main/ulp/wdt_feed.c` | LP Core program: pulse LP_IO_2 HIGH 20 ms, return |
| `products/go/main/go_ulp.h` | Declare `ulp_wdt_start()`, `ulp_wdt_stop()` |
| [`go_ulp.cpp`](../main/go_ulp.cpp) | Load/start the LP program; stop after a pulse-completion delay |

### Lifecycle

| Phase | Call | Where |
|---|---|---|
| Fast-path boot | `ulp_wdt_stop()` | Before `init_core()` |
| Button-wake boot | `ulp_wdt_stop()` | After early display submission, before main-CPU watchdog setup; V2 initializes I2C/expander before display access |
| Fast-path sleep | `ulp_wdt_start()` | After ISR removal, before `enter_sleep()` |
| Orchestrator sleep | `ulp_wdt_start()` | End of `prepare_for_sleep()`, after `reset_ext_watchdog()` |
| Fresh boot | (none) | LP Core not running on first power-on |

### LP Timer Interval

60 s — matches the orchestrator's awake-mode watchdog interval.  With a
6-minute watchdog timeout this gives a 6x safety margin.

### GPIO2 Pin Mux

GPIO2 is driven by the regular GPIO matrix (main CPU) while awake and
by the RTCIO subsystem (LP Core) during sleep.  `ulp_wdt_start()` calls
`rtc_gpio_init(PIN_EXT_WDT)` to switch to RTCIO mode; `init_ext_watchdog()`
inside `GoHardwareBoard::power()` switches back on the next wake.

### Stop Safety

`ulp_wdt_stop()` waits 20 ms (the pulse duration) then calls
`ulp_lp_core_stop()`.  After deep sleep wake the LP Core is not
executing — the delay is a no-op safety margin.  `ulp_lp_core_stop()`
is a harmless no-op when the LP Core is not running (fresh boot or an awake session).

## BMS Watchdog

The BQ25629 charge-control watchdog is **disabled** at BMS init
(`set_watchdog_timeout(WatchdogTimeout::Disable)` in
`components/airgradient-bms/drivers/bq25629/bq25629_bms.cpp`). With the timer
off, the charger never resets its configuration on a missed kick, so **no
periodic reset is required** — not on the measurement tick, not across deep
sleep, and not across a multi-second blocking OTA transfer. The orchestrator
does **not** call `reset_watchdog()` on any timer.

`PowerService::reset_watchdog()` and `set_watchdog_timeout_ms()` remain as thin
wrappers over `BmsDevice` for callers that intentionally re-enable the timer, but
nothing in the steady-state Go firmware drives them. The only watchdog the
firmware actively feeds is the external GPIO2 hardware watchdog (see
[External Watchdog](#external-watchdog)).

## Charge Completion

On V1 and V2, the charger owns normal termination and voltage-based recharge.
Initialization enables termination and selects recharge at 100 mV below the
configured charge voltage, with readback before enabling charging. Existing
per-board charging and termination currents are retained.

Gauge SOC and FC remain telemetry; they neither stop charging nor restart it
at 95%. V2 clears BQ27742 `FCFET` so FC cannot interrupt the final taper through
the gauge's charge FET. Other gauge protection controls are preserved.

Temperature protection and explicit manual inhibits still disable charging.
Releasing one does not override the other. A failed thermal recovery write is
retried on a later poll.

The status bar follows charger activity: the bolt can remain visible at 100%
while charging continues. The plug icon means external power is present and
charging is inactive; that alone is not proof of a successfully completed cycle.

## Shutdown (QoN / Ship Mode)

For user shutdown with external input in the latest power status, the
orchestrator completes its normal shutdown page and cleanup, then saves
`RtcAppFlag::ChargingOnlyRequested` in RTC state and calls `PowerService::reboot()`.
The power service waits for Power release while feeding the external watchdog,
then enters deep sleep with only a 1 ms timer wake enabled. This preserves RTC
memory and reboots into the existing charging-only loop without waiting for an
external watchdog reset. GoApp consumes the request and paints Charging or
Battery Full using the existing display initialization. The existing loop
handles charge completion and cable removal through status polling.

Battery-only user shutdown and protective shutdowns keep the ship-mode path.
`PowerService::shutdown()` triggers BMS QoN (ship mode) via
`_bms.enter_ship_mode()`, which writes the BQ25629 registers to cut
power to the entire system. If the I2C write fails (e.g. VBUS present
prevents BATFET disconnect), the method falls back to deep sleep with
GPIO wake sources.

### QON Re-Wake (Hold-to-Restart)

The power button (`PIN_BUTTON_POWER`, GPIO5) is wired to both the ESP32
GPIO and the BQ25629 `/QON` pin. For user-initiated shutdown this makes
the gesture significant:

- **Long press, then release** — the device powers off and stays off.
- **Long press held continuously** — after `enter_ship_mode()` opens the
  BATFET (~25 ms, `BATFET_DLY = 0`), the still-held `/QON` line qualifies
  a ship-mode wake (≥ ~17 ms) and the BQ25629 re-closes the BATFET. The
  system powers back on as a **full cold boot**: the BATFET cut drops the
  RTC domain, so `get_wake_cause()` reports `WakeCause::PowerOn`,
  `load_state()` returns defaults, and the device takes the normal
  cold-boot path. This is effectively a hardware power-cycle restart.

Once the BATFET opens there is no firmware running to suppress the
re-wake — it is autonomous BQ25629 behavior. With confirmed USB present, user
shutdown waits for release and reboots into charging-only mode instead. The
hardware hold-to-restart behavior applies only on battery.

Ship mode is no longer called directly from `poll_bms()`. Instead,
safety trips (EDV and high- or low-battery-temperature) set
`PowerSnapshot::ship_mode_request`, and the orchestrator handles the actual
shutdown after displaying a warning. An invalid NTC reading disables charging
without setting a ship-mode request.

The [orchestrator shutdown sequence](orchestrator.md#shutdownreason) owns the
reason-specific display, BLE notice, storage cleanup, PM bus isolation,
conditional back-LED off command, and settle delay before choosing charging-only
reboot or ship mode.

## External Watchdog

An external hardware watchdog is connected to `PIN_EXT_WDT` (GPIO2). Two
methods on `PowerService` wrap the shared
[`airgradient-watchdog`](../../../components/airgradient-watchdog/README.md) helpers:

| Method | Calls | Effect |
|---|---|---|
| `init_ext_watchdog()` | `watchdog::init(gpio, pin)` | Configures pin as output |
| `reset_ext_watchdog()` | `watchdog::feed(gpio, pin)` | Pulses pin HIGH for 20 ms, then LOW |

Both are no-ops when `Config::pin_ext_wdt < 0`.

Pulse points:

| When | Where | Purpose |
|---|---|---|
| Boot (fast + full) | `GoHardwareBoard::power()` on first access | First pulse after wake/power-on |
| Every 60 s | Orchestrator `check_timers()` | Periodic keep-alive |
| Before sleep | Orchestrator `prepare_for_sleep()` | Maximize timeout window during sleep |
| OTA start gap | `enter_ota()` (BLE) / `on_wifi_ota_available()` (Wi-Fi) | Cover the gap to the first progress tick of a blocking transfer |
| Every non-terminal OTA progress tick | `OtaService` progress callback | Keep the watchdog fed while the orchestrator loop is blocked in `run_ble()` / `run_wifi_check()` |

During a blocking OTA transfer the orchestrator main loop (and its 60 s pulse) is
frozen, so `OtaService` feeds the external watchdog from the component's progress
callback on every non-terminal tick (`Starting` / `Checking` / `Downloading` /
`Applying`) via the borrowed `PowerService`. This removes any reliance on a
transfer fitting inside a single ~6 min window. See
[`ota_service.md`](ota_service.md) and
[`orchestrator.md` → OTA](orchestrator.md#firmware-update-ota).

## Platform Abstraction Summary

| Method | Testable on Host? | Notes |
|---|---|---|
| `decide_sleep()` | Yes | Pure logic |
| `should_hold_pm_sensor()` | Yes | Pure logic |
| `should_sleep_pm_sensor()` | Yes | Pure logic |
| `set_pm_power()` | Yes (mock gpio::Hal) | Native or expander bus-enable output; no PMID writes |
| `set_fuel_gauge()` | Yes (mock FuelGaugeDevice) | Non-owning pointer setter |
| `is_fast_path_wake()` | Yes | Pure logic |
| `poll_bms()` | Yes (mock BmsDevice + FuelGaugeDevice) | I2C reads via driver; FG reads when attached |
| `poll_status()` | Yes (mock BmsDevice) | Fast status poll |
| `set_watchdog_timeout_ms()` | Yes (mock BmsDevice) | Forward to BmsDevice |
| `reset_watchdog()` | Yes (mock BmsDevice) | |
| `save_state()` / `load_state()` | Yes | `RTC_DATA_ATTR` defined away |
| `enter_sleep()` | No | Calls `esp_sleep_*` + `gpio_hold_en()` |
| `enter_light_sleep()` | Hardware path only on target | Timer/button wake; host path delays and reads the button |
| `configure_wake_sources()` | No | Calls `esp_sleep_*` |
| `release_sleep_gpio_holds()` | No | Calls `gpio_hold_dis()` |
| `get_wake_cause()` | No | Calls `esp_sleep_get_wakeup_cause()` |
| `is_power_on_reset()` | Stubbed on host | Checks `ESP_RST_POWERON` on target |
| `shutdown()` | No | BMS hardware command |
| `init_ext_watchdog()` | Yes (mock gpio::Hal) | GPIO config via HAL |
| `reset_ext_watchdog()` | Yes (mock gpio::Hal) | GPIO pulse via HAL |

## Fuel-Gauge Learning Surface

`PowerService` exposes a small learning-facing surface used only by the factory
`FgLearningRunner` — the normal field poll path is untouched. `poll_bms()`
itself does **no** learning work; `poll_bms_fg_learning()` runs a normal poll and
then layers the learning-only fields on top (the packed `fg_learning_flags`
including one extra CONTROL_STATUS read, `external_input_present`, and the
derived `edv_cutoff_reached`), keeping that read off the field hot path.

| Method | Returns | Notes |
|---|---|---|
| `poll_bms_fg_learning()` | `PowerSnapshot` | Normal poll + learning fields (one extra CONTROL_STATUS read) |
| `read_fg_learning_verify()` | `FgLearningVerifyReadout` | Aggregates Qmax, Ra grid, Design Capacity, ITPOR, QMAX_UP |
| `set_charge_current_ma()` | `bool` | Program ICHG via BmsDevice |
| `set_manual_charge_disabled()` | `void` | Enable / disable charge path |
| `set_chemistry_4v2()` | `bool` | Idempotent Chem ID `0x1202` switch (no-op without a gauge) |
| `set_update_status_learning()` | `bool` | Lift / restore gauge change limits |

See [`fg_learning.md`](fg_learning.md) for the full factory boot path.

## Verification

- [Power-service tests](../tests/go_power.tests.cpp) cover SOC fallback, invalid
  readings, voltage and temperature protection, charging inhibits, measured-PMID
  recovery, PM bus control, sleep decisions, and RTC state.
- [Application tests](../tests/go_app.tests.cpp) cover charging-only entry,
  status-poll failures, wake handoff, fast-path acquisition, and PM warm state.
  Wi-Fi cases cover saved-band selection, unknown metadata, one-scan promotion,
  no match, scan failure, button interruption, and the shared warmup timeout.
  Radio scan timing and band exclusion require device verification.
- [Orchestrator tests](../tests/go_orchestrator.tests.cpp) cover shutdown routing,
  PM scheduling, mode transitions, and sleep preparation. PM pre-wake cases cover
  short intervals, sensitive-services pauses, and Wi-Fi being disabled while BLE
  keeps the MCU awake. Independent PM sleep cases cover hourly measurements with
  Auto Lock off, refreshes, interval edits, and cold/warm handoff into MCU sleep.
  BLE refresh cases cover the acceptance-based hold, renewal, expiry during a
  read or warmup, uptime rollover, and cancellation with shared scheduled work.

Use the [host-test workflow](../../../tests/README.md). Host tests verify policy
and mocked driver calls; real rail levels, charge termination, GPIO holds,
watchdog timing, and physical power cuts require hardware verification through
the relevant [VHUB cases](../../../vhub/README.md).

# Hardware Test

On-device diagnostics surface for AirGradient Go, reachable from
**Settings → Hardware Test**. It groups four operator-run flows behind one
submenu: a guided **Peripheral Test** (actuators then air-quality sensors), a
live **GPS Test**, a live **Accelerometer Test**, and an in-menu arm for the
V1-only **Battery Calibration** factory routine. `UIManager` stays hardware-free — it
renders the submenu and per-flow views from a pushed snapshot — while the
orchestrator owns every hardware side effect, the flow state machines, and the
buzzer / LED cues. All flows run in-app on already-initialised services; only
Battery Calibration leaves the app (writes factory state and reboots). The submenu also
contains Play Melody, which previews Chime or Tetris using the existing
synchronized buzzer/LED playback.

## Files

| File | Purpose |
|---|---|
| [`products/go/main/go_ui.h`](../main/go_ui.h) / [`go_ui.cpp`](../main/go_ui.cpp) | Submenu + per-flow screens, `UIAction` values, row population, dispatch, navigation (hardware-free) |
| [`products/go/main/go_display.h`](../main/go_display.h) / [`go_display.cpp`](../main/go_display.cpp) | `Screen` values + full-screen-list rendering for each test screen |
| [`products/go/main/go_orchestrator.h`](../main/go_orchestrator.h) / [`go_orchestrator.cpp`](../main/go_orchestrator.cpp) | Flow state machines, actuator drives, AQ trigger, GPS/accel polling, cues, FG-learning arm |
| [`products/go/main/go_sensor_producer.h`](../main/go_sensor_producer.h) / [`go_sensor_producer.cpp`](../main/go_sensor_producer.cpp) | `request_self_test()` — bulk AQ sweep in the producer task |
| [`products/go/main/go_events.h`](../main/go_events.h) | `SensorTestResults`, `EventType::SensorTestDone` |
| [`products/go/main/accel/`](../main/accel) | LIS2DH12 driver, shared worker, shake detector, and pure sanity helpers |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `UIManager` | `go_ui.h` | Submenu navigation, per-flow view rendering, `UIAction` emission |
| `DisplayService` | `go_display.h` | Full-screen list renderer for every test screen |
| `LedService` | `led/go_led.h` | Actuator drives + PASS/FAIL colour cues; restored on exit |
| `BuzzerService` | `buzzer/go_buzzer.h` | Actuator tone + success/alert cues |
| `SensorProducer` | `go_sensor_producer.h` | `request_self_test()` runs the AQ sweep on the existing sensor acquisition task |
| `GpsService` | `gps/gps_service.h` | Ungates the receiver + fast posting for the live GPS screen |
| `AccelService` | `accel/accel_service.h` | Worker-owned configuration and live X/Y/Z + WHO_AM_I reads |
| `accel_sanity.h` | `accel/accel_sanity.h` | Pure identity + rest-magnitude classification |
| `ConfigStore` | `airgradient-config` | Battery Calibration writes `FactorySettings` before reboot |

## Public API

The surface is driven by `UIAction` values that `UIManager` emits and the
orchestrator consumes. Opening the submenu is internal navigation
(`open_hardware_test()`); it emits no action.

| `UIAction` | Emitted By | Orchestrator Response |
|---|---|---|
| `RunPeripheralTest` | Peripheral Test row | `start_peripheral_test()` — wake PM and drive first actuator |
| `PeripheralStepPass` / `PeripheralStepFail` | Actuator step Pass/Fail | `peripheral_step_result()` — record + advance |
| `PeripheralTestExit` | Summary tap | `finish_peripheral_test()` — restore hardware |
| `OpenGpsTest` | GPS Test row | `start_gps_test()` — ungate receiver, fast posting, TTFF timer |
| `OpenAccelTest` | Accel Test row | `start_accel_test()` — request test mode, sample, classify, cue |
| `ArmFgLearning` | Battery Calibration confirm → Yes | Write `FactorySettings` + reboot into `FgLearningRunner` |

Cross-service hooks used by the flows:

| Method | Source | Purpose |
|---|---|---|
| `SensorProducer::request_self_test()` | `go_sensor_producer.h` | Kick the AQ sweep; posts one `SensorTestDone` |
| `AccelService::begin_hardware_test(out)` | `accel/accel_service.h` | Select unfiltered ±4 g configuration and return the first sample |
| `AccelService::read_hardware_test(out)` | `accel/accel_service.h` | Poll the live test sample through the worker |
| `AccelService::end_hardware_test()` | `accel/accel_service.h` | Restore V1 interrupt capture or power down the V2 sensor |

See [`go_ui.h`](../main/go_ui.h) and [`go_orchestrator.h`](../main/go_orchestrator.h)
for full signatures.

## Behavior

### Ownership and Entry Points

```mermaid
flowchart TD
    Settings["Settings"] --> Menu["Hardware Test"]
    Menu --> Peripheral["Peripheral Test: guided actuators and automatic AQ sweep"]
    Menu --> GPS["GPS Test: live fix and TTFF"]
    Menu --> Accel["Accelerometer Test: live samples and sanity check"]
    Menu --> Melody["Play Melody: synchronized buzzer and LEDs"]
    Menu --> Confirm["V1 Battery Calibration confirmation"]
    Confirm -->|Yes| Factory["Persist factory state and reboot"]
    Factory --> Runner["Fuel-gauge learning boot path"]
```

The diagnostic screens reuse the running services. Only confirmed Battery
Calibration starts a separate boot path. Hardware Test is available through
ordinary Settings; manufacturing mode is not a prerequisite.

### Navigation

The **Hardware Test** row follows Display & Touch and precedes Clear Data in
Settings. It opens `Screen::HardwareTest`. The submenu rows, in order:

```text
Exit(0), Back(1), Peripheral Test(2), GPS Test(3), Accelerometer Test(4),
Battery Calibration(5), Play Melody(6)
```

V2 omits Battery Calibration, so Play Melody occupies row 5.

Exit returns Home; Back returns to Settings on the Hardware Test row. Each live
screen exits back to the submenu on **any tap**, a **double-press Back**, or a
**long-press Home** — the orchestrator snapshots `current_screen()` around
`UIManager::handle_input()` and runs the flow's `finish_*` when the screen
leaves, so no dedicated exit action is needed.

### Play Melody

Play Melody opens the existing Chime/Tetris choice screen. Applying a choice or
using Back restores the Hardware Test menu on Play Melody. The orchestrator
pauses input, temporarily enables the buzzer for playback, and restores the
saved buzzer setting, rear brightness, and selected indicator afterward. The choice
screen retains ordinary settings auto-lock behavior.

### Peripheral Test

Operator-guided actuator steps (tap **Pass**, or toggle + tap **Fail**) run
first, then the automatic AQ sweep, then a summary. Overall pass requires all
supported actuators **and** all five sensor roles. V1 tests back LEDs, touch
LEDs, and buzzer, with nine summary rows. V2 skips Touch LED in both the flow
and summary, leaving eight rows; its absent touch LEDs cannot fail the test.

```mermaid
stateDiagram-v2
    [*] --> BackLed
    BackLed --> TouchLeds: V1 confirms
    BackLed --> Buzzer: V2 confirms
    TouchLeds --> Buzzer: tap confirms
    Buzzer --> WaitingForSensors: tap confirms
    WaitingForSensors --> Testing: PM ready and producer available
    Testing --> Summary: SensorTestDone
    Summary --> [*]: tap exits
```

Opening Peripheral Test connects and wakes an asleep PM sensor so warmup can
run during the actuator checks. If PM is still entering sleep, the orchestrator
waits for `PmSensorAsleep` before connecting and preparing it. PM remains awake
through the summary, without changing the saved measurement interval.

After the buzzer check, the screen shows the automatic testing view while
`WaitingForSensors` waits for PM readiness and any outstanding measurement.
`PmPrepared` or the existing measurement's `SensorDataReady` event lets the
orchestrator start the sweep once both conditions are met. If PM is already
ready and the producer is available, the sweep starts immediately.

The AQ sweep runs **inside the sensor producer task** (the sensor acquisition owner)
via `request_self_test()`: a single `start_measures(1, All)` iteration classified
per Go sensor role by field validity, posted back as one `SensorTestDone` event
carrying `SensorTestResults`. The summary cue fires on the overall result —
**PASS**: green back LED + `PATTERN_CHARGE_DONE`; **FAIL**: red back LED +
`PATTERN_UNPLUG`. On exit the LED/buzzer are restored to persisted settings.

Results describe the five configured sensor roles, not every physical device
independently. An absent sensor and an invalid reading both produce **FAIL**;
there is no separate `ABSENT` result or per-address probe report. Temperature
and humidity use the configured fallback sources, so the role can pass without
a dedicated SHT40. LED and buzzer results are operator judgments; the firmware
does not electrically verify their output.

The sweep shares `_measurement_pending` with normal measurements to prevent
overlapping requests. Its completion event is `SensorTestDone`;
`SensorDataReady` completes normal measurements only. `on_sensor_test_done()`
clears the pending flag before handling the result. On exit, the orchestrator
resumes the normal PM sleep policy using the time remaining until the next
scheduled measurement.

### GPS Test

GPS Test is available independently of the Wi-Fi preference. Before onboarding,
GPS sleep is suppressed so a fresh receiver can be tested without restarting or
changing the saved GPS setting. Acquisition still waits for any pre-existing
receiver sleep deadline; see [GPS Service](gps_service.md#sleep-policy).

`start_gps_test()` starts a TTFF timer from screen entry, ungates the receiver
if settings leave GPS inactive, and speeds posting to 1 Hz. Refresh is
event-driven: `on_gps_fix()` re-renders on each `GpsFixUpdate` while the screen
is open. TTFF latches on the first valid fix and freezes; a green breathing back
LED marks the fix. The screen shows TTFF (`mm:ss`), fix type, satellites, HDOP,
latitude/longitude, and UTC. On exit the posting cadence and back LED are
restored. If settings no longer require acquisition, the orchestrator applies
the inactive-GPS policy: sleep maintenance normally, or worker shutdown during
manufacturing or before onboarding. Existing receiver sleep can delay the first fix; TTFF includes
that wait.

A cloud Fetch response can set `gpsTestRequested: true`, or a Local API client
can call `POST /api/v1/actions/test-gps`, to open this screen without manual
Settings navigation. The orchestrator handles the cloud trigger after the CO2
calibration and LED-test action flags from the same response. Both trigger paths
ignore the request while the Peripheral or Accelerometer test is active and
treat it as a no-op when the GPS Test screen is already open.

See [`gps_service.md`](gps_service.md) for the receiver lifecycle.

### Accelerometer Test

Available on both boards. V2 has no shake detection or background motion
polling; this screen enables diagnostic sampling only.

The application creates the LIS2DH12 and starts `AccelService` at startup.
`start_accel_test()` asks that worker to enable unfiltered ±4 g test readings,
classifies the first sample, and fires a
one-shot cue. A 500 ms poll from
`check_timers()` refreshes the live X/Y/Z while the screen is open (no re-cue).
All test configuration and reads use synchronous worker requests; the
orchestrator does not access the driver directly. On exit, V1 restores capture
and honors any remaining shake cooldown; V2 powers down the sensor. See
[Accelerometer Service](accel_service.md).

```text
WHO_AM_I -> read X/Y/Z -> rest-magnitude (~1 g) -> classify
```

Overall **PASS** requires all three of: identity matches (`WHO_AM_I == 0x33`),
the read succeeded, and the vector magnitude is within the at-rest band
**850–1150 mg** (1 g ± 150 mg). Identity + magnitude classification live in the
pure, host-tested `accel_sanity.h`. The one-shot cue mirrors the peripheral
summary (PASS: green + `PATTERN_CHARGE_DONE`; FAIL: red + `PATTERN_UNPLUG`); the
back LED and buzzer are restored on exit.

The screen shows `WHO_AM_I` (OK/BAD), X/Y/Z (mg), `|a|` (mg), and Result.

### Battery Calibration Arm

Battery Calibration is available only on V1; V2 hides the menu option.
The row is a destructive action guarded by the shared `Confirm`
screen ("Start Battery Calibration?"). On **Yes** the orchestrator writes
`FactorySettings{ fg_learning_stage = Charge, cycle = 1, itpor_losses = 0 }` and
reboots; the next boot routes into the existing `FgLearningRunner` unchanged.
This is the only entry point for a new learning run. BOOT short-presses only
enter manufacturing mode before onboarding.

See [`fg_learning.md`](fg_learning.md) for the runner.

## Edge Cases / Errors

- **Unavailable accelerometer worker.** Test requests fail and leave an invalid
  reading, producing the FAIL screen and alert cue. Opening the screen does
  not create or reprobe a sensor. A failed test configuration keeps the worker
  available for commands; a failed restore leaves motion capture unavailable.
- **Live accel re-classification.** The magnitude check assumes the device is at
  rest, so moving it during the test can flip Result PASS↔FAIL on the next poll.
  The buzzer/LED cue fires only once (on entry); later polls refresh the screen
  only.
- **AQ warm-up.** SGP41 (TVOC/NOx) and CO2 may read invalid until conditioned,
  so a still-warming unit can report those roles as FAIL in the summary.
- **GPS already active.** With On When Tracking selected and a session Recording
  or Paused, the receiver is left running on exit. TTFF is entry-relative and
  latches on the next valid fix event; an already fixed receiver does not
  guarantee an immediate zero value.
- **Mid-flow exit.** Any exit gesture that bypasses a flow's on-screen control
  (double-press Back, long-press Home) still restores hardware: the orchestrator
  detects the screen transition and runs the matching `finish_*`.
- **Peripheral sweep after exit.** Leaving while waiting for PM cancels the
  waiting sweep. A sweep already running keeps PM awake until `SensorTestDone`,
  then releases it without changing the screen. Reopening the test waits for
  that completion and discards the old result before starting a new sweep.
- **Lost sweep completion.** `SensorTestDone` is best-effort. A full central queue
  can drop it and leave the pending sweep unresolved; there is no per-sweep
  completion retry. See [producer event delivery](sensor_producer.md#task-ownership-and-errors).
- **Sensor worker stopped.** Provisioning or committed OTA clears the pending
  measurement state and finishes the peripheral test when stopping the worker.
- **Unavailable actuators.** If LED or buzzer initialization fails, their cues
  are unavailable; the display still reports the result.
- **Auto-lock suppressed.** The inactivity auto-lock is disabled on every
  Hardware Test screen (submenu and live flows), so an idle operator is never
  locked and returned Home mid-test. Auto-lock resumes once the surface is
  exited. The Play Melody choice screen and Battery Calibration confirmation retain
  ordinary auto-lock behavior.

## Verification

[`go_orchestrator.tests.cpp`](../tests/go_orchestrator.tests.cpp) covers peripheral
step ordering, restoration on exit, GPS TTFF, accelerometer failures, and the
factory-learning arm. [`go_ui.tests.cpp`](../tests/go_ui.tests.cpp) covers navigation;
[`go_accel_sanity.tests.cpp`](../tests/go_accel_sanity.tests.cpp) covers the identity
and magnitude classifier. Run these through the [host-test workflow](../../../tests/README.md).

On-device verification must check actuator output, sensor results, GPS fix and
TTFF, orientation-dependent acceleration, and restoration after exiting a test.
The implemented rest band is 850–1150 mg; field validation should account for
motion and device noise. Confirm live-screen refresh usability and check AQ
results after sensor warmup before treating an early bad reading as a hardware
failure. Battery Calibration remains explicitly confirmed and V1-only; see
[Fuel-Gauge Learning](fg_learning.md) for its prerequisites and procedure.

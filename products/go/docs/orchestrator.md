# Orchestrator

Central event loop for AirGradient Go. Consumes events from the shared queue,
manages application state (tracking, behavior, lock/unlock), coordinates
all product services, handles timer-based periodic tasks, and controls the
sleep cycle.

For system composition and the producer-to-consumer overview, start with
[Architecture](../ARCHITECTURE.md). This document owns orchestration policy;
[Power Management](power_management.md) owns battery protection and sleep hardware.

## Files

| File | Purpose |
|---|---|
| [`go_orchestrator.h`](../main/go_orchestrator.h) | `Orchestrator` class declaration, `Services` struct |
| [`go_orchestrator.cpp`](../main/go_orchestrator.cpp) | Event loop, dispatch, state transitions, timer logic, sleep |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `SensorProducer` | product (`go_sensor_producer.h`) | Request measurement cycles |
| `AccelService` | product (`accel/accel_service.h`) | Deliver shake events; serialize Hardware Test sensor access |
| `BuzzerService` | product (`buzzer/go_buzzer.h`) | Acknowledge accepted physical shakes, respecting sound settings |
| `GpsService` | product ([`gps/gps_service.h`](../main/gps/gps_service.h)) | Read latest GPS fix |
| `InputService` | product (`go_input.h`) | Started/stopped by orchestrator; posts `InputPress` events |
| `DisplayService` | product (`go_display.h`) | Render display frames |
| `StorageService` | product (`go_storage.h`) | Cache measurements, persist routes and raw measurement logs |
| `PowerService` | product (`go_power.h`) | BMS polling, sleep entry, RTC state, shutdown |
| `UIManager` | product (`go_ui.h`) | Screen navigation, input dispatch, display value building |
| `LedService` | product (`led/go_led.h`) | Back/touch LED brightness, selected AQI/CO2 color, touch flash, animations |
| `BleService` | product (`go_ble.h`) | BLE data peripheral, active according to connectivity ownership |
| `WifiService` | product (`go_wifi.h`) | Wi-Fi lifecycle: saved-network connection, manufacturing factory credentials, provisioning, reconnect |
| `CloudService` | product (`go_cloud.h`) | Raw measurement uploads, remote configuration, Wi-Fi OTA availability checks |
| `SerialCommandService` | product (`serial_command/serial_command.h`) | USB production requests and responses |
| `GoLocalApiService` | product (`go_local_api.h`) | Cached local HTTP snapshots, request admission, and FIFO config/action handoff |
| `OtaService` | product (`go_ota.h`) | Blocking BLE/Wi-Fi transfers; cloud owns Wi-Fi availability checks |
| `GoBoard` | product (`go_board.h`) | Provides board capabilities and initializes Wi-Fi when Wi-Fi is first needed |
| `ConfigStore` | `airgradient-config` | Load/save `GoSettings` to NVS |
| `GoSettings` | product (`go_settings.h`) | Product configuration |
| `Event`, `EventType` | product (`go_events.h`) | Event queue types |
| `RtcAppState` | product (`go_types.h`) | State persisted across deep sleep |
| RTOS | `airgradient-common` | Queue receive, time query, delay |
| `format_ipv4_be` | `airgradient-common` (`common.h`) | Format the network-byte-order IPv4 for the bring-up "Connected!" page text |

## Public API

| Method | Returns | Purpose |
|---|---|---|
| `Orchestrator(queue, services, settings, store, serial)` | — | Construct with the event queue, all service references, a copy of `GoSettings`, the `ConfigStore`, and the serial number string |
| `init(cause, handoff = {})` | `void` | Initialize session state, seed cached values from `BootHandoff`, set timer baselines, request first measurement, kick the display |
| `run()` | `void` (never returns) | Enter the event loop |

See [`go_orchestrator.h`](../main/go_orchestrator.h) for the full `Services`
struct and supporting types.

## Construction

`GoApp` constructs the orchestrator after composing its dependencies. It owns a
copy of `GoSettings` and borrows services through the `Services` aggregate.
Their lifetimes must cover `init()` and `run()`. Worker and radio startup is
split between boot wiring and runtime policy; construction does not mean every
service is already running.

```cpp
Orchestrator::Services services{ /* service refs + board ref */ };
Orchestrator orchestrator(event_queue, services, settings, config_store, serial);

orchestrator.init(cause, handoff);
orchestrator.run();  // never returns
```

For the production wiring (boot path selection and orchestrator
construction), see [`go_app.cpp`](../main/go_app.cpp).

## `init()` — Boot Initialization

```cpp
void init(WakeCause cause, const BootHandoff &handoff = {});
```

`init()` is called once before `run()`. It restores persisted state, sets
timer baselines, requests the first measurement, and kicks the display.
`BootHandoff` carries the initial lock state, display snapshot, and any
measurement already completed by the boot path.

### Boot State

Every boot initializes tracking to Idle with no session ID or timing. Existing
route files remain available, but boot does not resume them. `BootHandoff` controls
lock state, cached display, and completed measurements. Receiver sleep deadlines
are restored by boot wiring; GPS activity follows current settings and tracking.

A silent tracking restart consumes the saved one-shot start intent and creates
a new session. It restores the saved display readings and renders the started
session before sensor warmup finishes; see the
[silent restart flow](gps_service.md#starting-tracking-while-gps-sleeps).
It does not restore stale receiver deadlines after the power cycle.
Interactive startup clears runtime Wi-Fi fallback regardless of wake cause.
With Wi-Fi enabled and saved credentials, connectivity reconciliation allows a
fresh connection window once BLE releases ownership. A scan-selected SSID in
the handoff supplies the first target; selection is not required for a timer
wake that has already promoted to the orchestrator.

Measurement logs have a separate resume sequence: cold boot clears the selected
log, while a sleep wake resumes the retained sequence when logging is enabled.
See [Measurement Logging](#measurement-logging).

### Lock State and Display

GoApp selects the initial lock state in the [boot handoff](hardware_init.md#interactive-boot-goapprun_interactive).
On interactive power-on, `init()` starts the inactivity timer and silently
applies the unlocked state. BLE can advertise while sensors warm up.
The boot splash and silent tracking restart both skip the “Unlocked” snackbar.

On a button wake, the early frame already shows “Unlocked”, so `init()`
arms its snackbar timer. A Power press during a timer measurement also
arrives unlocked. If its frame still needs painting, `unlock()` submits it.
An unattended timer handoff starts locked.

**Cold-boot splash:**

When `GoApp` already painted `Screen::Info` with `Getting Ready` and the boot
handoff does not contain a completed measurement, `init()` arms
`_boot_splash_active`. After the initial power checks and service initialization,
an un-onboarded device clears that flag and opens `GettingStarted` through a
silently unlocked session. Sensor warmup continues independently, and Menu
can open Home before readings are available; Home shows dashes until they arrive.
`_first_measurement_done` remains false until actual sensor data is received.

Onboarded devices retain the splash until the first `SensorDataReady` event,
even if the inactivity timer locks the controls during warmup.
An active Wi-Fi setup session keeps its connection screen. Sensor events update
cached data without dismissing the guide, menus, or pairing screen.

### Raw and Corrected Measures

The orchestrator keeps two `MeasuresAGo` snapshots:

- `_raw_measures` is authoritative and feeds cloud POSTs, RTC cache, route files,
  and measurement logs.
- `_corrected_measures` is derived for the display, charts, and back LED indicator. BLE
  Measures and History use the raw values so clients can choose their own policy.

`init()` uses fresh `fast_path_measures` first, or the newest raw RTC cache
entry on button wake, then derives `_corrected_measures` for the current runtime policy.
Cached samples retain invalid fields and do not mark the wake measurement
complete; normal acquisition still runs. If the cache is empty, the saved
display snapshot seeds presentation only, never `_raw_measures`.

Current readings and chart samples use
`effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback)`.
Temperature and humidity corrections are bypassed only when the runtime policy
allows sleep and the Idle interval is at least five minutes. PM2.5 correction
remains active. Policy changes recompute the current view without changing raw
history or saved calibration; unlocking alone does not change corrections.
See [measurement corrections](measurement_corrections.md#runtime-policy).

Chart samples are read from raw cache storage into a scratch buffer and corrected
for the current runtime policy before the UI builds chart values. A successful cloud
correction update is persisted before activation and immediately recomputes
the current corrected snapshot without rewriting raw storage.

### Measurement Completed

When `handoff.measurement_completed == true`, the orchestrator sets
`_first_measurement_done = true` and skips the initial measurement request.
This allows the sleep-too-short promotion case to immediately attempt sleep
on the next event loop iteration.

### Route Continuity

Resume during an awake Paused session calls `storage.resume_route()` with the
retained session ID. It reopens the existing file for append after truncating any
partial trailing record. Failure leaves the session Paused for retry or Stop.
Boot and timer-wake measurements do not reopen routes. A silent tracking restart
creates a new route from its one-shot start intent.

### Runtime Initialization

`init()` reconciles connectivity after sensor and power baselines are ready.
Wi-Fi initializes lazily. A `NetworkFound` boot handoff supplies the SSID selected
by the fast-path scan and starts a fresh connection window in the orchestrator.
On a configured Go, interactive power-on and button wake give BLE priority.
Manual lock, expiry of the auto-lock BLE window, or a client disconnect while
locked starts the [BLE return delay](#connectivity-ownership) before Wi-Fi can
resume. With Wi-Fi enabled and no saved networks, cold boot opens Wi-Fi setup.
Button and timer wakes skip automatic setup.

## Application State

The orchestrator owns the authoritative application state:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `_behavior` | `Behavior` | `Idle` | Tracking / Idle / Shutdown |
| `_lock_state` | `LockState` | `Locked` | Locked / Unlocked |
| `_pm_state` | `PmState` | `Preparing` | PM preparation, ready, sleep-in-progress, or asleep |
| `_measurement_pending` | `bool` | `false` | A normal measurement or peripheral-test sweep is outstanding |
| `_refresh_pending` | `bool` | `false` | An accepted shake is waiting for a measurement result |
| `_ble_refresh_pending` | `bool` | `false` | An accepted BLE refresh is waiting for a measurement result; independent of shake feedback |
| `_gps_enabled` | `bool` | `true` | Whether GPS data is used (derived from `GpsMode` setting) |
| `_tracking_state` | `TrackingState` | `Idle` | Idle (0), Recording (1), or Paused (2); Paused retains the session |
| `_tracking_session_id` | `uint32_t` | `0` | 5-digit session ID; 0 = no active session |
| `_provisioning_sensitive_services_paused` | `bool` | `false` | True while sensor producer and GPS workers are stopped and the PM bus is isolated for provisioning or OTA; gates sensor / BMS / PM / snackbar-refresh deadlines |
| `_local_api_activation_retry_deadline_ms` | `uint32_t` | `0` | Absolute 5 s retry deadline for local HTTP or mDNS activation; 0 when inactive |
| `_setup_session_active` | `bool` | `false` | True between first-use guide or Wi-Fi setup entry (`Screen::Info` or pre-online `Screen::Provisioning`) and the return-to-Home boundary; gates power-button short-press, auto-lock, and background-render suppression |
| `_bring_up_pending` | `bool` | `false` | True while `Screen::Info` is showing the STA-attempt narration; lets `on_wifi_connected()` distinguish the on-Info success path from the post-online reconnect path |
| `_boot_splash_active` | `bool` | `false` | Tracks the cold-boot `Getting Ready` splash on `Screen::Info`; cleared when `init()` opens the first-use guide or when first sensor data arrives. Suppresses ButtonPower short-press lock toggles |
| `_last_ota_check_ms` | `uint32_t` | `0` | 2 s BLE `is_ble_active()` poll baseline. Cloud owns Wi-Fi check timing. See [Firmware Update (OTA)](#firmware-update-ota) |
| `_ota_committed` | `bool` | `false` | True once a transfer committed (full quiesce + "Updating firmware…" paint ran). Gates `exit_ota()`'s full-resume + queue-drain vs the lightweight cloud re-arm |

Every boot starts with default session state; only a pending one-shot tracking
start requests a new session during initialization.

## Event Loop

The `run()` method is an infinite loop using queue-timeout polling for timers:

1. **Sleep check** — when locked and the first measurement is done, attempt
   to enter deep sleep. Returns only when sleep conditions are not met (runtime
   policy or activity blocks sleep, or `sleep_ms < deep_sleep_threshold_ms`).
2. **Queue receive** — wait for the next event with a timeout computed from
   the nearest timer deadline.
3. **Dispatch** — route the event to its handler.
4. **Check timers** — fire any timer callbacks whose deadlines have elapsed.

## Timer Management

No dedicated timer tasks or callbacks. The orchestrator tracks deadlines
using `RTOS::get_time_ms()` and computes the queue-receive timeout from
the nearest deadline.

| Timer | Interval | Active When |
|---|---|---|
| PM pre-wake | `measure_interval - CONFIG_SENSOR_WARMUP_DURATION_MS` | PM asleep, sensitive services not paused; independent of MCU sleep eligibility |
| BLE refresh PM hold | `BLE_REFRESH_PM_HOLD_MS` (30000 ms) from command acceptance | Armed by an accepted BLE refresh; expiry and lifecycle cancellation clear it |
| Sensor (all groups) | `active_measure_interval_seconds(_tracking_state) * 1000` | PM ready, no measurement pending, sensitive services not paused |
| BMS full poll | `BMS_POLL_INTERVAL_MS` (30000 ms) | Sensitive services not paused |
| BMS status poll | `BMS_STATUS_POLL_INTERVAL_MS` (5000 ms) | Sensitive services not paused |
| External watchdog | `EXT_WDT_INTERVAL_MS` (60000 ms) | Always — never suppressed during a setup session |
| Inactivity | `auto_lock_seconds * 1000` | `auto_lock_allowed()`: unlocked, auto-lock > 0, no setup session, focus screen, Hardware Test screen, or Tracking Status |
| Tracking auto-stop | Selected session deadline on the retained monotonic clock | Countdown enabled, Recording or Paused; included in the queue timeout |
| Tracking Status | `TRACKING_STATUS_REFRESH_INTERVAL_MS` (5000 ms); rejected submissions retry after `TRACKING_STATUS_REFRESH_RETRY_MS` (100 ms) | Status visible, unlocked, and Recording or Paused |
| Snackbar refresh | `SNACKBAR_DURATION_MS + SNACKBAR_CLEAR_GRACE_MS` (3200 ms, one-shot) | Transient snackbar submitted, sensitive services not paused |
| Home feedback retry | `DISPLAY_FEEDBACK_RETRY_MS` (100 ms) | Rejected submission or BLE availability update pending on Home, background updates allowed |
| Accelerometer Test | `ACCEL_TEST_POLL_INTERVAL_MS` (500 ms) | Live Accelerometer Test screen open |
| Wi-Fi initial-connect / fallback | `WifiService::next_deadline_ms()` | While the service has armed a deadline (connection or recovery) |
| Connectivity handoff | 3 s debounce, 200 ms explicit-release drain, or cleanup retry | The connectivity state has a deadline |
| BLE connection window | 60 s | Auto-locked, no connected client, and BLE ready |
| BLE idle connection | `BLE_IDLE_TIMEOUT_MS` (60000 ms) | Locked, Idle, connected, and no blocking operation; see [Idle BLE Release](#idle-ble-release) |
| Local endpoint activation retry | `LOCAL_API_ACTIVATION_RETRY_MS` (5000 ms) | Wi-Fi service ownership + online after local HTTP or mDNS activation fails |
| BLE OTA poll | `OTA_BLE_POLL_INTERVAL_MS` (2000 ms) | BLE initialized + (authenticated client or latched `is_ble_active()`). See [Firmware Update (OTA)](#firmware-update-ota) |

Both the full BMS poll (`on_bms_timer()`) and the fast status poll
(`on_bms_status_timer()`) compare charging and power-source state before replacing
the cache. A change in `is_bms_charging()` or the BMS power source uses the same
feedback path: refresh the display and push a `{charging, bat_pct, bat_v}` Status
delta via `notify_charging_status()`. This also refreshes the BLE Read snapshot.
The full poll retains its Read-only Status update when no transition occurs;
the following fast poll does not repeat a transition already handled by it.
Safety shutdown takes precedence over charging feedback, and normal background
screen suppression applies. Full polling retains its own PMID recovery check;
the fast path requests a health check on a transition. Tracking transitions have
their own Status notifications.
GPS fix events update the internal GPS cache. Gaining or losing a valid fix
requests a background display update; coordinate, satellite-count, and 2D/3D
changes alone do not repaint Home. Rejected submissions use the Home retry path,
and menu, pairing, and setup suppression still applies. GPS Test continues to
refresh on every fix event. GPS events do not refresh or notify BLE Status
independently; clients poll Status for its GPS fields. See
[Status](../go_ble_client.md#6-status-characteristic) for the wire contract.

`compute_queue_timeout_ms()` selects the minimum remaining time across active
timers. Tracking Status and display-feedback deadlines clamp overdue candidates
to zero before selection. Other timers use unsigned subtraction and a final
`MAX_REASONABLE_TIMEOUT_MS` clamp; this is not a per-candidate overdue clamp.
`check_timers()` also calls
`_svc.wifi.tick(now)` to clear an expired-by-IP deadline latch or
synthesize a `WifiDisconnected{connection_lost}` when the bring-up
window expires without an IP. The external watchdog is intentionally
**not** suppressed during the session — without it, every other timer
being gated could leave `next == UINT32_MAX` and busy-spin the event
loop.

## Event Dispatch

Events are dispatched by type:

| EventType | Handler |
|---|---|
| `SensorDataReady` | `on_sensor_data(measures, origin)` — complete pending measurement/refresh, update current readings and consumers, and start a waiting peripheral sweep when ready; cache and record only scheduled results |
| `PmPreparationStarted`, `PmPrepared`, `PmSensorAsleep` | `on_pm_event()` — advance PM state, manage bus isolation, and continue a pending refresh or peripheral test |
| `ShakeDetected` | `on_shake_detected()` — check eligibility and event age, acknowledge once, request or reuse a measurement |
| `SensorTestDone` | `on_sensor_test_done()` — clear the pending-measurement flag, show the peripheral-test result if still relevant, or release an exited sweep |
| `GpsFixUpdate` | `on_gps_fix()` — cache GPS if `is_gps_active()` |
| `InputPress` | `on_input()` — touch flash on touch events, shutdown, lock/unlock, forward to UIManager |
| `UserStartTracking` | `start_tracking()` |
| `UserPauseTracking` | `pause_tracking()` |
| `UserResumeTracking` | `resume_tracking()` |
| `UserStopTracking` | `stop_tracking()` |
| `UserToggleGps` | Set `_gps_enabled` |
| `SettingsChanged` | `apply_settings_change()` |
| `ClearData` | `clear_data()` |
| `SaveTag` | `save_tag()` |
| `InactivityTimeout` | `on_inactivity_timeout()` calls `lock()` only when `auto_lock_allowed()` |
| `MeasurementTimer` | `check_timers()` (legacy event, re-checks all timers) |
| `WakeFromSleep` | No-op (handled in `init()`) |
| `BleConnected` | Push current measures/status/config, dismiss passkey overlay |
| `BleDisconnected` | Dismiss passkey overlay |
| `BleConfigWrite` | Decode config/command write and apply it |
| `BleHistoryWrite` | Decode history export or route naming request and delegate to BLE service |
| `BlePairingRequest` | Show passkey overlay |
| `BleAuthComplete` | On success (encrypted): mark onboarding done, dismiss overlay / leave setup session to Home. On failure: leave onboarding untouched; setup session returns to `Screen::GettingStarted` (stays active for retry), else dismiss to Home |
| `Co2CalibrationDone` | Show result snackbar, notify BLE command result, update display |
| `Co2AbcPeriodDone`, `TvocNoxLearningOffsetDone` | Report asynchronous sensor-setting outcomes |
| `WifiConnected` | `on_wifi_connected()` — outside provisioning, show bring-up success or reconnect feedback, activate local HTTP, and start/arm cloud |
| `WifiDisconnected` | `on_wifi_disconnected()` — disarm cloud and apply [disconnect policy](#disconnect-policy): automatic connection failures retry within the armed window; explicit setup and manufacturing have separate handling. |
| `WifiConnectionTimeout` | End a bounded connection window: open explicit setup or enter fallback; manufacturing uses its failure/reboot flow |
| `CloudStopped` / `WifiSuspendComplete` | Advance asynchronous connectivity cleanup |
| `BleProvisioningRequest` / `BleProvisioningScanComplete` | Admit or finish attached provisioning through `WifiService` |
| `ProvisioningStateChanged` | `on_provisioning_state_changed()` — update Provisioning page state, persist connectivity metadata (coercing `Cloud` control to `Local` when cloud is disabled), finish setup or the attached operation, reconcile ownership, and cancel failed setup without prior online |
| `PostMeasuresResult` | Log-only (result code) |
| `WifiOtaAvailable` | `on_wifi_ota_available()` — recheck eligibility, run the blocking Wi-Fi download, then reboot or resume |
| `FetchConfigResult` | Recheck cloud authority, merge supported scalar/correction fields, commit and activate the candidate, then asynchronously request changed CO2 ABC periods or TVOC/NOx learning offsets through `SensorProducer` |
| `LocalApiRequestReady` | Pop one epoch-matched local FIFO entry; apply config or dispatch CO2 calibration, LED Test, or GPS Test |
| `SerialCommandRequest` | Handle the USB production command through the orchestrator; see [Serial Command Service](serial_command_service.md) |

## Input Handling

`on_input()` processes input events with priority:

1. **Long press ButtonPower** — `shutdown()` with default reason (any lock
   state). Releasing after the long press powers off; holding the button
   through ship mode re-wakes the BQ25629 via `/QON` and cold-boots the
   device (battery-only hold-to-restart) — see
   [Power Management](power_management.md)
2. **Long press ButtonBoot** — `factory_reset()`, then reboot on success
3. **Short press ButtonBoot while `!onboarding_done`** —
    `enter_manufacturing_mode()`: skip the Getting Started guide and start
    transient factory Wi-Fi without changing saved Wi-Fi settings, so
    production can test a fresh unit without latching `onboarding_done`.
    Sets `_manufacturing_mode`, which preserves active measurement corrections
    but clears all other Go settings, routes, and Wi-Fi credentials at
    `shutdown()`. BLE bond deletion is a safe no-op after manufacturing entry has torn
    down the BLE host. Nothing else is persisted, so a reboot also returns to
    fresh onboarding.
4. **Short press ButtonPower while `_setup_session_active` or
   `_boot_splash_active`** — suppressed (no lock toggle); the setup
   instructions or cold-boot splash stay visible
5. **Short press ButtonPower** — toggle lock/unlock
6. **Locked** — touch shows "Unlock First" snackbar; other inputs ignored
7. **Unlocked** — forward to `UIManager::handle_input()`, then handle the
    returned `UIActionResult` (start/stop tracking, change Wi-Fi,
    provisioning confirm-switch / confirm-cancel, etc.)

Fuel-gauge learning starts only through **Settings → Hardware Test → Battery
Calibration → Yes**. The `ArmFgLearning` UI action saves factory state (`Charge`,
cycle 1) and reboots into the dedicated factory path. The orchestrator owns none
of the learning run; see [`fg_learning.md`](fg_learning.md).

Menu navigation and locking use `update_display(wait=true)` to wait for the
previous refresh before submitting the new frame. Unlock submits without waiting
and retains rejected feedback for a Home retry. Neither path waits for its new
frame to finish painting. See [Display Update](#display-update).

The `UIAction::ConfirmSwitchProvisioningTransport` case is handled
inside the dispatch switch and returns early, bypassing the catch-all
render. The case body latches `ProvisioningUiState::SwitchingTransport`,
runs `update_display(wait=true) + DisplayService::flush()` so the
"Switching to ..." ack is painted before the transport flips, then
calls `_svc.wifi.switch_provisioning_transport()`.

## State Transitions

### lock()

Sets Locked and returns Home unless the boot splash is still visible.
It calls `update_display(true)` so a busy worker cannot drop the frame.
This waits for the previous operation, not completion of
the new frame. Manual locking bypasses auto-lock eligibility; sleep eligibility
is checked on the next loop iteration. Auto-lock opens a pending 60-second BLE
connection window; manual lock does not. A connected client keeps BLE available
until disconnect or [idle release](#idle-ble-release).

### unlock()

Sets `LockState::Unlocked`, resets the inactivity timer, shows the Unlocked
snackbar, and submits the current display values. Unlock itself does not request
a measurement or wake PM; boot acquisition, the scheduled timer, and accepted
shake or BLE refreshes control measurement requests. Rejected display feedback is
retained for retry on Home. Unlock closes any auto-lock connection window and
reconciles BLE ownership.

### Tracking Lifecycle

Manages route lifecycle through `StorageService`. Start and Resume reject
setup/provisioning and OTA conflicts. Tracking is available independently of
the saved Wi-Fi preference.

`start_tracking()` rejects an existing session. If activating GPS would require
waiting more than one minute for the receiver to wake, it saves a one-shot start
intent and requests a silent system power reset before creating a route. See
[starting tracking while GPS sleeps](gps_service.md#starting-tracking-while-gps-sleeps).
Otherwise it generates a unique five-digit ID and opens the route. Failure leaves
Idle and reports a storage error. Success sets Recording, reconciles the Tracking
interval and connectivity, starts GPS if required, and publishes BLE status.
Recording continues if session metadata initialization fails or GPS has yet to
acquire a fix. See [Route Session Metadata](storage_service.md#route-session-metadata)
for initialization retries and clock corrections.

Recording and Paused both retain BLE availability and stop Wi-Fi, including driver
release. The saved Wi-Fi preference remains unchanged. Stopping the session
restores Idle policy and cadence.

`pause_tracking()` changes Recording to Paused, flushes/closes the route with
`end_route()`, and retains the session ID. It shows `"Tracking paused"` on success
or `"Paused - storage sync failed"` on failure and publishes `trk=2`. A failed
sync/close returns `false` but still leaves the session Paused with its file
closed. Repeating Pause while Paused succeeds without another state notification.

`resume_tracking()` reopens the retained file through `resume_route()` before
changing Paused to Recording. Failure leaves the session Paused and shows
`"Can't resume - storage error"`; success shows `"Tracking resumed"` and publishes
`trk=1`. Repeating Resume while Recording succeeds without another state
notification. Pause and Resume both return `false` when Idle.

Pause and Resume keep GPS running according to `GpsMode`, including
`OnWhenTracking`. Live measurements, chart cache, BLE Measures, and existing
History export continue. Paused sessions
remain protected from History deletion until stopped.

`stop_tracking()` accepts Recording or Paused. It calls `end_route()`, sets Idle,
clears the session ID, deactivates GPS if no longer needed, and shows
`"Tracking stop = NNNNN"`. It clears the countdown and publishes Idle status with
the stop reason; see the [Status contract](../go_ble_client.md#6-status-characteristic).
The stop path remains best-effort and does not propagate close errors.

The "actually recording" state is derived, not stored:

```cpp
bool Orchestrator::is_recording() const {
    return _tracking_state == TrackingState::Recording && _svc.storage_service.is_route_active();
}
```

`on_sensor_data()` uses `is_recording()` to gate route writes. BLE Status APIs
receive the enum and session ID, and derive the legacy `tracking` flag as true
for Recording or Paused. Clients use `trk` to distinguish the three states;
`tracking` remains a compatibility field.

`on_sensor_data()` calls `storage.append_route_point()` but discards the
return — the storage layer logs the underlying error, and the session
keeps running so subsequent appends can retry against a recovered NAND.
A failed explicit Resume keeps the session Paused so the user can retry or Stop. Active sessions prevent deep sleep.

#### Tracking Auto-Stop

`TrackingSession` owns the optional auto-stop deadline. The orchestrator samples
the remaining minutes when it refreshes BLE Status or builds the UI context.
Start defaults to no deadline. A duration from 1 to 1440 minutes sets it relative
to session creation; a duration update replaces it relative to the time the
command is applied. Zero cancels auto-stop without ending the session. Updates
require Recording or Paused and do not create a new route or change its cadence.

The deadline uses `RTOS::get_retained_time_ms()`, so GPS/UTC corrections do not
move it. Pausing leaves the deadline running. `compute_queue_timeout_ms()`
includes the remaining time; `check_timers()` checks expiry after the watchdog
and before the Tracking Status lifecycle. Expiry uses the normal stop path with
`TrackingStopReason::Duration`, publishing a Status transition without a command
result. This is serviced by the event loop, not a separate timer task.

Stop and boot clear the deadline. Only the requested duration for a pending
[GPS start reset](gps_service.md#starting-tracking-while-gps-sleeps) is carried
through NVS; an existing session is never resumed by reboot. The
[UI manager](ui_manager.md#tracking-duration) owns picker and label behavior;
the [BLE reference](../go_ble_client.md#tracking-duration) owns command validation
and notifications. Local HTTP has no tracking-duration interface.

#### Tracking Timing Helpers

[`go_types.h`](../main/go_types.h) defines the plain `TrackingTiming` value and
its invalid sentinel. [`go_type_helpers.hpp`](../main/go_type_helpers.hpp)
provides the pure, header-only operations, including `tracking_session_active()`.
Helper users include the `.hpp` explicitly; data-only users need only the `.h`.
There is no compiled helper source or support library. Focused tests live in
[`go_types.tests.cpp`](../tests/go_types.tests.cpp).

The orchestrator owns `_tracking_timing` and includes it in
`RtcAppState::tracking_timing` for active sessions. Derived durations are exposed
on the Tracking Status screen through a by-value snapshot; BLE and the local
HTTP API do not expose them. The timing hooks do not change tracking commands,
GPS operation, or route-error decisions.

The value contains four `uint32_t` fields, totaling 16 bytes:

- `session_started_s`: original session-start anchor, including pauses when
  calculating elapsed time.
- `recording_accumulated_s`: the sum of completed recording segments.
- `recording_started_s`: the current recording-segment anchor; invalid while
  paused. Active duration adds this segment to the accumulated duration.
- `last_record_s`: the last caller-confirmed accepted write, not a guarantee
  that the record was synchronized to storage.

All timing uses monotonic seconds supplied by the caller, not GPS or wall time.
`tracking_seconds_from_ms()` divides retained milliseconds before narrowing,
avoiding the 32-bit millisecond rollover at about 49.7 days. It reserves
`TRACKING_TIME_INVALID_S` (`UINT32_MAX`) for unknown values and rejects an
unrepresentable conversion. Zero remains valid. The helpers subtract
whole-second anchors; subsecond fractions are discarded, including across
pause/resume segments.

Successful Start initializes timing from `RTOS::get_retained_time_ms()`.
Pause accumulates the active segment at the state transition, even when the
subsequent route close reports failure. Resume establishes the next segment
only after the existing reopen succeeds. Failed Start/Resume and repeated
Pause/Resume leave timing unchanged. Stop, Clear Data, and successful factory
reset clear the timing value with the existing session lifecycle.

For scheduled route writes, the orchestrator samples retained time and compares
the existing writer count immediately before and after append. Count advancement
timestamps an accepted record even when append subsequently reports a sync
failure. Rejected writes, manual Refresh measurements, and paused measurements
do not update the timestamp. These counts are temporary observations, not a
second persistent counter. The timer-wake fast path writes no route points.

Boot clears session timing. A silent tracking restart starts new timing only
after a new route opens; existing route files do not restore these live anchors.

The caller must supply nondecreasing timestamps and own the actual tracking
lifecycle. Helpers reject invalid or inconsistent inputs without changing the
value; duration queries return the invalid sentinel instead of underflowing or
wrapping. They check against retained anchors, not a separate last-observation
timestamp. The record helper additionally takes the actual `TrackingState` and
is called only after confirming a write was accepted. A valid accepted-record
timestamp can recover even when accumulated recording duration is unknown.

If a timing helper rejects an actual transition, recording behavior still follows
the existing lifecycle: Start leaves all timing unknown; Pause/Resume invalidate
only the recording accumulator and segment anchor. An accepted write with an
invalid timestamp invalidates only `last_record_s` rather than retaining the
previous point's age. No new retry, stop, repair, or shutdown policy is introduced.

#### Tracking Status Snapshots

Tracking → Status exposes the current session while Recording or Paused.
While Status is visible and unlocked, `build_context()` reads retained time and
queries `try_get_session_point_count()` once per snapshot. It returns derived
durations and a count with separate validity; unknown is not zero. Counts are
not retained in RTC, and no extra sensor or GPS readings are requested.

UI tracking state is synchronized after boot session initialization, before
display updates, and before the final sleep render. Input uses that maintained
state. Pause, Resume (including reopen failure), and Stop use waiting display
updates; Pause/Resume preserve the Status view, and Stop returns it to Main Menu.

`auto_lock_allowed()` supplies one eligibility policy for scheduling and timeout
handling. Status is exempt, but manual locking and safety shutdowns remain
available. Leaving Status starts a fresh configured timeout once, including
after remote Stop; repaints and Pause/Resume do not extend it. The saved setting
is unchanged. Tracking Status is available during Recording and Paused sessions.

Entry, input, and tracking changes repaint immediately. The timer loop observes
page entry/exit through `sync_tracking_status_lifecycle()`: entry arms a
five-second deadline; exit cancels it and restarts inactivity.
`refresh_tracking_status()` submits without waiting, then schedules the next
periodic refresh after five seconds or retries a rejection after 100 ms.
Manual redraws do not restart this schedule. Lock, Stop, and sleep cancel it;
refreshes preserve the view, cursor, and inactivity baseline.
Outside Status, its handlers are skipped once exit cleanup is complete.

### Runtime Policy

`GoRuntimePolicy` derives interval, GPS, Wi-Fi, and sleep eligibility from saved
settings, `TrackingState`, and runtime Wi-Fi fallback. `reconcile_runtime()`
synchronizes tracking UI and connectivity; when cadence must reset, it
recomputes corrected readings, resets the measurement baseline, prepares PM,
and requests a scheduled measurement.

Idle uses the Idle interval; Recording and Paused use the Tracking interval.
Wi-Fi is allowed when enabled and Idle. Sleep policy allows Idle with Wi-Fi off
or in fallback, subject to the additional activity gates in [Sleep Cycle](#sleep-cycle).
The policy has no dependence on sensor completion for Wi-Fi recovery.

### Connectivity Ownership

`reconcile_connectivity()` centralizes ownership transitions. Event handlers
invoke it after relevant state changes; measurement handlers do not start Wi-Fi
fallback or recovery. Connection permission, service permission, and BLE need
are separate predicates because a station can remain connected during BLE use.

| Condition | Connection and Service Policy |
|---|---|
| Idle, Wi-Fi enabled, locked, no BLE requirement | Wi-Fi owns cloud and optional local HTTP/mDNS |
| Unlocked or connected BLE client | BLE owns interaction; retain an eligible Wi-Fi station, suspend cloud/local HTTP/mDNS |
| Recording or Paused | BLE remains available; stop Wi-Fi and release its driver |
| Wi-Fi disabled or connection window exhausted | Stop Wi-Fi; Idle can sleep after other activity gates clear |
| Setup, active provisioning, OTA, shutdown, or manufacturing | Dedicated flow pauses normal handoffs |

An unlock starts a three-second Wi-Fi-to-BLE delay. Relocking before expiry can
cancel it. Handoff requests cloud stop and waits for `CloudStopped`, then requests
Wi-Fi service suspension and waits for `WifiSuspendComplete`. The persistent
Wi-Fi worker prevents HTTP/mDNS teardown from blocking the input loop. Cleanup
failure retries before BLE starts. Tracking selects driver release; Idle with
Wi-Fi enabled selects service-only suspension.

When BLE activation succeeds, including after cleanup or an initialization
retry, the orchestrator marks display feedback pending. An intervening UI frame
satisfies it; otherwise the timer loop submits the current state on Home and
retries if the display is busy. Already-active BLE does not request another
repaint during reconciliation. Normal menu, focus-screen, and setup-session
suppression still applies.

Auto-lock opens a 60-second connection window once BLE is ready. It does not run
while unlocked, connected, or tracking. Unlock, client connection, and Tracking
close the window. Manual lock does not create one. After the window expires or
a client disconnects while locked, advertising is suppressed during the
three-second return delay before Wi-Fi services resume or the device becomes
sleep-eligible.

Starting that return delay marks display feedback pending so Home removes the
available BLE icon when advertising stops, without waiting for stack teardown.
A busy display retries the current state. An existing link keeps the BLE icon
visible; authentication still selects its connected glyph. Unlocking during the
return delay restores advertising and marks the new availability for display.

An accepted `release_ble` locks the device, closes the window, disables advertising,
and allows 200 ms for the result notification before teardown. It skips the normal
return delay. Tracking, export, setup/provisioning, and OTA make release busy.
See [BLE commands](../go_ble_client.md) for the client contract.

Full BLE teardown detaches provisioning, clears the OTA disconnect observer,
tears down OTA GATT, and deinitializes the data server. Service-only Wi-Fi
suspension retains the existing station and reconnect deadlines, so returning
ownership can restart services without reconnecting to the AP.

#### Idle BLE Release

`check_timers()` evaluates the connected-client idle timeout before reconciling
connectivity. The existing 50 ms connectivity poll services it. Eligibility
requires BLE ownership, an initialized connection, Locked controls, and Idle
tracking. Active History export, pending CO2 calibration, setup/provisioning,
OTA, shutdown, manufacturing, or paused sensitive services disable the timer.

Accepted Config and History handlers record activity after processing returns;
provisioning and OTA completion also restart the interval. Ineligible periods
clear the baseline. Pending Config, History, or attached-provisioning writes
defer expiry until their events are dispatched; timer checks never consume them.

At expiry the orchestrator closes the connection window and disables advertising
so an early peer disconnect cannot reopen it. It sends the Status disconnect
notice and waits 200 ms before calling `stop_ble()`. Once BLE is down, it
discards any OTA START received during the wait and sets ownership to Off.
It requests a background display update with `wait=true` because teardown
suppresses the normal disconnect callback. Connectivity reconciliation then
selects the next owner, and the [sleep policy](#sleep-cycle) determines when
Go can sleep. See the [BLE client reference](../go_ble_client.md#idle-connection-timeout)
for timeout activity and reconnect behavior.

### apply_settings_change()

Called when the UI signals a setting was changed. `UIManager::apply_to_settings()`
converts UI selections into a candidate `GoSettings`. The shared activation path
validates and saves it before applying runtime changes: GPS activity, sensor
timing, display corrections, LEDs, buzzer, cloud policy, and sensor settings.
On validation or persistence failure, the UI is resynchronized from the unchanged
active settings. BLE, local HTTP, and cloud updates use the same activation
boundary after their source-specific checks.

On activation, `apply_settings_runtime_delta()` synchronizes UIManager before
runtime effects can submit intermediate frames. Rendering therefore uses the accepted display preferences
throughout the transition. See
[Frame Inputs and Settings](ui_manager.md#frame-inputs-and-settings).

A Home Assistant (Local Server) change updates Wi-Fi power saving and calls
`activate_local_endpoint()`. Enable starts HTTP and mDNS when connected; Disable
revokes API access, discards queued requests, cancels activation retries, and
stops the endpoint. Wi-Fi service entry applies the saved preference; reconnects
and provisioning handoff respect it. Manufacturing keeps the endpoint disabled
and Wi-Fi power saving enabled regardless of this preference.
See [Local Server](local_server.md).

### Measurement Logging

The saved `log_measurements` preference controls raw logging only while tracking
is Idle. `on_sensor_data()` appends scheduled samples with UTC and the latest
battery percentage; Refresh, Recording, and Paused samples are excluded. GPS
and display corrections are not included. The chart cache remains independent.

`build_context()` sets `logging_active` when the saved preference is enabled
and tracking is Idle. The display uses it for the
[hollow-ring indicator](display_service.md#status-bar--tracking-and-logging-indicators),
which remains active between samples and does not acknowledge storage writes.

| Transition | Measurement Log Action |
|---|---|
| Cold boot | Finish the selected log; next append creates a new file |
| Sleep wake with logging enabled | Resume the sequence from RTC when nonzero |
| Logging preference changes | Finish the current log after successful settings persistence |
| Tracking starts | Close before an optional GPS power reset and before opening the route writer |
| Tracking stops | Clear the selected measurement sequence; next Idle append starts a new file |
| Deep sleep | Close, then retain the sequence in `snapshot_state()` |
| Shutdown | Close before power-off or charging-only reboot |

Closing retains the selected sequence; finishing clears it. Neither deletes
the file. File creation, rotation, resume recovery, and automatic deletion belong
to [StorageService](storage_service.md#measurement-log-lifecycle).

The timer-wake fast path in `GoApp` bypasses this event loop. It resumes the
retained log, appends its acquired sample with freshly polled battery state,
and closes before returning. `run_fast_path()` retains the resulting sequence,
including rotation, before sleep or promotion. The existing measurement handoff
avoids writing that sample a second time during interactive initialization.

Append and sync failures are logged without a snackbar. They do not roll back
the saved preference, prevent tracking start, or block sleep/shutdown. Buffered
records may be lost after a failed sync; future eligible measurements still
attempt logging. Route creation retains its own success/failure checks.

### update_back_led_indicator()

Uses corrected PM2.5 for AQI or the unchanged CO2 reading, validating the selected
field before rendering. Invalid data clears the back LEDs without fallback.
Measurements, settings activation, and diagnostic/melody restoration call this
helper; callers preserve diagnostic ownership guards. See
[LED Service](led_service.md#selected-indicator).

### clear_data()

Stops tracking if active, ends BLE History to release download protection, then
attempts measurement-log deletion, chart-cache cleanup, and route deletion.
Each cleanup is attempted even if an earlier one failed. Successful deletions
are not rolled back. The result and snackbar indicate success only when both
file groups were cleared. BLE status is refreshed when connected.

The logging preference is unchanged, so subsequent scheduled Idle samples can
create logs again. Sequence allocation is preserved across Clear Data.

### factory_reset()

Calls `clear_data()`, writes default `GoSettings` to NVS (which zeros
`disable_cloud` and `static_ip`), calls `WifiService::clear_credentials()`
to erase all saved networks and reset online latches,
deletes all stored BLE bonds, resets runtime state back to Wi-Fi off + Idle +
Locked, updates the display, and returns success/failure. Normal reset callers
clear measurement corrections; manufacturing-mode and serial-command resets
retain them. Bond deletion is a safe no-op after Wi-Fi setup has torn down the Go
BLE service. Callers reboot on success except the serial command path, which
returns its result without rebooting.

Data or bond cleanup failure returns failure before default settings are
activated. Earlier deletions and Wi-Fi credential removal are not rolled back.

### shutdown(reason)

Shutdown pipeline for the interactive application. Takes an optional
`ShipModeRequest` reason (default `None` for user-initiated shutdown). Fast-path
and charging-only boot have their own shutdown handling in `GoApp`.

1. Mark shutdown active and stop the accelerometer worker. In manufacturing,
   reset settings and stored data while preserving measurement corrections.
2. If a BLE client is connected, push a `disc` Status notice
   (`notify_disconnect()` — `overheat` / `low_batt` / `user`) so the client knows
   the link is about to drop. Both high- and low-temperature shutdowns use the
   legacy `overheat` value for protocol compatibility. Sent early so it drains
   before power is cut.
3. Show the reason-specific shutdown screen — all variants share the
   same unified template (brand header + icon + title/action/detail):
   `Screen::ShutdownDischarge` for `OverDischarge`,
   `Screen::ShutdownTemperature` for `OverTemperature`,
   `Screen::ShutdownTemperatureLow` for `UnderTemperature`,
   `Screen::ShutdownUser` for user-initiated long-press
4. Queue the shutdown frame with `update_display(wait=true)` and
   `DisplayService::flush()` so the e-paper paint is complete before continuing
5. Persist state: stop tracking if active, back up chart cache, and flush/close
   the measurement log
6. Isolate the PM bus with `set_pm_power(false)` and stop the GPS worker without
   sending sleep. Queue `back_off()` when back-LED brightness is not `Off`.
7. Slow down before power cut (`SHUTDOWN_POWER_OFF_SETTLE_MS`, 500 ms) so the
   painted reason screen remains visible, the `disc` notice can drain, and the
   LED worker has time to apply the off command before reboot or power-off
8. User shutdown with confirmed external input saves `ChargingOnlyRequested`
   and calls `PowerService::reboot()` for a timer-woken charging-only boot.
   Battery-only user shutdown and protective shutdowns call
   `PowerService::shutdown()` for ship mode, with deep sleep as fallback.

A measurement-log sync failure is logged and shutdown continues. Manufacturing
shutdown also continues if its factory-reset attempt fails.

EDV and high- or low-battery-temperature safety trips are detected by
`poll_bms()` and signalled via `PowerSnapshot::ship_mode_request`. Invalid NTC
disables charging but does not create a ship-mode request. The orchestrator
checks the request in `on_bms_timer()` and routes to `shutdown(reason)`. The `disc` notice informs a connected BLE client before shutdown.

## Wi-Fi Networking

The orchestrator owns Wi-Fi admission, setup UI, bounded failure policy, and
service pause/resume. `WifiService` owns listener, routes, mDNS, provisioning
manager, and radio mechanics. See [Wi-Fi Service](wifi_service.md).

### Local API Integration

`GoApp` constructs `GoLocalApiService` as the `LocalServer` measures, config,
and action provider. The service returns mutex-protected orchestrator snapshots
and reads the shared `airgradient-common` retained uptime utility when system
information is requested:

- `init()` publishes the active settings, corrected measurement view, and an
  absent Wi-Fi RSSI.
- Every `SensorDataReady` publishes the new corrected measurement snapshot.
  Measurements do not affect uptime. Cloud, storage, and BLE continue to
  receive raw measurements.
- `get_system_info()` reads the retained uptime independently of snapshot
  publication, measurement validity, and correction reapplication.
- Every activated settings candidate republishes config and measurements, so a
  correction change immediately updates both local GET resources.
- Local endpoint activation and reconnect publish the current RSSI. Disconnect,
  factory reset, and Wi-Fi service teardown clear it.

Config PUTs containing an actual setting update and supported actions cross into
the orchestrator through a four-entry FIFO. Effect-free config partials are
accepted without queue admission. For queued work, the HTTP task validates and
appends one `LocalApiRequest`, then posts one non-blocking
`LocalApiRequestReady` event containing the queue epoch. A failed central queue
send rolls the append back and returns busy. The orchestrator pops one FIFO item
for each matching event. Clearing the FIFO increments its epoch, so stale events
already in the central queue become no-ops.

`configuration_control` is checked both when a local config request is admitted
and when the orchestrator consumes it. `Cloud` rejects local changes except an
exact control-only recovery to `Local` or `Both`; `Local` and `Both` accept
normal local updates. The second check prevents an already-queued request from
crossing a newer authority change. Accepted candidates are fully validated and
committed to NVS before runtime state and snapshots change. CO2 actions use the
same FIFO but have no calibration busy or duplicate gate; the final result is
determined asynchronously by `SensorProducer`.

The following activation paths apply when Local Server is enabled outside
manufacturing. Manufacturing always disables admission, stops HTTP/mDNS, and
cancels activation retries.

| Lifecycle Point | Local Endpoint Behavior |
|---|---|
| Enter Wi-Fi ownership | Set API access to `Disabled`; no listener exists before an IP transition |
| Direct STA got-IP | Register local routes, start/retain the listener, publish RSSI, set `ReadWrite`, then start mDNS |
| Enter provisioning | Disable admission, clear queued local requests, and let `WifiService` release the local endpoint before provisioning takes the shared listener |
| Provisioning `Connected` | Return Home unlocked; local API activation waits until Wi-Fi owns services |
| Runtime disconnect | Cancel activation retry and clear RSSI, but retain routes, listener, admission, and request epoch for reconnect |
| Runtime reconnect | Idempotently ensure HTTP and mDNS, refresh RSSI, and keep existing routes/listener |
| Leave Wi-Fi ownership | Disable admission, clear queued requests, stop cloud, then let Wi-Fi teardown stop mDNS, listener, and routes |

HTTP activation failure keeps access `Disabled` and retries the complete
activation every 5 s while Wi-Fi owns services and is online. An mDNS-only failure leaves
HTTP admitted as `ReadWrite` and retries only the missing discovery step on the
same cadence. Disconnect cancels the retry; the next got-IP starts activation
again.

### Setup Session Lifecycle

Enabling Wi-Fi from off to on requests explicit setup once current work permits
it. `enter_wifi()` silently unlocks and opens a setup session. Saved credentials
show a connection screen; missing credentials or a failed attempt open the
provisioning page. If data BLE is initialized, setup attaches to that connection.
Otherwise it starts standalone BLE setup. Switching to the captive portal tears
down data BLE first.

Cold boot with Wi-Fi enabled and no saved networks also opens setup. Cold boot
with saved networks uses automatic connection and falls back to power-saving
operation on failure; it does not open setup solely because that attempt failed.

Success returns Home unlocked. Cancellation disables Wi-Fi but retains saved
networks. A scan or credential write over already-enabled Wi-Fi uses attached
provisioning without opening setup. See
[attached BLE provisioning](wifi_service.md#attached-ble-provisioning).

### Session State Helpers

`begin_session_if_needed()` silently unlocks and clears stale snackbars; auto-lock
stays disabled while the session is active. `leave_session_to_home()` clears the
session gate, resumes paused services, rebases periodic clocks, and returns Home.
`cancel_wifi_setup()` persists Wi-Fi off and finishes the session. The Getting
Started page uses the same session gate, but does not pause sensors for provisioning.

### Service Pause and Resume

`pause_provisioning_sensitive_services()` is called inside
`enter_provisioning_page()` immediately before
`WifiService::start_provisioning()`. It stops the sensor producer,
stops the GPS worker while leaving an active receiver running, puts PM to sleep,
and isolates its I2C bus. Stopping workers releases memory needed by the
provisioning transport; bus isolation does not cut the PMID supply.
It also cancels pending shake and BLE refreshes, clears the BLE PM hold, and
clears the pending-measurement and sensor-test flags;
PM state becomes `Asleep` after stopping the producer with PM sleep enabled.
`resume_provisioning_sensitive_services()` reconnects the PM bus, restarts the
sensor producer and GPS, sets PM state to `Preparing`, and requests one
immediate scheduled measurement so the post-resume display refreshes promptly.
The pause is idempotent — the
STA-only `Screen::Info` bring-up phase never triggers it.

Sensor-measurement, BMS full poll, BMS status poll, PM pre-wake, and
snackbar-refresh deadlines are all gated on
`_provisioning_sensitive_services_paused`. The auto-lock deadline is
gated on the broader `_setup_session_active` so users on
`Screen::Info` (where polls still run) are not auto-locked out.

### Disconnect Policy

`on_wifi_disconnected()` first checks connection eligibility. Own teardown
(`requested_by_user`) is ignored. Other reasons disarm cloud and clear RSSI.

| Context | Failure Policy |
|---|---|
| Explicit Wi-Fi setup, saved-network attempt | Open the provisioning page |
| Automatic initial connection with an armed window | Retry every non-user disconnect reason within the original 30-second window; enter fallback on expiry |
| Automatic initial connection without an armed window | Enter runtime Wi-Fi fallback |
| Previously online | Schedule delayed retries within a shared 30-second recovery window; enter fallback on exhaustion |
| Manufacturing startup | Wait for the 15-second factory window, paint failure, hold one second, and reboot to onboarding |
| Manufacturing after successful IP | Retry the transient factory network |

`enter_wifi_fallback()` preserves the saved Wi-Fi preference and reconciles
radio shutdown. It allows Idle power saving when activity gates clear. While the
orchestrator remains awake, sensor deadlines do not restart Wi-Fi. Explicit
Wi-Fi re-enable or a later interactive startup permits a new connection attempt.
A timer wake that returns directly to sleep never starts the orchestrator; see
[timer-wake scanning](power_management.md#fast-path-timer-wake). Successful IP
clears fallback and recomputes corrections.

Automatic retries include authentication, handshake, association, DHCP, and
AP-not-found failures, even before the first successful IP. Retries do not renew
the connection deadline. See [retry timing](wifi_service.md#runtime-reconnect)
for the service-owned delay and deadline behavior.

### Provisioning Event Routing

During explicit setup, `Started`, `Connecting`, and `ConnectFailed` update the
provisioning page. `Connected` persists `disable_cloud` and `static_ip`, paints
success, holds it, and returns Home unlocked. Attached setup retains its BLE
connection; standalone setup tears its transport down. A `Stopped` event before
any successful connection cancels setup. Attached GATT detachment alone is not
setup cancellation.

Outside setup, attached success persists metadata, finishes the operation while
retaining the station, and follows normal connected-event handling. Attached
failure finishes the operation and follows normal disconnect policy. Enabling
`disable_cloud` also changes Cloud-only configuration control to Local.

### STA-Only Success

`on_wifi_connected(ip)` ignores events when connection policy disallows them or
standalone provisioning owns the connection. Otherwise it clears fallback and
updates correction snapshots. An explicit setup attempt paints and flushes
`Connected!` with the IP, holds it for one second, and returns Home unlocked.
A reconnect can show a snackbar on Home when Wi-Fi owns services.

After reconciling connectivity, `start_wifi_services()` runs only when service
ownership permits it: activate the optional local endpoint, start cloud, and arm
its first-post policy. A retained station under BLE ownership can be online while
those services remain stopped.

## Firmware Update (OTA)

OTA transfers run through [`OtaService`](ota_service.md) on the orchestrator
task. Cloud owns Wi-Fi availability checks; the orchestrator owns transfer
eligibility, quiescing, display updates, and reboot or resume.

### Transfer Triggers

BLE retains the 2 s poll in `check_timers()` using `_last_ota_check_ms`. It runs
with BLE initialized and an authenticated client or a latched `is_ble_active()`.
The latch keeps a START-then-disconnect transfer from being stranded after
authentication clears. While tracking is Recording or Paused, the poll calls
`discard_ble_start()` to silently clear a pending START without a response or
interrupting tracking. Otherwise it runs `run_ble()` after quiescing and painting.

Wi-Fi uses `WifiOtaAvailable` from cloud, which has finished its probe and
already disarmed itself. `on_wifi_ota_available()` requires Wi-Fi service ownership, online,
no setup session, and cloud enabled. If eligible, it feeds the watchdog and
calls `run_wifi_check()` with the lazy download-start callback. Otherwise it
re-arms cloud when Wi-Fi still owns services and is online. Cloud owns the initial and
hourly check deadlines; see [Cloud Service](cloud_service.md#ota-interaction).

### Blocking, Exclusive Model

Between the OTA trigger and the transfer's terminal the orchestrator main loop
never iterates — `compute_queue_timeout_ms()`, `check_timers()`, `dispatch()`,
settings activation, and `shutdown()` are all frozen. There is therefore **no
`_ota_active` gate**: exclusivity is enforced actively by `enter_ota()` stopping
services, not by a flag. Events that arrive while blocked share the depth-16
queue; send behavior depends on the producer. Many callbacks use non-blocking
sends, while sensor results and some worker paths wait for queue space.
Stopping workers reduces production during OTA; it does not make all sends
non-blocking. A committed `exit_ota()` drains buffered events as obsolete.

### Quiesce, Commit, and Resume

| Helper | Role |
|---|---|
| `enter_ota()` | Full quiesce (no display work): downgrade local API `ReadWrite` to `ReadOnly` while preserving other access states, discard its FIFO, pause sensitive services, disarm cloud (not `stop()`), and reset the watchdog. Up front for BLE; lazy for WiFi |
| `paint_updating_firmware()` | `Screen::Info` "Updating firmware…" + `update_display(wait=true)` + `flush()` |
| `on_ota_download_started()` | WiFi commit edge (first `Downloading` tick): `enter_ota()` + paint + set `_ota_committed`. Passed to `run_wifi_check()` via a thin forwarder |
| `finish_ota(status)` | Terminal dispatcher (see table below) |
| `exit_ota(snackbar)` | Non-rebooting resume; branches on `_ota_committed` |

The Wi-Fi download attempt defers `enter_ota()` and painting until its first
`Downloading` tick: the image GET can still be declined after the availability
probe. A BLE `START` quiesces and paints before `run_ble()`.

On a committed Wi-Fi download, an already-active local HTTP listener and
mDNS remain active while STA stays connected, but mutating providers are gated
to `ReadOnly` and queued mutations are discarded. Cached measures/config GETs
remain available while the orchestrator is blocked. A previously disabled
endpoint remains disabled. A non-rebooting committed terminal restores the
exact prior access; the speculative no-image path never changes local access or
clears its FIFO.

`finish_ota()` is the only place reboot-vs-resume and the snackbar are chosen:

| `OtaStatus` | Action |
|---|---|
| `Ok` | Paint "Restarting…" (wait + flush), then `reboot()` — no `exit_ota()` |
| `UpToDate` / `Declined` | `exit_ota(nullptr)` — silent resume |
| `Aborted` | `exit_ota("Update cancelled")` — explicit phone ABORT only |
| `TransportError` / `FlashError` / `InvalidImage` / `ServerError` / `InvalidArgument` | `exit_ota("Update failed")` |

`exit_ota()` branches on `_ota_committed`:

- **Committed** (BLE, or WiFi after a download): drains the event queue first
  (obsolete buffered events), `resume_provisioning_sensitive_services()`,
  `rebase_periodic_clocks()`, restores pre-OTA local API access under Wi-Fi service ownership,
  re-arms cloud with `arm(false)` when `wifi.is_online()` (cloud was only
  disarmed, so no `start()` is needed), then sets the snackbar, resets to
  `Screen::Home`, and renders once.
- **Lightweight** (a no-op WiFi check): does **not** drain (preserves buffered
  input as real user intent), guarded no-op resume, `cloud.arm()` only when
  online, and renders a snackbar over the current screen only if one was set.

The committed and lightweight paths now share the same cloud handling
(`disarm()` on entry, `arm(false)` on resume); `_ota_committed` governs the queue
drain, sensor resume, local-access restore, and `Screen::Home`
restore.

### BLE Co-Registration and Disconnect Forwarding

`init_ble_if_available()` registers the OTA GATT service between
`wifi.attach_ble_provisioning()` and `start_advertising()` (the same window the
Wi-Fi provisioner uses). `setup_ble()` failure is non-fatal — log,
`teardown_ble()`, keep advertising without OTA. On success the orchestrator
installs a disconnect observer (`ble_service.set_disconnect_observer(...)`) that
forwards a central disconnect to `ota.handle_disconnect()` synchronously on the
NimBLE host task, so an in-flight transfer aborts before advertising restarts. A
`start_advertising()` failure rolls back the observer + OTA registration; the
observer is cleared by `stop_ble()` before BLE teardown.

No new event type is added — the BLE `START` is detected by polling
`is_ble_active()`, not by a queued event. See [`ota_service.md`](ota_service.md)
for the component-facing contract and edge cases.

## Display Update

### `update_display()`

Builds and submits a UI frame, returning whether the display accepted it.
Tracking Status lifecycle stays with its timer handlers. Frame preparation uses
a `BuildContext` and `DisplayValues` frame description:

1. Synchronize tracking state and clear any expired snackbar
2. `build_context()` — convert corrected `MeasuresAGo` to `Measures`, read and
   correct chart history, and collect battery, connectivity, and diagnostic
   inputs. `battery.is_plugged_in` comes from
   `bms_power_source_has_external_input()`. `connectivity.wifi_enabled` is true
   when the saved Wi-Fi preference is enabled or manufacturing is active;
   `connectivity.wifi_connected` also requires `wifi.is_online()`. Wi-Fi and BLE
   icons can appear together, including a disconnected Wi-Fi glyph during Tracking
3. `UIManager::build_values(ctx)` — combine those inputs with navigation and
   synchronized display settings to produce `DisplayValues`; see
   [Frame Inputs and Settings](ui_manager.md#frame-inputs-and-settings)
4. `DisplayService::update(values, wait)` — submit, optionally waiting for the
   previous refresh
5. On acceptance, clear pending feedback and start any new transient snackbar's
   lifetime. Cancel obsolete expiry timers when a message is dismissed or replaced

Every rejected display submission is retained for retry every 100 ms on Home
when background updates are allowed, including status-icon and measurement
updates without a snackbar. BLE availability changes also mark feedback pending.
Intentionally suppressed background updates do not submit a frame or arm a retry.
Retries rebuild current state; any accepted render satisfies them, so newer
input can replace or dismiss pending feedback without replaying an old frame.
Snackbar expiry starts after submission succeeds, not after painting completes.
The expiry handler requests clearing only when a message actually expired and
the last accepted frame contained one. Menu and special-screen suppression stay
in effect; see [Snackbar Lifecycle](ui_manager.md#snackbar-lifecycle).

The `BuildContext` requires a `const Measures &` reference. The orchestrator
maintains a `mutable Measures _display_measures` member that is populated
from the cached `MeasuresAGo` each time `build_context()` is called.

### Datetime Status

`build_context()` evaluates `is_utc_time_valid(time(nullptr))` for every frame
and supplies the result as `datetime_valid`. There is no separate cached
validity flag or periodic validity timer. The display owns the
[missing-datetime symbol and validity threshold](display_service.md#status-bar--missing-datetime).

GPS and BLE time aiding can set the system clock; Go has no network time-sync
path. Outside GPS Test, `on_gps_fix()` requests a background display update
when a GPS timestamp first becomes valid and system UTC is valid, even if
position-fix validity has not changed. BLE `SetAiding` applies supplied UTC
and requests an update when system-time validity changes. These requests
follow the usual background suppression and busy-display retry rules.

Wake frames evaluate the current system clock rather than restore the previous
icon state. A clock that remains valid through sleep keeps the symbol hidden.

### Background Display Suppression

Ordinary display-update call sites are split into two categories:

**Direct** — call `update_display()` without the background-screen gate:
`on_input()`, `lock()`, `unlock()`, `start_tracking()`, `pause_tracking()`,
`resume_tracking()`, `stop_tracking()`,
settings activation, `clear_data()`, `factory_reset()`, `save_tag()`,
`shutdown()`, `on_co2_calibration_done()`, `on_ble_pairing_request()`.

**Background** — call `request_background_display_update()`:
`on_sensor_data()` when no refresh is pending, `on_ble_connected()`,
`on_ble_disconnected()`,
`on_ble_auth_complete()`, `on_ble_config_write()` (Set branch),
`on_gps_fix()` when fix validity changes or time is acquired outside GPS Test,
BLE `SetAiding` when system-time validity changes, `update_charging_feedback()`
from either BMS polling path,
snackbar refresh timer in `check_timers()`.

`request_background_display_update()` uses `background_display_update_allowed()`
to skip active setup sessions, pairing focus, and menu screens.

When the user is on any menu-navigation screen (MainMenu, Settings, Operations,
DisplayTouch, SettingsChoice, TagList, Confirm, About) or anywhere inside the
setup session (`Info`, `Provisioning`, `ProvisioningConfirm`), background
events still update data caches, send BLE notifications, etc. — only
the e-paper refresh is skipped. The display catches up on the next
user-initiated repaint (input, lock/unlock, returning to Home, or the
explicit `update_display(wait=true)` calls from the setup session
helpers).

Shake-refresh start, PM progress changes, and completion use
`update_refresh_display()`. This helper calls `update_display(wait=true)` on
Home and menus, skipping active setup sessions and the pairing focus screen.
It keeps refresh progress current and clears it even while a menu is open.
`try_refresh()` owns the progress text for physical shakes; BLE-only refreshes
do not create it. `update_display()` only builds and submits the current UI
snapshot.

### Drop-Free Renders for Critical Transitions

`update_display(bool wait)` forwards to
`DisplayService::update(values, wait)`. The session helpers and the
`Connected` event handler use `wait=true` so a new frame queues without
being dropped even when the worker is mid-paint on a prior frame. When
the next caller-observable action depends on the new frame having
finished painting (the 1 s `STA_RESULT_HOLD_MS` dwell on Info, the
component-side `POST_CONNECT_HOLD_MS` on Provisioning, the
`SwitchingTransport` ack before the transport flips, and both leave
helpers), the call is followed by `DisplayService::flush()` which spins
until `_worker_busy` clears.

The orchestrator does not choose refresh tiers (Full/Fast/Partial).
That decision belongs to `DisplayService::update()`, including the
[Home cooldown](display_service.md#home-cooldown).

## Sleep Cycle

### Entry

`try_enter_sleep()` requires a completed first measurement, Idle, locked state,
and Wi-Fi off or runtime fallback. BLE need, an open connection window, handoff
or cleanup, pending measurements, PM sleep/preparation transitions, setup/splash,
manufacturing, hardware tests, and OTA block entry. The producer finishes PM
transitions before teardown takes sensor ownership. `PowerService::decide_sleep()` subtracts awake time from
the Idle interval and returns Deep only when enough time remains.

The orchestrator records the planned wake deadline before teardown, then subtracts
teardown time before entering sleep. If teardown passes that deadline, the
remaining sleep is clamped to one millisecond. See [Power Management](power_management.md#sleep-type-selection).

### `prepare_for_sleep()`

```mermaid
sequenceDiagram
    participant O as Orchestrator
    participant W as Services
    participant D as DisplayService
    participant S as StorageService
    participant P as PowerService
    participant LP as LP Core
    O->>W: Stop accelerometer
    O->>O: Clear pending refresh and snackbar timers
    O->>D: Submit final frame without snackbars, wait=true
    O->>O: Save RTC display snapshot from submitted values
    O->>P: Decide PM warm hold from readiness and remaining sleep
    O->>W: Stop BLE, sensors, GPS, and input
    Note over O,W: Keep ready PM warm for short sleeps, leave already-asleep PM alone
    O->>D: Stop worker, then put panel to sleep
    O->>S: Close measurement log and route, back up chart cache
    O->>W: Request interval sleep for inactive GPS
    O->>P: Save app state including log sequence, PM warm flag, and GPS deadline
    O->>P: Feed external watchdog
    O->>LP: Start periodic watchdog feed
    O->>P: Enter deep sleep
```

The shared retained uptime utility needs no `prepare_for_sleep()` checkpoint.
Its RTC-retained start timestamp is compared with a retained monotonic clock
that continues while the CPU is in deep sleep.

`save_rtc_display_snapshot()` is called after `update(values, true)` so the
snapshot contains the submitted frame values, not confirmation that the new
frame has finished painting. It is intentionally before
`stop()` — the values are still valid at that point. `deep_sleep()` is called
after `stop()` to ensure the worker task is no longer using the SPI bus.

## GPS Active Logic

`is_gps_active()` follows the runtime policy:

| GpsMode | Result |
|---|---|
| `AlwaysOff` | `false` |
| `OnWhenTracking` | `tracking_session_active(_tracking_state)` — Recording or Paused |

This method gates cached GPS updates and the start/stop decisions for the
receiver. Pause and Resume leave the receiver and cached fix intact. Inactive
GPS maintains timed sleep after onboarding. Before onboarding and during
manufacturing, inactive GPS leaves the worker stopped and UART closed. Tracking
with On When Tracking selected and explicit GPS tests can start acquisition.
Completing onboarding restores the normal sleep policy. An existing receiver
sleep deadline remains in force. See [GPS Service](gps_service.md#sleep-policy).

## Sensor Scheduling

The orchestrator maintains a single regular timer (`_last_measurement_ms`).
It uses `GoSettings::active_measure_interval_seconds(_tracking_state)`: Idle uses the
Idle preference; Recording and Paused use the Tracking preference.
When that interval elapses, `check_timers()` requests a scheduled
measurement only if PM is ready and no measurement is pending. The common
`start_measurement(origin)` helper marks the request pending and requests one
iteration of `SensorGroup::All`. A scheduled request advances the regular
timer baseline; a manual refresh does not.

When the active interval changes, including a tracking transition,
`reschedule_sensor_timer()` resets the baseline to `now` and reconciles PM sensor
power with the new interval:
requests sleep when eligible and PM is ready with no measurement or refresh
pending and no BLE PM hold active, or prepares an asleep sensor when the
interval requires it to stay awake. If the interval is unchanged, the baseline
and PM power are not touched.

Iterations are always 1 — AGo sensors perform internal averaging, and the
per-iteration 2 s delay is skipped for single iterations.

`on_sensor_data()` always overwrites all fields in `_raw_measures`, then derives
`_corrected_measures` with the effective corrections for the current runtime
policy. Sensor readings come from the `SensorDataReady` payload; `MeasuresPower`
is refreshed from `_latest_power` (`PowerSnapshot`) because Go battery and
charger telemetry is owned by `PowerService`, not `SensorProducer`.
The event wraps readings and `MeasurementOrigin` in `SensorEventData`.
Both origins update the current display values, raw BLE readings, corrected
local API snapshot, back LED indicator, and raw cloud snapshot. Only `Scheduled`
results enter chart cache and, according to tracking state and the logging
preference, route or measurement-log storage. A refresh does not trigger a
cloud upload or change its timer.
Sensor failures are immediately visible (display shows dashes) rather
than masked by stale cached data.

Every `SensorDataReady` event logs one multi-line raw `MeasuresAGo` snapshot
with the full AGo sensor set: temperature, humidity, PM mass, PM particle
counts, CO2, TVOC / NOx, BMS-derived power, pressure, and altitude. Invalid
sentinels pass through unchanged for sensor payload fields; power fields match
the latest BMS snapshot used by the cache and cloud snapshot.

### PM Sensor Sleep

PM uses `Preparing`, `Ready`, `Sleeping`, and `Asleep` states. Preparation
requests move an asleep sensor to `Preparing`; `PmPrepared` marks completion.
Sleep requests move it to `Sleeping`; `PmSensorAsleep` marks completion and
allows the orchestrator to isolate the bus. Boot preparation also reports
`PmPreparationStarted`. A measurement result clears `_measurement_pending`
without changing PM state.

After each result, the orchestrator computes the time remaining until the
next regular measurement, clamping overdue deadlines to zero. Ready PM sleeps
when no read, refresh, Peripheral Test, or [BLE refresh hold](#ble-refresh)
needs it and
`PowerService::should_sleep_pm_sensor(remaining_ms)` permits it, independently of
Wi-Fi, tracking, or lock state. The existing
threshold is 20 s by default. Thus a manual refresh near the next regular
measurement leaves PM awake instead of requiring another warmup. While the MCU
is awake, the regular pre-wake timer prepares an asleep sensor one warmup
duration before the measurement deadline, regardless of Wi-Fi policy or the
PM sleep threshold. See [PM wake scheduling](power_management.md#pre-wake-scheduling)
for the handoff to the boot path when the MCU enters deep sleep.

Peripheral Test wakes PM on entry and holds it awake through the summary.
Its sweep waits for PM readiness and any outstanding normal measurement, then
sets `_measurement_pending` and `_sensor_test_pending` until `SensorTestDone`.
The latter preserves the BLE refresh busy gate after leaving the test screen.
The `try_start_peripheral_sensor_test()` call in `on_sensor_data()` starts a sweep
that was waiting for that normal measurement to finish. `sleep_pm_if_idle()`
preserves the regular sleep policy while preventing sleep during the test or
an outstanding read. The measurement interval stays unchanged. See
[Hardware Test](hardware_test.md#peripheral-test) for the complete flow.

See [Power Management — PM Sensor Sleep](power_management.md#pm-sensor-sleep)
for the full cycle, edge cases, and method documentation.

Persistent invalid PM2.5 readings also trigger a separate recovery path:
`on_sensor_data()` tracks elapsed failure time and requests a sensor power cycle
after `PM_RECOVERY_TIMEOUT_MS` (30 s), then prepares PM again. This is checked on
measurement results rather than by an independent timer. See
[PMID and Sensor Recovery](power_management.md#pmid-and-sensor-recovery).

### Shake-To-Refresh

`AccelService` starts in the application wiring alongside the other workers.
On V1 it detects motion without application policy; the orchestrator handles the
timestamped `ShakeDetected` event. See [Accelerometer Service](accel_service.md)
for the gesture, interrupt capture, and one-second cooldown. V2 keeps the
worker for Hardware Test commands only and does not generate shake events.

`on_shake_detected()` ignores events older than 500 ms, further shakes while a
refresh is pending, and shakes during paused provisioning services, committed
OTA, an active Peripheral Test, or the Accelerometer Test screen. An accepted
shake sets `_refresh_pending` and calls `BuzzerService::acknowledge_refresh()`
(2700 Hz, 100 ms, subject to the buzzer setting).

`try_refresh()` serves pending shake and BLE requests through the same PM
lifecycle. For a shake without a pending BLE refresh, it follows these rules:

| State | Action |
|---|---|
| Normal measurement already requested | Reuse its result; keep the original measurement origin |
| Peripheral sweep still running after test exit | Wait for `SensorTestDone`, then request the refresh |
| No measurement pending, PM ready | Request `MeasurementOrigin::Refresh` immediately |
| PM asleep | Connect PM and request preparation; measure after `PmPrepared` |
| PM preparing | Wait for `PmPrepared`, then request the refresh |
| PM sleeping | Wait for `PmSensorAsleep`, then prepare and measure |

A nearby regular deadline is not a reason to defer a shake refresh. If the
refresh starts first, a regular measurement that becomes due waits for that
result and PM readiness, then proceeds through the regular timer. If a regular
measurement was already requested, its result serves both purposes and is
recorded normally.

When a BLE refresh is also pending, the [BLE overlap rule](#ble-refresh)
chooses a scheduled reading if its deadline is already due.

The orchestrator chooses persistent snackbar text: `Preparing...` during
warmup, `Measuring...` for an outstanding measurement, otherwise `Waiting...`.
`on_pm_event()` retries the refresh at PM boundaries. `on_sensor_data()` clears
the pending refresh and its persistent message, including when sensor fields
are invalid. `clear_refresh()` also handles cancellation during provisioning
pause and sleep preparation. There is no refresh timeout.

Ordinary snackbars cannot overwrite or clear persistent progress. Progress
remains visible on Home and menus while the display is on; setup and pairing
screens keep their existing suppression. See
[Snackbar Lifecycle](ui_manager.md#snackbar-lifecycle).

### BLE Refresh

V1 and V2 use `request_ble_refresh()` for the Config `refresh` command. It
accepts only while Idle, with no BLE refresh pending or conflicting sensor
operation. Calibration, Peripheral Test (including a sweep still running after
test exit), Accelerometer Test, paused sensing services, provisioning, OTA, and
shutdown block acceptance. The BLE release gate also rejects new Config work.
The [client reference](../go_ble_client.md#refresh-live-readings) owns the
request, response, and error contract.

Acceptance sets `_ble_refresh_pending`, arms the PM hold, acknowledges the
command, and calls `try_refresh()`. `_refresh_pending` continues to represent
physical shakes, so BLE requests do not acknowledge through the buzzer or
create persistent progress messages. Either request can share an outstanding
scheduled or shake reading.

When PM is ready with no read outstanding, `start_refresh_measurement()` checks
the regular deadline. If a BLE refresh is pending and that deadline is due,
it starts one `Scheduled` reading and advances the regular baseline just as
the normal timer would. Otherwise, it starts a live-only `Refresh` reading
without changing that baseline. `on_sensor_data()` clears both pending refresh
flags and sends one Measures update; the origin determines chart and storage
eligibility.

The hold uses `_ble_pm_hold_active` plus `_ble_pm_hold_deadline_ms`, allowing
zero as a valid deadline at uptime rollover. The active deadline participates
in the queue timeout and is disarmed at expiry before checking PM sleep.
Only command acceptance renews it. See [BLE Refresh Hold](power_management.md#ble-refresh-hold)
for timing and normal sleep-policy interaction.

`clear_ble_refresh()` clears the BLE request and hold on disconnect, BLE
teardown, successful tracking start, shutdown, and sensing-service pause.
It leaves physical-shake and scheduled work to their existing lifecycles.
If the hold ends during preparation, `_recheck_pm_sleep_after_prepare` makes
`PmPrepared` reconsider idle sleep after pending work has been serviced. This
avoids leaving PM awake for a cancelled request while preserving ordinary
preparation and deep-sleep handoffs.

## Session ID Generation

`generate_tracking_session_id()` uses the shared `generate_random_number(5)` helper
from `airgradient-common` and returns a 5-digit ID in the range 10000–99999.
`0` remains reserved as the "no active session" sentinel.

## Supporting Service Contracts

- [`UIManager::apply_to_settings()`](../main/go_ui.cpp) maps UI selections back
  to a candidate `GoSettings`; `sync_settings()` restores UI state from the
  authoritative settings. See [Settings Activation](#apply_settings_change).
- [`StorageService::read_cache()`](storage_service.md#temporary-cache-operations) copies cached
  raw measurements oldest first into a caller-provided buffer. `build_context()`
  applies current corrections to that scratch copy before building chart data.
- [`DisplayService`](../main/go_display.h) supplies a host stub under `TEST_HOST`,
  allowing orchestration logic to compile without the hardware display stack.

## Diagnostics

Heap-pressure paths log `free`, `min`, and largest default-capable heap via
the shared `log_heap()` helper. Probes cover boot path handoff, BLE init,
runtime changes, BMS full-poll ticks, Wi-Fi entry, provisioning
pause / resume, cloud start / stop / POST / FETCH, Wi-Fi connected /
disconnected routing, and sleep preparation. The helper compiles to a
no-op under `TEST_HOST`.

## Design Decisions

### Queue Timeout Polling

Timer deadlines are tracked with `RTOS::get_time_ms()` timestamps rather
than dedicated `esp_timer` or FreeRTOS software timers. This eliminates
platform dependencies, avoids callback-to-queue indirection, and centralizes
all timer logic for host testability.

### UI Actions via Direct Return

The primary path for UI actions (start tracking, change Wi-Fi, etc.) is
through `UIManager::handle_input()` returning `UIActionResult`. The
`EventType` enum values for these actions also serve as programmatic
triggers — BLE Start, Pause, Resume, and Stop dispatch through the same tracking
lifecycle methods as the UI actions.

### Invalid Sentinel Initialization

`_raw_measures` and `_corrected_measures` are initialized to invalid sentinel
values (not zero). This ensures cloud, storage, and display paths show
placeholder indicators rather than misleading zeros before the first
measurement completes.

## Verification

- [Orchestrator tests](../tests/go_orchestrator.tests.cpp) cover boot handoff,
  lock/unlock, tracking transitions, countdown expiry while Recording or Paused,
  silent restart snapshots, storage failures, settings persistence,
  provisioning, local API admission, OTA resume, display retries, and PM timing.
  BLE refresh cases cover both board variants, duplicate and busy requests,
  scheduled and shake overlap, cold and warm reads, hold renewal and expiry,
  uptime rollover, interval edits, and cancellation during warmup.
- [Application tests](../tests/go_app.tests.cpp) cover boot-path selection and
  promotion into the orchestrator.
- [Tracking helper tests](../tests/go_types.tests.cpp) cover retained timing and
  invalid-value behavior independently of the event loop.

Use the [host-test workflow](../../../tests/README.md). Host doubles verify
policy and call ordering; actual radio behavior, display completion, power
transitions, and watchdog feeding need device verification. The release cases
are maintained under [VHUB](../../../vhub/README.md).

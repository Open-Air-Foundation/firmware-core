# GPS Service

AirGradient Go's GPS service owns acquisition and timed sleep of the TAU1113.
`GpsDriver` handles CASIC commands and NMEA parsing; `GpsService` manages the
worker, wake deadline, latest fix, clock sync, and `GpsFixUpdate` events.

## Files

| File | Purpose |
|---|---|
| [`gps_driver.h`](../main/gps/gps_driver.h) / [`gps_driver.cpp`](../main/gps/gps_driver.cpp) | UART, CASIC commands, NMEA parsing |
| [`gps_service.h`](../main/gps/gps_service.h) / [`gps_service.cpp`](../main/gps/gps_service.cpp) | Acquisition and sleep maintenance |
| [`gps_types.h`](../main/gps/gps_types.h) | Data types, invalid sentinels, field validation |
| [`gps_power_policy.h`](../main/gps/gps_power_policy.h) | Tracking-start reset thresholds |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `AirgradientSerial` | `airgradient-serial` | Injected UART transport |
| `libnmea-esp32` | `components/libnmea-esp32` | NMEA parsing |
| `RTOS` | `airgradient-common` | Tasks, notifications, mutexes, retained clock |
| `Event` | [`go_events.h`](../main/go_events.h) | Posts `GpsFixUpdate` to the orchestrator |

## Public API

| Method | Behavior |
|---|---|
| `start(initial_sleep_interval_ms = 0)` | Create the worker: zero selects acquisition; nonzero selects sleep maintenance |
| `acquire()` | Request acquisition on an existing worker; wait for any remaining sleep |
| `maintain_sleep(interval_ms)` | Request repeated timed sleep on an existing worker |
| `stop()` | Join the worker and close UART; leave the receiver's power state unchanged |
| `request_sleep(duration_ms)` | Stop the worker and send one sleep command; an existing sleep interval is not replaced |
| `sleep_remaining_ms()` | Expected remaining sleep duration, or zero |
| `sleep_deadline_ms()` | Absolute retained-clock deadline for RTC persistence, or zero if unscheduled |
| `get_latest_fix()` | Return the mutex-protected fix snapshot |
| `set_posting_interval_ms(ms)` | Change event cadence |
| `set_aiding_data(data)` | Queue approximate position/time for A-GNSS injection |

`start()` leaves an already-running worker unchanged. Job requests never create
a worker, and acceptance does not mean GPS is ready or has a fix. Lifecycle calls
have one owning caller; `stop()` interrupts a pending wake wait. External callers
must stop the worker before reading either sleep-deadline query. Fix snapshots
and aiding-data updates use mutex-protected copies.

### Configuration

| Symbol | Default | Purpose |
|---|---|---|
| `Config::baud_rate` | `115200` | Baud used for active acquisition |
| `Config::expected_baud` | `9600` | First baud tried when connecting |
| `Config::wake_deadline_ms` | `0` | Restore a scheduled wake from `RtcAppState` |
| `Config::fast_path_sleep_probe` | `false` | Use the repeated 9600-only probe for fast-path sleep requests |
| `Config::posting_interval_ms` | `5000` | Fix event interval |
| `Config::task_stack_size` | `4096` | Worker stack bytes |
| `Config::task_priority` | `3` | Worker priority, below display |
| `GPS_RESET_THRESHOLD_MS` | `60000` | Remaining receiver sleep above which explicit Tracking start requests a power reset |
| `GPS_RESET_CONFIRM_MS` | `1000` | Wait to determine whether execution continues after a reset request |

## Behavior

### Sleep Policy

After onboarding, inactive GPS uses CASIC `CFG-SLEEP`. The requested sleep duration follows the
active measurement interval: Idle while no session exists, Tracking while a
session exists. There is no separate maximum GPS sleep duration.

| GPS Setting | Policy |
|---|---|
| Always Off | Maintain timed sleep |
| On When Tracking | Acquire during Recording and Paused; otherwise maintain timed sleep |

Before onboarding finishes, inactive GPS leaves the worker stopped and sends no
sleep commands, including on timer wakes and charging-only boot. GPS Test starts
acquisition on demand and stops the worker on exit; it does not change the saved
GPS setting. Completing onboarding resumes the selected GPS policy, after any
open GPS Test exits. This keeps a fresh receiver available for manufacturing
tests without a restart or a change to the saved GPS setting.

Stopping the worker closes UART but does not power down the receiver. Inactive
GPS in manufacturing also releases the worker instead of maintaining repeated sleep.
An existing receiver deadline from before a factory reset or firmware update
remains in force until it expires or power is cycled.
Explicit GPS tests can start acquisition and wait for that deadline.

The absolute `uint64_t` wake deadline uses `RTOS::get_retained_time_ms()` and is
stored in `RtcAppState::gps_wake_deadline_ms`; it is not UTC. Baud is not retained:
boot starts in Idle and expects 9600 baud; normal probing permits an alternate
baud. Timer-wake sleep probing uses only 9600.

Interactive callers and timer wakes preserve an unexpired sleep deadline. Once
it expires, timer wakes probe before issuing another interval sleep command.
Failed probes retain the previous deadline and do not prevent MCU sleep.
After onboarding, charging-only boot also prepares inactive GPS for interval
sleep. Shutdown sends no GPS sleep command.

### Settings Changes While GPS Sleeps

Changing GPS settings does not request a system reset. When the new setting
activates GPS, acquisition waits for the existing sleep deadline, including
when a tracking session is recording or paused. Selecting On When Tracking
without a session leaves GPS inactive. Selecting Always Off stops acquisition,
clears the cached fix, and starts sleep maintenance without ending tracking.
Before onboarding and during manufacturing it releases the worker instead.

### Connection and Acquisition

A fresh or sleep-woken receiver is expected at 9600 baud. Normal connection tries the
expected baud, then the other supported baud, using a MON-VER response to
identify the module. Sending sleep does not switch the module to 115200.
Active acquisition for tracking or GPS Test switches to 115200 when needed.
Receiver configuration polls MON-VER, enables ephemeris saving, and sets/polls
the constellation mask before GNSS start.

The worker waits for the scheduled wake with an interruptible notification
wait, capped at one hour per wait. It then configures acquisition and reads
NMEA. Events are posted at the configured interval even for `NoFix`, so the UI
can clear stale location data. Consumers validate fix and individual fields.
The first valid GPS timestamp per acquisition synchronizes system time through
the RTOS layer. The `GpsTimeSynced` event carries that UTC and the retained
monotonic milliseconds at the update. A delayed notification carries the
original pair. Tracking can use it to [correct a route timeline](storage_service.md#companion-timing-metadata).

A-GNSS data can be supplied before or during acquisition. The worker copies
pending aiding data under its mutex, then sends CASIC AID-POS/AID-TIME outside
the lock. Aiding time can seed the system clock until GPS supplies valid time.

### Fast-Path Sleep Probing

The timer-wake fast path does no GPS acquisition or route recording.
After starting the Wi-Fi recovery scan and initializing sensors, it probes an
inactive receiver whose sleep deadline expired at 9600 baud, sending MON-VER
every 300 ms for up to five seconds. A response ends probing and triggers an Idle-interval sleep
command; 115200 is never tried on this path.

If the early request fails and deep sleep is still planned, the app repeats
this sequence after measurement, storage, and display. It calculates remaining
ESP sleep time after that retry, so probing is included in the measurement
interval. A successful early request skips the retry. Normal interactive probing
still tries the expected baud and then the alternate baud.

### Starting Tracking While GPS Sleeps

An explicit Start checks the stopped worker's stable sleep deadline before route
creation. If GPS needs activation and more than `GPS_RESET_THRESHOLD_MS` remains,
the orchestrator returns to Home, shows persistent `Starting tracking...`, and
flushes the display before requesting a charger system power reset. It closes
the measurement log and saves the selected duration and current displayed readings
with the one-shot intent. This is attempted with either battery or USB power.
The chart cache is not backed up for this reset: RTC RAM does not survive the
power cycle. The temporary NVS snapshot is described in
[Pending Tracking Start](settings.md#pending-tracking-start).

The next application boot suppresses splash, startup buzzer, LED animation, and
initial display refresh. It restores the saved presentation values, consumes the
intent, and starts a new route unlocked. Once initialization completes, Home
shows those readings and the existing `Tracking start = NNNNN` snackbar without
waiting for sensor warmup or a GPS fix. Fresh measurements replace them normally;
the restored values never become route points. The countdown begins with the new
session. The receiver deadline is not restored after that power cycle.

If execution continues after the reset request,
the intent is cleared and tracking starts with the existing receiver wait. A
failed intent write skips the reset and follows the same clear-and-start path.
Failure to clear or consume the intent leaves tracking Idle. A wait of one minute
or less uses normal acquisition without restart. GPS setting changes do not use this reset
path. Sensor points can be recorded before a valid fix.

## Edge Cases / Errors

- `request_sleep(0)` is rejected. Successful transmission means the command
  left UART, not that hardware sleep was confirmed; no sleep ACK is awaited.
- Failed sleep commands do not create a deadline. Sleep maintenance retries
  after one second; one-shot callers receive `false`.
- Failure to connect at both bauds or switch baud fails that acquisition setup
  attempt. The worker retries after one second while acquisition remains
  requested; a notification can retry sooner or change the job.
  A wake deadline alone does not prove the receiver is awake or tracking.
- `stop: GPS worker and UART; receiver state unchanged` logs worker shutdown, not a receiver
  status check. The module may already be asleep or acquisition may have failed.
- An ineffective tracking-start power reset leaves the existing GPS deadline
  in force; command success alone does not prove the receiver was power-cycled.
- Fix events use nonblocking queue sends. A full queue drops that update; the
  latest snapshot remains available and later intervals post again.

## Verification

[`go_gps_service.tests.cpp`](../tests/go_gps_service.tests.cpp) covers acquisition
jobs, retained wake deadlines, stop/wake behavior, and sleep maintenance.
[`go_gps_driver.tests.cpp`](../tests/go_gps_driver.tests.cpp) covers NMEA parsing,
CASIC commands, baud changes, aiding data, and transport failures;
[`go_gps_types.tests.cpp`](../tests/go_gps_types.tests.cpp) covers field validity.
[Orchestrator tests](../tests/go_orchestrator.tests.cpp) cover reset admission,
persistence failures, and restoring Home readings before the first measurement.
See the [host-test workflow](../../../tests/README.md). Receiver sleep, RF fix
acquisition, and reset behavior still need physical-device verification.

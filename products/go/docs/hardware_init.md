# Hardware Initialization

Boot path selection, hardware initialization, and fast-path boot for the
AirGradient Go product. Hardware initialization is encapsulated in
`GoHardwareBoard` (real ESP-IDF implementation of the `GoBoard` interface).
Boot path logic lives in `GoApp`. Pin assignments are in `board_config.h`.

## Files

| File | Purpose |
|---|---|
| [`main/main.cpp`](../main/main.cpp) | Thin shell: constructs `GoHardwareBoard` + `GoApp`, calls `run()` |
| [`main/go_board.h`](../main/go_board.h) | Abstract `GoBoard` interface (init methods, service accessors, factories) |
| [`main/go_board_capabilities.h`](../main/go_board_capabilities.h) | Typed feature set and central board-to-capability mapping |
| [`main/go_hardware_board.h`](../main/go_hardware_board.h) | `GoHardwareBoard` class declaration |
| [`main/go_hardware_board.cpp`](../main/go_hardware_board.cpp) | Real ESP-IDF init calls, driver creation, bus management |
| [`main/go_app.h`](../main/go_app.h) | `GoApp` class, `select_boot_path()`, pure utility functions |
| [`main/go_app.cpp`](../main/go_app.cpp) | Boot path logic, `execute_fast_path()`, service wiring |
| [`main/board_config.h`](../main/board_config.h) | Pin assignments and peripheral constants |
| [`main/go_types.h`](../main/go_types.h) | `BootHandoff`, `RtcAppState`, `WakeCause`, `LockState` |

## Architecture

```mermaid
flowchart TD
    Main["main.cpp<br/>thin shell, ~7 lines"]
    GoApp["GoApp<br/>boot path selection<br/>host-testable"]
    GoBoard["GoBoard<br/>abstract factory / BSP interface"]
    HwBoard["GoHardwareBoard<br/>real ESP-IDF implementation"]
    Orch["Orchestrator<br/>event loop, tested separately"]

    Main --> GoApp
    GoApp --> GoBoard
    GoBoard --> HwBoard
    GoApp --> Orch
```

| Layer | Responsibility | Host-Testable? |
|---|---|---|
| **main.cpp** | Construct board, construct app, call `run()` | No |
| **GoApp** | Boot path selection, fast-path logic, service construction, orchestrator launch | **Yes** |
| **GoBoard** | Abstract interface for hardware object creation | N/A (interface) |
| **GoHardwareBoard** | All ESP-IDF init, driver creation, bus management | No |

## Board Variants

`variant()` caches the eFuse board ID before peripheral initialization: `1`
selects V1 and `2` selects V2. Blank (`0`), unknown, or unreadable IDs select V1.
Peripheral detection does not override board identity.

`GoBoard::capabilities()` returns a `BoardCapabilities` bitmask. V1 supports
`TouchLed` and `BatteryCalibration`; V2 supports neither. UI, configuration
admission, and diagnostic flows query `supports(BoardFeature::...)` instead of
checking board versions. These capabilities describe the board design, not
runtime peripheral health. Define future feature combinations in
[`go_board_capabilities.h`](../main/go_board_capabilities.h); hardware wiring
remains in the BSP.

| Signal / Device | V1 | V2 |
|---|---|---|
| PM bus enable (active-low) | GPIO26 | TCA6408A P1 |
| NAND CS | GPIO4 | TCA6408A P2 |
| Display D/C | GPIO15 | TCA6408A P3 |
| Touch INT | GPIO1 interrupt | TCA6408A P4, 20 ms polling |
| Motion | GPIO3 shake capture + diagnostics | Diagnostics only; P5 unused |
| Pressure | DPS368 | SPL07-003 |
| Fuel gauge | BQ27427 | BQ27742 |
| LEDs | Five back, three touch | Four back, no touch |

V2's expander is at I2C address `0x20`. Its context and HAL live on the board;
`init_buses()` must precede V2 display or NAND access.

From the repository root, use the ESP-IDF Python environment:

```sh
python tools/go_board.py --port /dev/ttyACM0 check
python tools/go_board.py --port /dev/ttyACM0 set v2
```

`set v1` explicitly identifies V1. Programming is permanent; the script refuses
to modify an already-programmed user-data block and retains the burn confirmation.
The field definition and generated table live in `main/efuse/`.

Button-wake and interactive boots initialize V2 buses and the expander before
early display access. V1 keeps its display-first sequence. Hardware verification
of V2 wake and restart behavior remains pending.

## Boot Path Selection

After checking for active factory fuel-gauge learning on V1, `GoApp::run()` probes
charging-only eligibility with `detect_charging_only_boot()`. It passes that
result, the wake cause, and RTC state to the pure function
`select_boot_path(cause, state, charging_only_eligible)`:

| Wake Cause | Condition | Path |
|---|---|---|
| Timer wake after user shutdown | `RtcAppFlag::ChargingOnlyRequested` set in RTC state | `ChargingOnly`; request consumed before polling |
| `PowerOn` | Hardware power-on reset with confirmed external input | `ChargingOnly` |
| `PowerOn` | Otherwise, including software reset | `Interactive`, starting unlocked |
| `Timer` + `Locked` | `is_fast_path_wake()` | `FastPath` — measure, display, sleep or promote |
| `Timer` + `Unlocked` | Not fast-path eligible | `Interactive`, starting locked |
| `Button` | -- | `ButtonWake` — four-phase early paint |

Charging-only detection checks `ESP_RST_POWERON`, not just the broader
`WakeCause::PowerOn` mapping. It initializes buses and the BMS, then makes up
to three status-read attempts, 100 ms apart. A valid external input qualifies
even if charging has completed. Invalid or failed reads, charger-init failure,
battery power, and OTG output do not qualify. The power button does not override
this decision; software resets and ordinary deep-sleep wakes skip detection.
The one-shot RTC shutdown request permits detection on its timer wake and
selects the charging-only path even when external power cannot be confirmed.
GoApp consumes the request and uses the existing charging-only display and
polling loop.

A saved one-shot tracking-start intent is handled by the selected application
boot path. It suppresses startup display, LED, and buzzer effects, clears stale
receiver deadlines, and starts tracking after initialization. Charging-only
routing retains priority; see [GPS restart](gps_service.md#starting-tracking-while-gps-sleeps).

`run_charging_only()` initializes the fuel gauge and display, disables PM power,
prepares inactive GPS for interval sleep, and uses the detection
status to show Charging or Battery Full. It feeds the external watchdog from the main CPU, sleeps in two-second light-sleep intervals,
and polls the initialized
charger after timer wake. It starts no sensor, radio, storage, orchestrator, or
LP-core task. Button wake restarts the ESP into normal startup. A valid unplug
reading triggers the Powered off page and shutdown without another charger
check. See [Power Management](power_management.md#charging-only-light-sleep).

### Loading RTC State

Free function declared in `go_power.h`, implemented in `go_power.cpp`. Reads
`RTC_DATA_ATTR` static variables that `PowerService::save_state()` /
`load_state()` use. Safe to call before any peripheral init because it has
no hardware dependencies.

## GoBoard Interface

The `GoBoard` abstract interface provides:

### Init Methods (Idempotent)

Each initializes one subsystem. Successful initialization is idempotent;
`init_bms()` remains retryable after failure. Boot paths call these in the order
their hardware sequencing requires.

| Method | What It Initializes |
|---|---|
| `init_nvs()` | NVS flash |
| `init_buses()` | SPS30 bus isolation + I2C bus + settling delays + SPS30 bus connection |
| `init_spi()` | SPI bus |
| `init_fuel_gauge()` | V1 BQ27427 recovery/configuration or V2 BQ27742 cell configuration; requires buses, independent from the charger |
| `init_bms()` | BQ25629 charger driver (requires buses); returns availability and remains retryable after failure |
| `init_wifi_subsystem()` | ESP-IDF Wi-Fi stack: netif, event loop, `esp_wifi_init`, storage mode, event handlers, single-shot timers. **Not** called by `init_core()`; connectivity and fast-path recovery initialize Wi-Fi only when needed. The manager can reinitialize the driver after Tracking releases it. |
| `init_core()` | Convenience gate: calls `init_nvs` + `init_buses` + `init_spi` (skips what's done). Deliberately excludes fuel-gauge, BMS, and Wi-Fi initialization. |

### Lazy Service Accessors

Create-on-first-call. Objects are owned by the board and live for the
process lifetime (never freed — the app never returns).

| Accessor | What It Creates | Prerequisites |
|---|---|---|
| `config_store()` | NvsConfigStore | NVS |
| `load_settings()` | Loads GoSettings from NVS | NVS (via config_store) |
| `bms()` | Returns the initialized `BmsDevice`, or `nullptr` after failed initialization | BMS init attempted |
| `sensors(warm)` | All sensor drivers + SensorManager | Buses, BMS attempted, PowerService constructed |
| `storage()` | PayloadCache + NAND + StorageService | SPI; buses on V2 |
| `display()` | DisplayService | SPI; buses on V2 |
| `led_service()` | LedService with LP5036 driver | Buses |
| `power()` | PowerService + ext watchdog; accepts a nullable BMS and optional fuel gauge | Fuel-gauge and BMS init attempted |
| `wifi_hal()` | `EspWifiHal` instance | — (lazy C++ construction only; ESP-IDF Wi-Fi init runs in `init_wifi_subsystem()`) |
| `wifi_manager()` | `WifiManager` constructed against the HAL | NVS for the saved-networks store, then `wifi_hal()` — the manager's constructor only registers callbacks, so construction against an uninitialised HAL is safe; driver calls fire when `WifiService` actions run |
| `http_server()` | `IdfHttpServer` for the Wi-Fi captive-portal transport | — (lazy) |
| `ble_server()` | `NimbleBleServer` shared between data BLE and standalone BLE setup | — (lazy) |
| `ag_client()` | `AgClient` with `begin(serial, Wifi)` on first call | — (lazy construction; no HTTP request) |

GoHardwareBoard enforces these prerequisites with `assert()` — calling an
accessor before its prerequisite init method triggers an assertion failure
with a descriptive message (e.g., `"sensors() requires init_buses()"`).
The checked-in `sdkconfig` enables assertions. Their presence depends on the
compiler configuration; callers must satisfy prerequisites regardless of it.

### Per-Call Factories

| Factory | Returns | Prerequisites | Notes |
|---|---|---|---|
| `new_gps_driver()` | `GpsDriver *` | — | Allocates serial + driver (process lifetime) |
| `new_touch_sensor()` | `CapTouchSensor *` | Buses | Allocates + calls `init()`, logs failure |
| `new_accel_sensor()` | `AccelSensor *` | Buses | Probes LIS2DH12 on both boards; returns null on failure |

`input_config()` supplies board-specific touch wiring and channel mapping.
`accel_interrupt_pin()` returns GPIO3 on V1 and `INVALID_PIN` on V2, keeping
the accelerometer available for diagnostics without shake polling.

### Platform Information and Hardware Operations

`serial_number()`, `firmware_version()`, `gpio_hal()`,
`release_gpio_holds()`, `ulp_stop()`, `ulp_start()`,
`restart()`, `install_button_isr()`, `remove_button_isr()`.

## GoHardwareBoard Init Method Ordering

| Boot Path | Init Sequence |
|---|---|
| **Charging only** | Detection: `init_buses()` → BMS retry; runner: `init_fuel_gauge()` → `power().set_pm_power(false)` → `init_spi()` → `display()` → light-sleep polling |
| **Fast path** | `init_core()` → `init_fuel_gauge()` → BMS retry → `release_gpio_holds()` → `power().set_pm_power(true)` → `sensors(warm)` → `storage()` → `display()`; may sleep degraded after BMS failure |
| **Button wake** | V2: `init_buses()` first; both: `init_spi()` → `display()` → early paint → `init_core()` → `init_fuel_gauge()` → BMS retry → restart on failure → `release_gpio_holds()` → `power().set_pm_power(true)` → `sensors()` → ... |
| **Interactive** | If no frame is painted: V2 `init_buses()`, then both `init_spi()` → `display()` → early paint; continue with `init_core()` → `init_fuel_gauge()` → BMS retry → restart on failure → `release_gpio_holds()` → `power().set_pm_power(true)` → `sensors()` → `storage()` → `display()` → orchestrator may call `init_wifi_subsystem()` on `enter_wifi()` |
| **Factory learning** | `init_core()` → `init_fuel_gauge()` → BMS retry → restart on failure → `release_gpio_holds()` → construct runner |

Hardware sequencing constraints:

- **NVS** must be ready before ConfigStore can read settings
- **Buses** (GPIO power enables + I2C) must be ready before I2C devices.
  `init_buses()` isolates the SPS30 bus during initialization, then connects
  it by driving EN_PM LOW
- **SPI** must be ready before display and NAND flash
- **Fuel gauge** is initialized independently before the charger retry in
  measurement and factory-learning paths. Charging-only detection probes the
  charger first, then initializes the fuel gauge in its runner. Fuel-gauge
  failure leaves FG telemetry offline without preventing the charger from
  operating
- **BMS** must be attempted before `power()` and `sensors()`. `GoApp` tries
  twice, 100 ms apart. Interactive, button-wake, factory-learning, and
  fast-path promotion boots restart after both attempts fail; a sleeping fast
  path continues with a nullable BMS
- **PMID** is armed by successful BMS initialization. `init_bms()` arms the boost
  converter (`EN_OTG=1`); `power().set_pm_power(true)` then drives the EN_PM
  GPIO LOW to connect the SPS30 I2C bus.
  `GoHardwareBoard` enforces that BMS initialization was attempted and
  `PowerService` was constructed before `sensors()`. During degraded fast-path
  operation the PMID readiness check is skipped, so SPS30 data may be invalid
- **Wi-Fi subsystem** must be initialised before any STA / AP / scan
  call hits the driver. The lazy accessors only construct the C++
  objects. Wi-Fi entry, attached requests, and timer-wake scans initialize the
  subsystem when needed; data BLE alone does not require Wi-Fi initialization.

## BootHandoff

Defined in `go_types.h`. The handoff tells the orchestrator which work boot
has completed and which lock state to apply.

| Field | Type | Default | Description |
|---|---|---|---|
| `display_painted` | `bool` | `false` | Display already shows valid content |
| `tracking_restart` | `bool` | `false` | Silent application restart consumes the saved tracking-start intent |
| `wifi_state` | `BootWifiState` | `Off` | `NetworkFound` passes a scan-selected saved network to interactive boot |
| `wifi_ssid` | `char[33]` | Empty | Selected saved SSID, not a completed connection |
| `measurement_started_ms` | `uint32_t` | `0` | Baseline for the measurement completed before promotion |
| `measurement_completed` | `bool` | `false` | A measurement was completed during boot |
| `suppress_wake_press` | `bool` | `false` | Suppress first ButtonPower short-press |
| `initial_lock_state` | `LockState` | `Locked` | Initial lock state for orchestrator |
| `display_snapshot` | `const RtcDisplaySnapshot *` | `nullptr` | Stale display values for seeding |
| `fast_path_measures` | `const MeasuresAGo *` | `nullptr` | Fresh measurement from fast path |

## Interactive Boot (GoApp::run_interactive)

Non-timer interactive boots set `BootHandoff::initial_lock_state` to
`Unlocked`. This includes the software restart triggered by Power on the USB
charging screen. Timer boots preserve the supplied handoff. A background
promotion starts locked, and a Power press during the fast path promotes
unlocked.
Except during a silent tracking restart, if the fast path has not painted a
frame, it starts a deferred snapshot or `Getting Ready` splash refresh before completing core initialization.
V2 initializes I2C and the expander before painting; V1 can initialize I2C while
the display refreshes. Initialization is idempotent:

| # | What | GoBoard Call |
|---|---|---|
| 1 | Early display | V2: `_board.init_buses()` first; both: `_board.init_spi()` → `_board.display().init(..., true)` if `!handoff.display_painted` |
| 2 | Core init | `_board.init_core()` (no-op if already done) |
| 3 | Battery devices | `_board.init_fuel_gauge()` → BMS retry; restart if unavailable |
| 4 | Settings | `_board.load_settings()` |
| 5 | LED service | `_board.led_service()` → `init()` + `start()` + boot animation on `PowerOn` unless tracking restart |
| 6 | Sensors | `_board.sensors()` |
| 7 | GPS + touch | `_board.new_gps_driver()`, `_board.new_touch_sensor()` |
| 8 | Storage | `_board.display().flush()` → `_board.storage()`; waits for the early display refresh before NAND uses SPI |
| 9 | Event queue, BLE, Wi-Fi | `BleService` borrows `_board.ble_server()`; `WifiService` borrows `_board.wifi_manager()`, `_board.ble_server()`, `_board.http_server()` |
| 10 | Producer services | SensorProducer, GpsService, InputService |
| 11 | Power | Reuses the `PowerService` constructed before sensor initialization |
| 12 | UIManager, OTA, Cloud | Construct `OtaService` before `CloudService`, which borrows `_board.ag_client()`, `WifiService`, and `OtaService` |
| 13 | Start tasks + Orchestrator | `orchestrator->init()` + `run()` |

On an onboarded `PowerOn` boot with Buzzer enabled or back LED brightness above
Off, startup delays 500 ms after queuing the boot melody and LED animation,
before starting producer tasks and the orchestrator. This gives the 340 ms melody
and the LED chase time to progress before radio initialization; the final white
hold can overlap startup. With both outputs disabled, there is no delay. Silent
tracking restarts skip the boot feedback and its delay.

## Fast-Path Boot (GoApp::execute_fast_path)

Timer wake while locked. Minimal initialization — no event loop, no producer
tasks, no input handling. Returns a `FastPathResult` for testability.

| Step | Behavior |
|---|---|
| Initialize | Initialize core, battery devices, and sensors; release GPIO holds and enable PM. BMS gets two attempts before continuing degraded. |
| Wi-Fi scan | If enabled with saved credentials, start an asynchronous recovery scan before GPS and warmup. See [scan timing](power_management.md#fast-path-timer-wake). |
| GPS | After onboarding, preserve an unexpired receiver sleep deadline or probe at 9600 baud and request Idle-interval sleep. This overlaps PM warmup. See [GPS sleep policy](gps_service.md#sleep-policy). |
| Gas | Start SGP41 conditioning, use timer-only light sleep, discard the first raw sample, wait 500 ms, retain the second, then turn the heater off. |
| Measure | Wait out any remaining cold PM warmup, then read PM and other sensors once. No PM discard reads run during fast-path warmup. |
| Store and display | Sleep PM early if a long sleep is expected; cache measurements, poll battery, append/close the measurement log when enabled, and paint the dashboard. No route points are written. |
| BLE during display | If deep sleep is expected with no saved network found, latched button, or shutdown request, broadcast raw measurements during refresh, then stop and deinitialize BLE. See [broadcast lifecycle](ble_service.md#sleep-cycle-broadcast-lifecycle). |
| Decide | If sleep is planned and the early GPS request failed, retry it. Recalculate remaining sleep afterward, then check the latched button and return Sleep or Promote. Thermal Shutdown returns before this step. |

GoApp owns acquisition timing. The gas window is 10 s, with wake scheduled
100 ms before its end; it normally covers the cold PM warmup too. Warm PM
skips only the PM wait, not gas conditioning. Any remaining PM wait below
1 s uses an RTOS delay; longer waits use timer-only light sleep. Light-sleep
failure falls back to a delay without promoting to interactive mode.

The caller (`run_fast_path`) manages the button ISR and saves PM warm state,
the current measurement-log sequence, and the GPS wake deadline. Before deep
sleep it stops the display and starts the watchdog ULP. Timer wakes leave
CAP1203 active and untouched. Before
interactive promotion, missing BMS initialization is retried; failure restarts
the device. See [GPS sleep probing](gps_service.md#fast-path-sleep-probing).

### Button Detection During Fast Path

GoBoard's `install_button_isr()` / `remove_button_isr()` manage a
falling-edge ISR that latches presses while the CPU is awake. Gas and PM
light sleep use timer wake only. Acquisition, storage, and display finish
before the final promotion check, including any final GPS sleep retry needed
when deep sleep is still planned.
The ISR is removed before `InputService` construction.

### Promotion Handoff

On button press: unlocked, suppress wake press, display snapshot from RTC
(stale values + "Unlocked" snackbar), fresh measures if available.

On sleep too short: locked, display painted with locked dashboard,
measurement completed. On a saved network found: include `NetworkFound` and its
SSID so the orchestrator can connect without repeating the recovery scan.
All completed-measurement handoffs preserve the acquisition baseline.

## Button-Wake Path (GoApp::run_button_wake_path)

Button wake from deep sleep. V2 calls `init_buses()` before Phase 1 so display
D/C is available. V1 keeps I2C initialization in Phase 2. The four-phase boot uses
individual init methods for fine-grained ordering:

```mermaid
sequenceDiagram
    participant App as GoApp
    participant Board as GoBoard
    participant Display as Display Worker
    participant Orch as Orchestrator
    Note over App,Board: Phase 1: V2 initializes I2C and expander first
    App->>Board: Initialize SPI and obtain display
    App->>Display: Deferred unlocked paint from RTC snapshot
    App->>Board: Stop LP watchdog feeder
    Note over App,Board: Phase 2: overlap initialization with display refresh
    App->>Board: Initialize core, fuel gauge, and BMS with retry
    Note over App,Board: Restart if BMS remains unavailable
    App->>Board: Release holds, connect PM bus, initialize sensors
    App->>App: Create queue and start producer services
    Note over App,Board: Phase 3: NAND access waits for shared SPI
    Display-->>Board: Release SPI after refresh
    App->>Board: Mount storage
    App->>App: Compose BLE, Wi-Fi, OTA, and cloud services
    Note over App,Orch: Phase 4: hand off to runtime
    App->>Orch: Initialize with painted frame and Unlocked state
    App->>Orch: Run event loop
```

`build_wake_values()` uses the retained snapshot, or dashes when unavailable,
and includes the Unlocked snackbar. The handoff suppresses the waking button
press and redundant paint while the orchestrator requests fresh measurements.
This avoids an empty-frame refresh followed by another unlocked-frame refresh.
The display worker's SPI ownership serializes NAND access during the initial
refresh. V2 starts painting later because its expander must be ready first;
board-specific wake latency still needs hardware measurement. See
[`run_button_wake_path()`](../main/go_app.cpp) for the complete composition.

## Bus Initialization

On V1, `init_buses()` isolates the SPS30 I2C bus by driving EN_PM HIGH, waits
100 ms, creates the shared I2C bus, and waits another 100 ms. It then drives
EN_PM LOW to connect the SPS30 and waits 100 ms before marking the buses ready.
The GPIO levels are defined by `PM_POWER_OFF_LEVEL` and `PM_POWER_ON_LEVEL`
in the host-safe `go_board.h` header.

Fuel-gauge availability does not affect this sequence or PM polarity.

On V2, I2C initialization precedes TCA6408A initialization. The board configures
P1 LOW (PM bus connected), P2 HIGH (NAND deselected), and P3 HIGH (display D/C
idle). Other expander pins are configured by their consumers when needed.
Expander initialization or required output setup failure aborts boot.

## Fuel Gauge Bring-Up

On V2, `init_fuel_gauge()` initializes BQ27742, unseals it with the driver's
default key, and reads its cell configuration. It applies these values only
when they differ, preserving the existing sleep-current threshold:

| Parameter | V2 Value |
|---|---|
| Design capacity | 2600 mAh |
| Design energy | 9620 mWh |
| Terminate voltage | 3000 mV |
| Design voltage | 3700 mV |
| Charging-voltage reference | 4200 mV |

The charging-voltage reference belongs to gauge full-charge detection;
it does not control the charger. Both voltage fields are explicitly verified.
V2 also clears only `FCFET` in Pack Configuration D, leaving normal charge
completion to the charger and preserving the gauge's protection controls.

The driver verifies changed flash blocks and preserves unrelated settings and
learned data. The board attempts resealing even after configuration failure.
Any initialization, configuration, or resealing failure leaves the gauge
detached, so `PowerService` uses the charger's battery estimate. A partial write
is checked again at the next boot; it does not trigger a factory reset.

V2 calibrates CC Gain and CC Delta for a 6.4 mΩ sense path, including copper
resistance. At boot, differences above 0.001 mΩ trigger verified writes;
unreadable calibration is logged and left unchanged. Calibration persists in
data flash without changing protection thresholds. Apply it before capturing
learned profiles.

V2 configures these full-charge detection settings:

| Parameter | Value |
|---|---|
| Taper current | 100 mA |
| Taper voltage | 100 mV below the 4200 mV charging reference |
| Current taper window | 40 seconds; two consecutive qualifying windows |
| Minimum taper capacity | Raw 25; 0.004 mAh per unit |
| FC Set % | -1: qualify using taper conditions, not a percentage threshold |

The gauge can report FC before the charger reaches its 50 mA termination
threshold. FC does not disable charging.

Chemistry, protection provisioning, and learning remain outside this setup.
These settings alone do not establish SOC accuracy. The BQ27427 factory-learning
workflow does not run on V2.

On V1, `init_fuel_gauge()` constructs the BQ27427 driver and runs the
`evaluate_fg_state` pure helper (inline in `go_board.h`). The helper examines
the chip's persistent Data Memory and decides whether a factory reset and/or
cell-config write is needed. Fuel-gauge bring-up is independent from the
retryable BQ25629 initialization.

The two-pass recovery sequence:

1. **Pass 1:** Read Design Capacity, Full Charge Capacity, and cell config
   from the chip. Call `evaluate_fg_state` with validity flags.
2. If `needs_factory_reset`: issue `reset_to_factory_defaults()`, then
   re-read (pass 2) and call `evaluate_fg_state` again against the fresh
   ROM defaults.
3. If `needs_config_write`: apply the AGo cell config
   (`{2000 mAh, 7400 mWh, 3000 mV, 50 mA}`).
4. Log a one-shot boot diagnostic snapshot (SOC, voltage, current, temp).

Transient I2C errors cannot trigger a destructive reset. The `_ok` validity
flags ensure only confidently-observed corruption drives recovery. On FG
init failure, the fuel gauge stays offline (`ready() == false`) and
`PowerService` falls back to BQ25629 voltage-curve SOC.

See [`go_board.h`](../main/go_board.h) for `evaluate_fg_state` and
[`go_hardware_board.cpp`](../main/go_hardware_board.cpp) for the full
`init_fuel_gauge()` implementation.

## Error Handling

- **Bus init failures** (I2C, SPI, NVS): `ESP_ERROR_CHECK` — fatal, device
  cannot function without buses.
- **Sensor init failures**: Log and set `Sensors` pointer to `nullptr`.
  `SensorManager` handles `nullptr` sensors gracefully.
- **NAND mount failure**: `StorageService::init()` returns false. Temporary
  cache still works (RTC-backed).
- **BMS init failure**: Retried once after 100 ms. A sleeping fast path can
  continue with fuel-gauge SOC and invalid charger fields. Interactive,
  button-wake, factory-learning, and promoted fast paths restart after both
  attempts fail.

## Board Configuration

All pin assignments in `board_config.h`. Known I2C addresses:

| Device | Address | Board |
|---|---|---|
| S12 CO2 | 0x68 | Both |
| SCD4x CO2 | 0x62 | Both |
| STCC4 CO2 | 0x64 | Both |
| SHT40 | 0x44 | Both (probed at initialization) |
| SGP41 | 0x59 | Both |
| DPS368 / SPL07-003 | 0x77 | V1 / V2 pressure sensor |
| BQ25629 | 0x6A | Both |
| CAP1203 | 0x28 | Both |
| BQ27427 / BQ27742 | 0x55 | V1 / V2 fuel gauge |
| TCA6408A | 0x20 | V2 GPIO expander |

## Serial Number

`GoHardwareBoard::serial_number()` calls `build_serial_number()` from
`airgradient-common`. Returns a 12-character lowercase hex string derived
from the ESP32 MAC address. Data BLE advertises as
`AirGradient Go <last4hex>` (last four chars of the serial; see
[`ble_service.md`](ble_service.md#advertising)). During Wi-Fi setup, the
captive-portal AP advertises as `airgradient-<serial>` and the
provisioning BLE manufacturer-data payload is `P-1PSG#<serial>` after the
company-ID prefix.

## Pure Utility Functions (go_app.h)

Host-testable free functions co-located with GoApp:

| Function | Purpose |
|---|---|
| `select_boot_path()` | Determine ChargingOnly / FastPath / ButtonWake / Interactive |
| `is_gps_active_at_boot()` | Saved GPS preference with Idle boot state → bool |
| `measures_to_ago()` | Convert shared `Measures` → product `MeasuresAGo` |
| `build_fast_path_display()` | Build `DisplayValues` for locked dashboard |
| `build_wake_values()` | Build `DisplayValues` from RTC snapshot |

## Verification

[`go_app.tests.cpp`](../tests/go_app.tests.cpp) covers boot routing, initialization
ordering through a fake board, fast-path acquisition, promotion, board
capabilities, and display handoff. Shared driver tests cover individual
peripheral protocols; see the component READMEs linked from
[`components/README.md`](../../../components/README.md) and the
[host-test workflow](../../../tests/README.md).
The concrete `GoHardwareBoard` uses ESP-IDF and is not exercised by fake-board
tests. Physical V1/V2 checks must establish pin wiring, expander ordering,
power sequencing, and wake behavior.

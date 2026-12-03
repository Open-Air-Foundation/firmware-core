# Display Service

Product-specific display service for AirGradient Go. Manages e-paper rendering
via u8g2, three-tier refresh decisions (full/fast/partial), and an async worker
task for SPI hardware refresh. Submission can wait for an earlier refresh;
the new frame is painted by the worker.

## Files

| File | Purpose |
|---|---|
| [`products/go/main/go_display.h`](../main/go_display.h) | `DisplayService` class, `DisplayValues` struct, `RtcDisplaySnapshot` struct, `Screen` enum, free functions |
| [`products/go/main/go_display.cpp`](../main/go_display.cpp) | Rendering pipeline, refresh logic, worker task, display driver, RTC snapshot storage, session-screen draw routines |
| [`products/go/main/go_display_refresh.h`](../main/go_display_refresh.h) | Host-testable menu and Home refresh policy and completed-refresh counter |
| [`products/go/main/go_display_chart.h`](../main/go_display_chart.h) | Shared history extraction for interactive and timer-wake rendering |
| [`products/go/main/go_text_wrap.h`](../main/go_text_wrap.h) | Pure host-testable word-wrap helper (`compute_wrapped_lines`) used by `_draw_info()` and the auto-wrapped Provisioning status line |
| [`products/go/main/go_text_wrap.cpp`](../main/go_text_wrap.cpp) | Implementation of the word-wrap helper |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `u8g2` | `components/u8g2/` | Software rendering (fonts, primitives, framebuffer) |
| `go_types.h` | product | `Metric`, `TrackingState`, `LockState` enums |
| `measures_types.h` | `airgradient-common` | `MeasuresInvalid` sentinel values |
| ESP-IDF SPI driver | ESP-IDF | `spi_device_*` API for EPD communication |
| ESP-IDF GPIO driver | ESP-IDF | Native CS, DC, RST, BUSY pin control |
| `gpio::Hal` | `airgradient-gpio` | Optional expander-backed D/C control |
| RTOS task/notification | `airgradient-common` | Worker task, frame-ready signaling |

## Display Hardware

**Panel:** Good Display GDEY0213B74, 128x250 px, 1-bit monochrome (SSD1680).
**Interface:** SPI half-duplex, mode 0, 4 MHz, CS managed manually.
**SPI bus:** Shared with NAND flash on SPI2_HOST; uses
`spi_device_acquire_bus(portMAX_DELAY)` for exclusive access during display
operations (ESP-IDF only supports infinite wait for bus acquisition).

`GoHardwareBoard` supplies the pin assignments. V1 uses GPIO15 for D/C;
V2 uses TCA6408A P3 through the borrowed `dc_gpio` backend. The board initializes
the expander and drives P2 (NAND CS) and P3 HIGH before display use.

During transfers, D/C changes run in task context while the shared SPI bus is
held, before display CS is asserted. A failed D/C write aborts that transfer.
See [Hardware Initialization](hardware_init.md#board-variants) for boot ordering and
[NAND Storage](../../../components/airgradient-nand-storage/README.md) for
expander-controlled NAND CS.

## Public API

### DisplayService::Config

| Field | Type | Default | Purpose |
|---|---|---|---|
| `spi_host` | `spi_host_device_t` | (required) | SPI bus host |
| `pin_cs` | `int` | (required) | Chip select GPIO |
| `pin_dc` | `int` | (required) | Data/command pin on the selected backend |
| `dc_gpio` | `const gpio::Hal *` | `nullptr` | Borrowed D/C backend; null uses native GPIO. Caller configures external D/C as output HIGH |
| `pin_rst` | `int` | (required) | Hardware reset GPIO |
| `pin_busy` | `int` | (required) | Busy status GPIO (input) |
| `clock_hz` | `int` | 4000000 | SPI clock frequency |
| `task_stack_size` | `uint16_t` | 4096 | Worker task stack size |
| `task_priority` | `uint8_t` | 4 | Worker task RTOS priority |
| `max_partial_ops` | `uint8_t` | 20 | Completed Fast/Partial operations before Full cleanup is due |
| `expensive_refresh_cooldown_ms` | `uint32_t` | 5000 | Home cooldown after a successful Fast/Full completes; zero disables it |

### Methods

| Method | Blocking | Description |
|---|---|---|
| `init(initial, defer_refresh=false)` | Depends | Init driver + u8g2, render initial frame. See below. |
| `update(values, wait)` | No* | Render frame, signal worker. `wait=true` blocks until any prior worker job clears so the new frame queues without being dropped (does **not** wait for the new frame to finish painting; use `flush()` for that). |
| `update_sync(values)` | Yes | Render + SPI inline; used by fast-path and factory rendering |
| `flush()` | Yes | Spin until `_worker_busy` clears so the queued refresh has finished attempting to paint. It does not report hardware success. Cheap polling with `RTOS::delay_ms(1)`, mirroring `clear()` / `stop()`. Used by every session transition that gates a fixed-duration on-screen dwell (the 500 ms STA `Connected!` hold, the 1.5 s provisioning `Connected!` hold, the `SwitchingTransport` ack, both leave-session renders) and by shutdown before the post-paint power-off dwell. MUST NOT be called from the display worker task itself. |
| `clear()` | Yes | Clear display to white via full refresh |
| `deep_sleep()` | Yes | Put SSD1680 into deep sleep mode 1 |
| `stop()` | Yes | Stop worker task; call before ESP deep sleep |

#### Initial Refresh

```cpp
bool init(const DisplayValues &initial, bool defer_refresh = false);
```

| `defer_refresh` | Behavior |
|---|---|
| `false` (default) | Synchronous: renders frame, performs full SPI refresh (~3 s), then starts worker. Used by the timer-wake path when initializing its frame. |
| `true` | Deferred: renders and reserves the framebuffer, marks a full refresh pending, starts the worker, and immediately signals it to run the initial refresh in the background. Returns after worker creation and notification without waiting for painting. Used by button-wake and interactive boots with no painted frame. |

When `defer_refresh=true`, `init()` does not wait for the SPI refresh to finish;
the worker may already be running when it returns.
The worker task acquires the SPI bus and holds it for the duration of the
refresh (~3 s). Button-wake storage relies on the SPI bus arbitration during
this window. Interactive boot calls `flush()` before mounting NAND storage, so
it deterministically waits for the early splash refresh to finish.

`_worker_busy` is set to `true` before the worker starts so that a concurrent
`update()` call will not corrupt the in-progress refresh.

## RTC Display Snapshot

`RtcDisplaySnapshot` is a flat struct of scalar fields (no pointers) stored in
RTC slow memory so it survives deep sleep. It is saved by
`prepare_for_sleep()` just before the device enters deep sleep, and loaded by
`run_button_wake_path()` at the very start of a button-wake boot.

The [snapshot definition](../main/go_display.h) holds readings, battery and
connection indicators, tracking state, logging activity, units, thermal
visibility, and the pinned chart selection. It contains no chart samples or
borrowed UI pointers. Treat it as presentation state, never as the authoritative
raw measurement cache.
See [RTC memory ownership](power_management.md#rtc-memory-budget) for its place
alongside the app and measurement caches.

Early button wake restores the last-known plug state as well as battery level
and charging state. This preserves the plug icon and adjacent indicator spacing
until a fresh power reading arrives; a cable change during sleep is reflected
by that later reading. Logging activity is restored only for Idle tracking
state. Datetime validity is recomputed from the current system clock, rather
than retained in the snapshot.

### Snapshot Helpers

```cpp
// Save the last displayed state to RTC memory (go_display.cpp).
// Called from prepare_for_sleep() after the final display update.
void save_rtc_display_snapshot(const DisplayValues &values);

// Load the snapshot saved before the last deep sleep.
// Returns true and fills *snapshot_out when valid; false on first power-on.
bool load_rtc_display_snapshot(RtcDisplaySnapshot *snapshot_out);
```

Both functions are declared in `go_display.h` within the `#ifndef TEST_HOST`
guard, with inline no-op stubs in the `#else` branch so the orchestrator
compiles cleanly in host test builds.

The validity flag (`s_rtc_display_snapshot_valid`) is zero-initialized in RTC
memory on first power-on, so an uninitialized snapshot is never used. When
the snapshot is invalid, `build_wake_values()` fills the `DisplayValues` with
the default invalid sentinels, and the renderer shows dashes.

## Host-Compatible Types

`Screen`, `Metric`, `ListRow`, `DisplayValues`, and `RtcDisplaySnapshot` are
defined outside the `#ifndef TEST_HOST` guard and compile without ESP-IDF
headers. `DisplayService` and the snapshot free functions are
hardware-dependent and excluded from host builds (stubs provided).

### Screen Enum

| Screen | Notes |
|---|---|
| `Home` | Dashboard |
| `MainMenu` | Home with menu overlay |
| `Settings` / `SettingsChoice` / `TagList` / `About` / `Confirm` | Full-screen lists |
| `ShutdownUser` | Goodbye screen for user long-press shutdown ("Powered off" / "Hold button" / "to turn on") |
| `ShutdownCharging` | Charging-only boot page: battery-and-bolt icon, "Charging" / "Hold power button" / "to turn on" |
| `ShutdownCharged` | Charge-complete page: filled-battery icon, "Battery Full" / "Hold power button" / "to turn on" |
| `ShutdownDischarge` | Safety-trip shutdown for OverDischarge ("Battery critically low" / "Connect charger" / "Charge before use") |
| `ShutdownTemperature` | High-temperature safety shutdown ("Battery overheated" / "Move device to a" / "cooler location") |
| `ShutdownTemperatureLow` | Low-temperature safety shutdown ("Battery too cold" / "Move device to a" / "warmer location") |
| `PairingPasskey` | Title-as-header + 3 px divider + large 6-digit BLE passkey + hint; no status bar, no snackbar |
| `Info` | Generic single-text presentation surface (cold-boot splash, Wi-Fi bring-up narration); no status bar, no snackbar |
| `Provisioning` | Wi-Fi provisioning page (QR + status + action rows); no status bar, no snackbar |
| `ProvisioningConfirm` | Yes / No confirmation overlay for Provisioning actions; no status bar, no snackbar |

The three Wi-Fi setup screens (`Info`, `Provisioning`,
`ProvisioningConfirm`) form one logical "setup session". They share a
distinct refresh policy and own the full canvas (no status bar drawn).
See [Setup Session Refresh Policy](#setup-session-refresh-policy) below.

### DisplayValues

[`DisplayValues`](../main/go_display.h) describes one frame using inline groups
for the header, display preferences, Home content, lists, About information,
and provisioning. Home and list content coexist because MainMenu draws an
overlay on the Home dashboard. UIManager builds interactive frames; boot paths
and the factory learning runner build their frames directly.

The structure and its inline arrays require no heap allocation. Sensor readings
remain in their measurement units until the renderer applies display
preferences. Unavailable readings retain field-specific `MeasuresInvalid`
sentinels; unknown battery percentage is `0xFF`. The header shares
`BatteryStatus` and `ConnectivityStatus` with the UI's
[frame inputs](ui_manager.md#frame-inputs-and-settings).

List rows own their text. Other strings, chart samples, and QR data are borrowed:
keep their storage valid and unchanged until `init()`, `update()`, or
`update_sync()` returns. Submit a UI-built frame before another build or UI
mutation overwrites its backing buffers. Software rendering runs in the caller;
the worker consumes the resulting pixels, so borrowed data need not survive the
later SPI refresh. See [Framebuffer Ownership](#framebuffer-ownership).

UIManager owns provisioning decisions and formats their presentation. The
renderer receives a status string and confirmation question, with `list.selected_row`
selecting No (0) or Yes (1). `ProvisioningContent::ap_ssid` and `ap_password`
are the temporary captive-portal access-point credentials displayed for manual
phone connection. UIManager encodes the matching Wi-Fi QR separately; the
shared `qr` pointer also serves Getting Started. See
[Provisioning Page Layout](ui_manager.md#provisioning-page-layout) for the
transport-specific content and [the header](../main/go_display.h) for all fields.

## Architecture

### Refresh Comparison State

DisplayService retains only the previous screen and `DisplayHeader` in its
private `DisplayRefreshState`. Those values determine screen transitions and
header changes; menu text, chart samples, provisioning data, and borrowed
pointers are consumed during rendering and are not retained for comparison.
This keeps the persistent comparison state small without changing which refresh
tier is selected.

`init()` captures the initial metadata before rendering. An accepted `update()`
records it before notifying the worker; a rejected update leaves it unchanged.
`update_sync()` records it after the SPI attempt, except when bus acquisition
fails and returns early. This metadata does not establish that the panel was
successfully painted. `DisplayRefreshPolicy` separately records successful
refresh completion for the [counter and cooldown](#anti-ghosting-counter).

This state belongs to the current DisplayService instance. The
[RTC snapshot](#rtc-display-snapshot) independently supplies readings and display
preferences for the early button-wake frame. The boot path builds that frame,
which `init()` renders before starting the deferred worker.

### Framebuffer Ownership

| Buffer | Size | Context | Purpose |
|---|---|---|---|
| `_render_buf[4096]` | 4096 B | Orchestrator, then worker | u8g2 render target and immutable worker source |
| DMA bounce buffer | 4096 B | Display driver | DMA-capable source for polling SPI transfers |

`update()` claims the framebuffer before rendering and transfers ownership to
the worker through its task notification. Until the worker clears
`_worker_busy`, another non-waiting update is rejected and a waiting update
blocks. This keeps the framebuffer immutable until the waveform and all
SSD1680 RAM writes finish.

Partial updates use a direct full-width framebuffer span. Body updates pass
bytes 288–3999 (rows 18–249, 3712 bytes). Setup-session updates, returns from
menus to Home, and Home header updates during cooldown pass bytes 0–3999 (the
full 128×250 canvas). The driver copies either span into the DMA
bounce buffer before its synchronous SPI transfer, so no intermediate region
buffer is required.

Each Partial update writes the selected region to RAM `0x24`, runs the
waveform, then waits for BUSY to clear before rewriting that region to both
`0x26` and `0x24`. Each write resets the RAM window and cursor. Synchronizing
both planes prevents later body-only updates from restoring an old lock icon;
it adds SPI writes but no extra visible refresh.

### Async Worker Task

The worker task waits on an RTOS task notification, then drives the SPI
hardware. The orchestrator signals frame-ready via `RTOS::task_notify_give()`.
An atomic `_worker_busy` flag owns the framebuffer across tasks
(`wait=false` returns false if busy; `wait=true` waits until it can claim the
buffer).

In the deferred-refresh mode (`defer_refresh=true`), `init()` itself signals
the worker with the initial full-refresh job before returning. This means the
first `RTOS::task_notify_give()` comes from the main task inside `init()`,
not from `update()`. The worker processes this exactly like any other full
refresh, acquiring and releasing the SPI bus normally.

While waiting on the SSD1680 `BUSY` line, the worker polls every `BUSY_POLL_MS`
(10 ms, one scheduler tick). This must stay `>= 1` tick: a sub-tick delay
degrades to `vTaskDelay(0)` (a bare yield), so the priority-4 worker would
busy-spin and starve the lower-priority (eg. LED, buzzer) tasks for the whole
multi-second refresh.

### Display Driver

The SSD1680 display driver is file-local (anonymous namespace in
`go_display.cpp`). The SPI command sequences are maintained in
the local implementation in [`go_display.cpp`](../main/go_display.cpp):

- `driver_init()` — GPIO setup, SPI device attachment, DMA bounce buffer
- `driver_hw_init_full()` — Full SSD1680 init (SW reset, gate config, RAM window)
- `driver_set_basemap()` — Write frame to both RAM planes + full update trigger (`0xF7`)
- `driver_hw_init_fast()` — Fast refresh init: SW reset + temperature override trick (forces 100 °C OTP LUT for faster waveform)
- `driver_fast_write()` — Write full frame to both RAM planes (basemap coherence for subsequent partials)
- `driver_fast_commit()` — Trigger fast update (`0xC7` waveform, non-differential, no flash)
- `driver_part_begin/update()` — Partial refresh (`0xFF`) followed by RAM synchronization
- `driver_deep_sleep()` — SSD1680 deep sleep mode 1
- `driver_bus_acquire/release()` — Exclusive SPI bus access

## Three-Tier Display Refresh

The display selects a waveform and, for Partial, a body-only or full-canvas
region. Policy lives in [`go_display_refresh.h`](../main/go_display_refresh.h)
and [`DisplayService::update()`](../main/go_display.cpp).

### Refresh Tiers

| Tier | Waveform | Typical Duration | Purpose |
|---|---|---|---|
| Full | `0xF7` | ~2.5 s, flashing | Initialization, setup boundaries, anti-ghosting cleanup |
| Fast | `0xC7` | ~1–1.5 s | Header changes and post-menu cleanup when eligible |
| Partial | `0xFF` | ~0.5 s | Menu navigation, body updates, and Home updates during cooldown |

### Decision Logic

The first matching rule wins:

1. Destination `TrackingStatus`: body-only Partial.
2. Crossing a setup-session boundary: Full.
3. Within a setup session: full-canvas Partial.
4. Home → Home, or a lock-state change returning to Home: apply the cooldown
   policy below, including the header when it changes.
5. Other menu navigation: Partial, covering the full canvas when returning Home
   and only the body otherwise. Entry to pairing or shutdown bypasses this rule.
6. Other updates: Full when cleanup is due; otherwise Fast for pending menu
   cleanup or non-navigable screens, and Partial for eligible navigable updates.

Ordinary menu navigation defers header changes and cleanup. Returning Home paints
the current header in the same Partial refresh as the dashboard, even if its
values match the last menu submission. This does not reset the cleanup counter
or restart the cooldown. Locking from a menu, by Power button or auto-lock,
updates the lock icon and snackbar together using the Home cooldown policy.
Setup, pairing, and shutdown transitions retain their dedicated rules.

### Home Cooldown

For five seconds after a successful Fast or Full completes, Home → Home updates
and lock-state changes returning to Home use Partial. A changed header or
pending menu cleanup expands that Partial to the full canvas, keeping lock
and charging indicators current.

After cooldown, the next requested Home update uses Full if cleanup is due,
Fast for a header change or pending menu cleanup, and Partial otherwise.
Partial refreshes do not extend cooldown. Cooldown expiry does not schedule a
refresh or delay input; an already-running waveform still has to finish.

For example, unplugging can use Fast and a following auto-lock can use Partial,
including the new lock icon and snackbar. Successful synchronous and deferred
initial Full refreshes also start cooldown.

### Anti-Ghosting Counter

Each successful Fast or Partial increments a saturating counter. Only a
successful Full resets it. Reaching `max_partial_ops` marks cleanup due;
menu navigation and Home cooldown can defer it without losing the count.
Fast does not reset the counter. Failed refreshes do not change the count or
cooldown timestamp.

The default threshold stays at 20; cleanup timing is time-aware rather than
using adaptive per-frame weights. Host tests cover cooldown boundaries, header
coverage, deferred cleanup, saturation, and clock wraparound in
[`go_display_refresh.tests.cpp`](../tests/go_display_refresh.tests.cpp).

### Fast Refresh: Temperature Override

The Fast tier uses a vendor-documented technique for the GDEY0213B74 panel:

1. SW reset clears all SSD1680 registers
2. Read the built-in temperature sensor, then override the temperature
   register to 100 °C (`0x64`)
3. Reload the OTP LUT — the controller selects a faster, more aggressive
   waveform designed for high-temperature operation
4. Re-establish display geometry (data entry mode, RAM windows, cursor)
5. Write full frame to both RAM planes (0x24 and 0x26 — ensures basemap
   coherence for subsequent Partial refreshes)
6. Trigger with `0xC7` (skips LUT loading since it was done in step 3)

Writing both RAM planes ensures that after a Fast refresh, the basemap
(RAM 0x26) matches the displayed content. Subsequent Partial refreshes
(which diff 0x24 vs 0x26) produce correct results.

### Setup Session Refresh Policy

`Screen::Info`, `Screen::Provisioning`, `Screen::ProvisioningConfirm`, and
`Screen::GettingStarted` share the setup-session refresh policy:

- **Crossing the session boundary in either direction forces Full.**
  Any non-session screen entering a session screen, or any session
  screen returning to Home, runs a full GC waveform. This
  prevents the prior layout from ghosting under the new one. The
  menu-cleanup flag is cleared at the boundary; successful Full completion
  resets the counter.
- **All intra-session transitions are Partial, regardless of layout
  change.** This includes `Info` text updates
  (`Connecting to saved Wi-Fi...` or manufacturing's `Trying default Wi-Fi...`
  → `Connected!\n<ip>` or a connection-failure message), Provisioning status updates, the
  `Provisioning ↔ ProvisioningConfirm` overlay, the No ↔ Yes toggle in
  the confirmation overlay, and the in-session `Info → Provisioning`
  jump. The partial worker writes the **full canvas** (y = 0..249) for
  session screens, so even visually-disjoint layouts (Info's centered
  text block versus Provisioning's full-canvas QR layout) clear
  cleanly without falling back to the Full waveform's ~3 s flash.

Menu partials write only the body (y = 18..249), except returns to Home, which
include the header. Home cooldown partials also
include the header when needed. `update()` selects the region before handing
the immutable frame to the worker.

### Session-Screen Drawing

Session screens skip `_draw_status_bar()` and `_draw_snackbar()`:

- `_draw_info()` renders a centered word-wrapped text block in the
  body region (y ≥ 18 clamp). Uses `compute_wrapped_lines()` with a
  `u8g2_GetStrWidth` closure as the `StrWidthFn`, ASCII only, font
  `u8g2_font_helvB12_tf`. Multi-line text honours explicit `\n` as
  hard breaks and word-wraps each paragraph at the last space
  boundary that fits.
- `_draw_provisioning()` renders the title (`Connect to Wi-Fi`),
  transport-specific QR code (drawn from `v.qr` —
  encoded by UIManager: companion-app URL for BLE, Wi-Fi `WIFI:` join
  descriptor for the captive-portal AP), caption, instructions
  (SSID + password from `provisioning.ap_ssid` /
  `provisioning.ap_password` in Wi-Fi), status line (auto-wrapped to
  at most 2 lines via the same word-wrap helper), helper text, and
  two action rows. Labels switch on `provisioning.transport`. Module
  pixel size and quiet zone are product-local; the QR matrix data
  comes from `airgradient-provisioning`.
- `_draw_provisioning_confirm()` renders the question text from
  `list.rows[0].text` (provided by `UIManager::populate_provisioning_confirm_rows()`)
  and two filled / framed buttons (`No` index 0, `Yes` index 1)
  driven by `list.selected_row`.

### Display Update Suppression

The orchestrator suppresses background paints on menu screens, pairing focus,
and active setup sessions. Sensor caches and BLE notifications still update;
the display catches up on an explicit render. Rejected Home feedback is retried
without bypassing these gates. See
[Background Display Suppression](orchestrator.md#background-display-suppression).

Shake-refresh progress is an explicit user-requested update. The orchestrator's
`update_refresh_display()` submits it with `wait=true` on Home and menus so
progress text can change and clear while a menu is open. It still skips active
setup sessions and the pairing focus screen. Snackbar text and persistence
belong to the orchestrator and UI Manager; Display Service only renders the
supplied values and selects the normal refresh tier.

## Rendering Pipeline

Frame assembly order:

1. Clear buffer to 0xFF (white)
2. Set draw color to 0 (black)
3. Dispatch full-canvas dashboards, shutdown, pairing, and setup screens without
   ordinary status-bar/snackbar chrome
4. Otherwise draw the status bar, screen body, and snackbar

Screen dispatch:

- **FG learning dashboard:** when `DisplayValues::show_fg_dashboard` is set, the
  pipeline routes to the dedicated full-canvas `_draw_fg_learning_dashboard()`
  (no status bar, no snackbar) before any other screen dispatch. It renders the
  `FgLearningDashboardData` aggregate — phase banner, cycle, SOC / voltage /
  signed current, FCC drift, FG temperature, and the `FC` / `CHG` / `DSG` /
  `QMAX_UP` / `RES_UP` / `OCVTAKEN` flags — or `FG: NO DATA` when invalid. Built
  directly by `FgLearningRunner` (no `UIManager`). See
  [`fg_learning.md`](fg_learning.md).
- **Home:** PM2.5 and CO2 hero blocks above the measurement grid or active
  chart details. Only the chart header is highlighted while browsing;
  hero values remain unhighlighted. See [Home Charts](#home-charts).
- **MainMenu:** Home screen (metric cleared to None) + overlay at y=162.
  The 2 px-thick 1st grid divider is preserved as the menu top border.
  Menu rows use full 128 px-wide selection rects. The rows are Exit Menu, Start Tracking
  (Idle) / Tracking (Recording or Paused), and Settings. See
  [Screen Navigation](ui_manager.md#screen-navigation) for the Settings hierarchy.
- **TrackingMenu/TrackingStatus/Settings/Operations/WifiSettings/DisplayTouch/SettingsChoice/TagList/Confirm/About:** Full-screen list with
  full 128 px-wide selection rects and vertically centered text. A
  separator line between the header rows (Exit/Back) and content rows
  uses a 2 px content offset to avoid touching.
- **TrackingMenu:** Exit, Back, Status, Pause Tracking / Resume Tracking, and Stop
  Tracking. Status is selected on entry.
- **TrackingStatus:** Session and GPS views use nine rows of at most 19 characters,
  above the snackbar. Only Exit, Back, and the view switch are selectable.
  Updates are always body-only Partial (Y=18..249), leaving the top bar unchanged;
  cleanup resumes after exit. See [Tracking Status](ui_manager.md#tracking-status).
- **PairingPasskey:** "Bluetooth Pairing" title (`helvB14_tf`, baseline
  y=35), 3 px-thick divider at y=49 (shared chrome with `Shutdown*`),
  6-digit passkey (`logisoso32_tr`, baseline y=145), and "Enter on
  phone" hint (`helvR12_tr`, baseline y=215). No status bar, no
  snackbar.
- **ShutdownUser / ShutdownCharging / ShutdownCharged / ShutdownDischarge / ShutdownTemperature /
  ShutdownTemperatureLow:** Unified template — `"AirGradient"` brand header
  (`helvB14_tf`, baseline y=34),
  3 px-thick divider at y=49, reason-specific icon centred at
  (`SCREEN_W / 2`, y=94), and a title/action/detail text block
  (`helvB14_tf` titles at y=151/169, `helvR12_tr` action at y=198,
  `helvR08_tr` detail at y=214). Icons are drawn from u8g2 primitives
  (power circle, battery body, thermometer with heat-wave lines). No
  status bar, no snackbar. The renderer dispatches on the Screen
  variant. The temperature icons use heat-wave lines for high temperature and
  a snowflake for low temperature. `ShutdownCharging` uses a static battery
  outline and filled lightning bolt drawn with u8g2 primitives. It has no
  percentage or animation. `ShutdownCharged` fills the battery outline and
  shows "Battery Full". The display sleeps after painting and refreshes only
  when charging stops or resumes, following the
  [charging-only page policy](power_management.md#charging-only-light-sleep).
  On unplug, the charging-only
  runner wakes the display for a full `ShutdownUser` refresh before shutdown.

### Home Charts

Intervals below 300 seconds hide temperature and humidity cells and charts
because frequent PM operation heats the enclosure. This is a display policy:
collection, storage, and cloud, BLE, and local-server payloads retain those fields.

With no active browsing selection, the lower rows are:

| Interval | Visible Pinned Chart | Rows Below PM2.5 and CO2 |
|---|---|---|
| Below 300 s | Yes | TVOC/NOx; pressure/altitude; chart |
| Below 300 s | No | TVOC/NOx; pressure/altitude; chart hint |
| 300 s or longer | Yes | Temperature/humidity; TVOC/NOx; chart |
| 300 s or longer | No | Temperature/humidity; TVOC/NOx; pressure/altitude |

Below 300 seconds, the empty chart row shows “Pin a chart here” for None or
“Not available” for pinned Temperature/Humidity. These are single-line, centered
labels in the small regular font. A supported chart with no history stays blank.
At longer intervals, None uses the pressure/altitude row instead of a hint.

While unlocked and browsing, these rows become the highlighted metric header,
Min/Max, and chart. The header has a regular metric name above a bold value and
unit; TVOC/NOx have no unit suffix. Up/down icons flank the centered header.
Temperature uses °C/°F in the grid, header, and Min/Max. Empty history shows
dashes for Min/Max and no plotted line.

Locked and unselected views show the pinned chart without a title, highlight,
navigation arrows, or Min/Max. See [Pinned Charts](ui_manager.md#pinned-charts)
for selection and interval rules. Timer wake uses the same history extraction;
the early button-wake snapshot retains the preference but has no chart samples
until the normal update supplies them.

### Fonts

| Font | Usage |
|---|---|
| `u8g2_font_logisoso32_tr` | Hero section values (PM2.5, CO2), Pairing passkey |
| `u8g2_font_logisoso16_tr` | Hero section metric name labels |
| `u8g2_font_helvB14_tf` | Shutdown brand header / title lines, Pairing title |
| `u8g2_font_helvR12_tr` | Hero section unit labels, Shutdown action line, Pairing hint |
| `u8g2_font_helvR08_tr` | Grid and chart-header labels, About page info text, Shutdown detail line |
| `u8g2_font_helvB08_tf` | Grid and chart-header values and units, About page title |
| `u8g2_font_6x10_tr` | Menu/list row text, logo text |
| `u8g2_font_siji_t_6x10` | Battery glyph, plug glyph (57410), Wi-Fi glyphs (connected 57419 / disconnected 57879), GPS glyph, clock glyph (0xE016) |
| `u8g2_font_open_iconic_all_1x_t` | Lock icon (glyph 0xCA), chart navigation arrows |
| `u8g2_font_open_iconic_thing_1x_t` | Unlock icon (glyph 0x44) |

### Status Bar — Wi-Fi Icon

The Wi-Fi icon uses `header.connectivity`. `wifi_enabled` is true when Wi-Fi is
enabled or manufacturing is active. `wifi_connected` (`WifiService::is_online()`)
selects the connected (57419) or disconnected (57879) glyph. Tracking stops the station but retains the saved
preference, so the disconnected glyph can remain visible. Wi-Fi and BLE icons can be shown together when an
unlocked session retains the station. Lock, Wi-Fi, and BLE use consistent gaps;
header comparison includes both Wi-Fi flags so connection changes repaint it.

### Status Bar — Battery and Plug Icons

The battery glyph's visible right edge is pinned to the screen's right edge.
Three visual states:

| State | Icons |
|---|---|
| On battery | Battery level glyph only |
| Charging | Charging bolt glyph (57914) |
| Plugged, not charging | Plug glyph (57410) + battery level glyph |

The plug icon appears left of the battery glyph when `header.battery` reports
`is_plugged_in && !is_charging` and a battery percentage is available.
The bolt may remain at 100% while the charger finishes its taper; percentage
alone does not select the plug icon.

The tracking/logging slot sits left of the plug when visible, otherwise left
of the battery. Adjacent visible bounds have four blank pixels between them,
matching the other status icons. Layout uses glyph widths and bearings so
switching between battery and charging glyphs preserves that gap. See
[`status_right_layout()`](../main/go_display_geometry.h).

`_is_header_changed()` includes `battery.is_plugged_in` so plug/unplug
transitions trigger a status bar redraw.

### Status Bar — Tracking and Logging Indicators

Tracking and measurement logging share one slot beside the battery/plug group:

| State | Indicator |
|---|---|
| Tracking Recording | Filled dot |
| Tracking Paused | Two vertical bars |
| Tracking Idle, measurement logging enabled | Hollow ring |
| Tracking Idle, measurement logging disabled | None |

The dot and ring use the same center and two-pixel radius (5 × 5 pixels).
They are drawing primitives, requiring no additional icon font. Tracking
indicators take precedence over `header.logging_active`.

The ring stays visible between scheduled measurements. It indicates that
background logging is enabled and eligible to run, not that an individual
append or sync succeeded. The orchestrator supplies this state according to
[Measurement Logging](orchestrator.md#measurement-logging); timer-wake frames
use the saved setting. Changes to logging activity participate in header
comparison so toggling the setting redraws the indicator.

### Status Bar — Missing Datetime

When `header.datetime_valid` is false, the center of the status bar shows the
existing Siji clock glyph (`0xE016`, hands pointing up and right) with a small
X overlapping its bottom-left corner. A white patch separates the X from the
clock outline. The complete nine-pixel-wide symbol is centered as one icon.
No time text or replacement icon appears there once datetime is valid.

The header flag reflects whether the current system UTC is at least
2020-01-01, using `is_utc_time_valid()`. It does not measure clock accuracy or
sync recency; losing GPS alone does not make an established clock invalid.
Interactive, timer-wake, and early button-wake frames use the same check.
Validity changes participate in header comparison. See
[Datetime Status](orchestrator.md#datetime-status) for time sources and refresh
triggers.

### Value Formatting

| Metric | Rules |
|---|---|
| PM2.5 | <100: one decimal; >=100: integer; >999: "999+"; USAQI: EPA breakpoints |
| CO2 | Integer ppm; >9999: "9999+" |
| Temperature | One decimal, °C or °F; conversion: `F = C * 9/5 + 32` |
| Humidity | Integer percent |
| TVOC/NOx | No unit suffix; index values while continuously measuring, raw values on the energy-saving fast path |
| Pressure | Integer hPa; >9999: "9999+ hPa" |
| Altitude | Integer meters by default; `preferences.use_feet` converts with `m × 3.28084` and renders the full rounded value with `ft`; meters >9999 render `9999+ m` |
| Invalid | "-" for any metric |

## Edge Cases / Errors

- `update(wait=false)` rejects a busy framebuffer; the caller chooses whether
  to retry. `wait=true` waits for ownership, not completion of the new refresh.
- Driver initialization or worker creation failure returns `false` from `init()`.
  Deferred SPI failure occurs later and is logged by the worker.
- `flush()` has no success result. Hardware failures release the framebuffer but
  do not advance the successful-refresh counter or cooldown timestamp.
- Display and storage share SPI arbitration. Keep borrowed GPIO backends alive
  and initialize the board's expander before either peripheral uses it.

## Verification

Host tests cover [refresh policy](../tests/go_display_refresh.tests.cpp),
[geometry](../tests/go_display_geometry.tests.cpp),
[boot frame restoration and timer-wake charts](../tests/go_app.tests.cpp), and
[text wrapping](../tests/go_text_wrap.tests.cpp). The
[UI tests](../tests/go_ui.tests.cpp) verify frame values and navigation; the
[host-test workflow](../../../tests/README.md) describes execution.
The real SPI worker and panel driver are excluded under `TEST_HOST`. Device
checks must establish waveform timing, ghosting, shared-bus behavior, and
readability; host stubs do not prove a frame was physically painted.

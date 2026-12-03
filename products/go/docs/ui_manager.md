# UI Manager

Product-specific UI state machine for AirGradient Go. Manages screen
navigation, menu/list selection, metric browsing, snackbar notifications,
and chart data extraction.

## Files

| File | Purpose |
|---|---|
| [`products/go/main/go_ui.h`](../main/go_ui.h) | `UIManager` class, `UIAction`, `BuildContext` |
| [`products/go/main/go_ui.cpp`](../main/go_ui.cpp) | Screen state machine, input dispatch, row population, chart extraction |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `Screen`, `DisplayValues`, `ListRow`, `MAX_LIST_ROWS` | product (`go_display.h`) | Display data types and row structs returned by `build_values()` |
| `Metric`, `InputSource`, `InputType`, `TrackingState` | product (`go_types.h`) | Chart identifiers, input classification, and tracking state |
| `MeasuresAGo`, `MeasuresInvalid` | `airgradient-common` (`measures_types.h`) | Measurement struct + sentinels read from `BuildContext` |
| `GoSettings` | product (`go_settings.h`) | Initial settings-state sync via `sync_settings()` and reverse mapping via `apply_to_settings()` |
| `ProvisioningTransport` | `airgradient-provisioning` (`types/provisioning_types.h`) | Selected provisioning transport on `Screen::Provisioning` |
| `QrCode`, `encode_go_to_app_qr`, `encode_wifi_qr`, `encode_url_qr`, `WifiAuth` | `airgradient-provisioning` (`services/provisioning_qr.h`) | QR encoding for the Provisioning page (per transport) and the Getting Started page (`encode_url_qr` for the setup URL). One shared ~212 B `QrCode` member; re-encoded on screen entry / transport switch. |
| `format_ipv4_be` | `airgradient-common` (`common.h`) | Format the network-byte-order IP for the Provisioning `Connected! a.b.c.d` status line |

No RTOS. No ESP-IDF. Fully testable on host.

## Architecture

The UI Manager is a **pure state machine** with zero hardware or RTOS
dependencies. It never touches the event queue or the Display Service
directly. The orchestrator drives it:

The orchestrator synchronizes tracking state after boot and before rendering,
passes unlocked input to `handle_input()`, and executes the returned action.
For rendering, it clears expired messages, builds values, and submits the frame.
An accepted frame containing a pending snackbar starts that message's timer.

`BuildContext` supplies external readings, runtime status, history, and diagnostic
data. Display preferences come from UIManager's synchronized settings; see
[Frame Inputs and Settings](#frame-inputs-and-settings). UIManager never stores
references to services.

`sync_tracking_state()` owns tracking state and dismisses ended-session menus.
The orchestrator synchronizes at boot and before rendering; input uses that
maintained state. `build_values()` does not change tracking state or navigation,
and its context must match the synchronized state.

`UIManager::Config` carries `firmware_version`, `serial_number`, and
`ap_password` (defaults to `"cleanair"`). `ap_password` must match
`WifiService::Config::ap_password` so the Wi-Fi QR descriptor and the
on-screen password line agree.

| Field | Default | Purpose |
|---|---|---|
| `firmware_version` / `serial_number` | Supplied by caller | Borrowed identity strings; keep alive for the UI lifetime |
| `ap_password` | `"cleanair"` | Match the Wi-Fi provisioning password |
| `capabilities` | Empty set | Board features supplied by application wiring; controls Touch LED and Battery Calibration visibility |

Without calibration, Play Melody follows Accelerometer Test directly; navigation
and selection use the shorter menu. Without touch LEDs, Display & Touch ends
at LED Brightness and the Peripheral Test summary omits Touch LED. See
[board capabilities](hardware_init.md#board-variants).

## Public API

The orchestrator is the single owner of mutable UI state. Calls return actions
or frame descriptions; they do not persist settings, operate hardware, or
submit display work themselves.

| Caller Task | Contract |
|---|---|
| Handle input | `handle_input()` updates local navigation and returns a `UIActionResult`; the orchestrator executes effects and supplies success/failure feedback. |
| Build a frame | Synchronize tracking/settings state, then call `build_values(ctx)`. It preserves navigation and tracking state. Its context must agree with the synchronized state. |
| Apply settings | `sync_settings()` imports active settings; `apply_to_settings()` merges UI choices into a supplied candidate without losing custom interval seconds. Persistence remains external. |
| Enter a screen | Use entry helpers such as `open_tracking_status()` and `open_provisioning()` to initialize cursors and session state. `set_screen()` only changes the enum. |
| Show narration | `show_info()` copies text, so the caller need not retain its string. Setup and pairing helpers own their screen-specific state. |
| Show feedback | `show_snackbar()` copies text. Mark transient messages submitted only after frame acceptance; see [snackbar lifecycle](#snackbar-lifecycle) for expiry and persistent-message priority. |
| Leave a session | `reset_to_home()` clears the transient metric selection; saved pinned-chart preference remains intact. |

See [`go_ui.h`](../main/go_ui.h) for complete entrypoints and
[DisplayValues ownership](display_service.md#displayvalues) for the lifetime of
borrowed text, chart, and QR data returned by `build_values()`.

### Frame Inputs and Settings

[`BuildContext`](../main/go_ui.h) requires a reference to corrected sensor
readings. It groups battery and connectivity status, chart history, GPS-test
timing, accelerometer diagnostics, and current-session tracking status. The
cached GPS reading is shared by Tracking Status and GPS Test. Sensor, history,
and GPS inputs are borrowed for the duration of `build_values()`; optional
inputs default to unavailable data or empty history. Battery and connectivity
use the same small value types as the display header.

`build_values()` derives temperature units, altitude units, and PM display format
from UIManager's synchronized settings, alongside the pinned chart and active
measurement interval. The context supplies live state such as locking and GPS
availability, along with datetime validity and logging activity. The latter
two flags pass through to the display header; their
[status-bar rendering](display_service.md#status-bar--tracking-and-logging-indicators)
belongs to DisplayService. Snackbar timing is supplied explicitly to the
submission and expiry methods described in [Snackbar Lifecycle](#snackbar-lifecycle).

The orchestrator synchronizes settings after boot loading and during successful
settings activation, before runtime effects can render intermediate frames.
Failed UI saves restore the previous active settings; see
[Settings Activation](orchestrator.md#apply_settings_change) for ordering and
rollback behavior.

## UIAction Events

`handle_input()` returns a `UIActionResult`. The `action` field tells the
orchestrator what happened:

| UIAction | Trigger | Notes |
|---|---|---|
| `StartTracking` | Duration option after Main Menu: "Start Tracking" | Starts only when an option is selected; carries `duration_minutes` |
| `SetTrackingDuration` | Duration option from Tracking menu | Replaces or cancels the active countdown; carries `duration_minutes` |
| `PauseTracking` | Tracking: "Pause Tracking" | Retains the session |
| `ResumeTracking` | Tracking: "Resume Tracking" | Continues the retained session |
| `StopTracking` | Tracking: "Stop Tracking" | Ends a Recording or Paused session |
| `SettingsChanged` | Settings: any other choice | |
| `ClearData` | Confirm: "Yes" (from "Clear Data") | |
| `CalibrateCo2` | Confirm: "Yes" (from "CO2 Calibration") | |
| `SaveTag` | TagList: tag selected | `tag_index` + `tag_label` fields set (plumbing preserved, menu entry removed) |
| `ConfirmSwitchProvisioningTransport` | ProvisioningConfirm: "Yes" on a switch-transport overlay | Orchestrator latches `SwitchingTransport`, renders + flushes, then calls `WifiService::switch_provisioning_transport()` |
| `ConfirmCancelProvisioning` | ProvisioningConfirm: "Yes" on a cancel-setup overlay | Orchestrator routes to `cancel_wifi_setup()` |
| `AckOnboarding` | GettingStarted (boot gate): Menu long press on `Hold menu to start` | Orchestrator calls `mark_onboarding_done()` then `leave_session_to_home()` if the save succeeds |

Opening the main menu resets the active metric to `None`, clearing the browsing
header and statistics behind the overlay. It does not change the pinned chart.

The UI Manager does **not** show snackbars for action-producing dispatches.
The orchestrator owns all user feedback because it executes the actual
operation and knows whether it succeeded (e.g., `clear_data()` may report
partial failure).

## Screen Navigation

```mermaid
flowchart TD
    Home --> MainMenu
    MainMenu -- Exit --> Home
    MainMenu -- Start Tracking --> Duration["Duration picker"]
    Duration -- Choose for new session or Exit --> Home
    Duration -- Back --> Parent["Main or Tracking menu"]
    TrackingMenu -- Duration --> Duration
    Duration -- Choose for active session --> TrackingMenu
    MainMenu -- Tracking --> TrackingMenu
    TrackingMenu -- Back --> MainMenu
    TrackingMenu -- Status --> TrackingStatus
    TrackingStatus -- Back --> TrackingMenu
    TrackingStatus -- Exit --> Home
    TrackingMenu -- Exit, Pause, Resume, or Stop --> Home
    MainMenu --> Settings
    Settings -- Back --> MainMenu
    Settings --> Operations
    Settings --> Wifi["Wi-Fi"]
    Settings --> DisplayTouch["Display & Touch"]
    Operations -- Back --> Settings
    Wifi -- Back --> Settings
    DisplayTouch -- Back --> Settings
    Operations --> Choice["SettingsChoice"]
    Wifi -- Wi-Fi or Home Assistant --> Choice
    DisplayTouch --> Choice
    Choice -- Apply or Back --> Owner["Owning group, source row selected"]
    Operations -- CO2 Calibration --> Confirm
    Settings -- Clear Data --> Confirm
    Confirm -- No or Back --> Owner
    Confirm -- Yes --> Home
    Settings --> HardwareTest["Hardware Test"]
    HardwareTest -- Back --> Settings
    HardwareTest -- Play Melody --> Melody["SettingsChoice: Chime / Tetris"]
    Melody -- Play or Back --> HardwareTest
    HardwareTest -- Battery Calibration --> Confirm
    Settings --> About["Existing About Device page"]
    About -- Back --> Settings
    Settings -- Setup Guide --> GettingStarted
    GettingStarted -- Back --> Settings
```

MainMenu has three rows: Exit Menu (0), Start Tracking / Tracking (1), and
Settings (2). GPS Test remains available regardless of Wi-Fi preference.
When Idle, Start Tracking opens the [duration picker](#tracking-duration).
Selecting a duration starts the session and returns Home. When Recording or
Paused, Tracking opens `Screen::TrackingMenu` with Exit, Back, Status,
Pause Tracking / Resume Tracking, Stop Tracking, and the duration row. Status is
selected on entry. Back returns to MainMenu with Tracking selected; Exit, Pause,
Resume, and Stop return Home.

`sync_tracking_state()` keeps the menu aligned with BLE and other state changes.
If a Stop or countdown expiry ends the session while TrackingMenu,
TrackingStatus, or the active-session duration picker is open, it returns
directly to MainMenu with Start Tracking selected. The paused state uses a
two-bar icon in the recording dot's position.

Settings → Wi-Fi opens `Screen::WifiSettings`, with Wi-Fi and Home Assistant
choices. Both offer Off and On and emit `SettingsChanged`. Enabling Wi-Fi
requests setup; saved-network connection or provisioning may replace Home.
Changing an interval uses the same settings activation boundary.

Every ordinary list submenu starts with Exit (0) and Back (1). The content
rows follow this order:

| Menu | Content Rows |
|---|---|
| Tracking | Status, Pause Tracking or Resume Tracking, Stop Tracking, Stop after / Stop in |
| Settings | Operations, Wi-Fi, Display & Touch, Setup Guide, About Device, Hardware Test, Clear Data |
| Wi-Fi | Wi-Fi, Home Assistant |
| Operations | Idle Interval, Tracking Interval, GPS Mode, Auto Lock, CO2 Calibration, Buzzer, Log Measurement |
| Display & Touch | Pinned Chart, Temperature Unit, Altitude Unit, PM Display, LED Indicator, LED Brightness, Touch LED (V1 only) |
| Hardware Test | Peripheral Test, GPS Test, Accelerometer Test, Battery Calibration (V1 only), Play Melody |

Settings has nine rows including Exit and Back. It and its groups fit on one
page. Opening Settings selects Operations; Operations selects Idle Interval,
Wi-Fi selects the Wi-Fi preference, Display & Touch selects Pinned Chart,
and Hardware Test selects Peripheral Test. Reopening these menus selects the
first content row. Back or double-press from Wi-Fi returns to Settings with
Wi-Fi selected; from Settings, it returns to MainMenu with Settings selected.
Choice screens select the active value; applying an ordinary setting returns
to its owning group on the source row. Back and double-press restore that
same parent selection without applying a change. Play Melody also returns to
its owning Hardware Test menu. Its choice screen retains ordinary auto-lock
behavior; the Hardware Test menu and live diagnostic screens suppress
inactivity auto-lock.

About Device retains its existing rendering and identity fields. Back returns
to Settings on About Device. Setup Guide is Settings row 5 and reopens
`Screen::GettingStarted` through `show_getting_started(false)`. It has a single
Back action, which restores the Setup Guide row without changing
`onboarding_done`. The boot-gate entry uses `show_getting_started(true)` and
shows `Scan for guide` under the usage-guide QR and keeps
`Or just use it right now` above a single highlighted area containing
one bold `Hold menu to start` line. The screen does not display a hold duration.
Short presses and double taps do nothing; the default one-second Menu long
press emits `AckOnboarding` while Menu is still held.
The guide is available after initialization while sensors warm up. The
orchestrator persists onboarding before opening unlocked Home, which shows
dashes if readings are not ready yet. A failed save keeps the guide open for
another hold. Sensor events do not dismiss the guide or a pairing screen.

Tag-list plumbing (`dispatch_tag_list`, `open_tag_list`, `SaveTag`) remains
unreachable from the menu. Shutdown, PairingPasskey, Info, Provisioning, and
ProvisioningConfirm are opened directly by the orchestrator and retain their
existing controls.

### Tracking Duration

Start Tracking opens `SettingsChoice` with Off selected. Options are Off,
15, 30, 60, 120, 240, and 480 minutes. Choosing an option emits `StartTracking`
and returns Home; Back or Exit cancels without starting a session.

During Recording or Paused, the Tracking menu's last row shows `Stop after: Off`
or `Stop in: <minutes>m`. Remaining minutes are rounded up and recomputed when
the menu is rendered, such as during navigation; there is no countdown-only
refresh. Selecting this row opens the same picker. A choice emits
`SetTrackingDuration` and returns to Tracking with that row selected. Off cancels
auto-stop, while a positive value replaces the countdown from now. Pause does
not pause the countdown.

The picker uses its parent menu to distinguish starting a new session from
changing an active one. It is a session action, not a persisted setting, and
opens with Off selected rather than selecting a previous duration. Runtime
ownership belongs to [Tracking Auto-Stop](orchestrator.md#tracking-auto-stop).

### Tracking Status

Tracking → Status calls `open_tracking_status()`, selecting Session and Back.
Each view has nine rows of at most 19 ASCII characters, leaving room for the
snackbar. Up/down cycle through Exit, Back, and the view switch; metric rows
are read-only.

| Row | Session View | GPS View |
|---|---|---|
| 0 | Exit | Exit |
| 1 | Back | Back |
| 2 | `GPS details > (1/2)` | `Session > (2/2)` |
| 3 | State: Recording / Paused | GPS: On / Off |
| 4 | UTC | Fix: NoFix / 2D / 3D / `--` |
| 5 | Active recording duration | Sats |
| 6 | Elapsed session duration | HDOP |
| 7 | Points | Lat |
| 8 | Last record age | Lon |

Back and double Menu restore TrackingMenu with Status selected. Exit and
long Menu return Home. Updates preserve the view and cursor; reopening resets
them. A remote Stop returns to MainMenu with Start Tracking selected.

Status does not auto-lock. Leaving starts a fresh configured timeout; manual
Power locking and safety shutdowns remain available.

`BuildContext::tracking_status` supplies durations and point-count validity.
Unknown values show `--`; known zero points show `Last: No points yet`.
Durations use `HH:MM:SS` below 24 hours and `<days>dHH:MM` afterward.

GPS values come from the cached snapshot. UTC and coordinates require enabled
GPS, a recognized 2D/3D fix, and valid fields; UTC has no system-clock fallback.
Zero satellites is valid. HDOP must be finite and positive, using scientific
notation at 10000 or above to fit the row.

Values update on entry, input, tracking changes, and every five seconds while
visible. The orchestrator schedules refreshes; the UI reads no hardware,
storage, or clocks.

### TouchEnter Gestures (Back / Exit)

`TouchEnter` (CH1 on V1, CH3 on V2; see [input mapping](input_service.md#board-configuration))
also carries two gestures handled at the top of
`handle_input()`:

- **Double-press** → `navigate_back()`: go one level up to the parent screen,
  the same target (and parent-cursor restore) as the on-screen `Back` row.
  `navigate_back()` is the single source of truth — the `Back` rows call it.
- **Long-press** → `go_home()`: exit straight to Home from any depth.

Both are no-ops on Home, Provisioning, ProvisioningConfirm, and
non-interactive screens. Boot-gate GettingStarted handles Menu separately:
long press acknowledges onboarding, and double press does nothing.
While locked they hit the orchestrator's "Unlock First" gate like any touch.

`Screen::GettingStarted` is the simplified sibling of `Screen::Provisioning`
— it reuses the same 128×250 canvas and QR pipeline but drops the
connection-status band and second action row. It has a single
action row whose label and behavior depend on the entry source (boot gate
hold `Hold menu to start` → `AckOnboarding`; `Settings → Setup Guide` tap `Back` →
`Settings`). TouchUp / TouchDown are no-ops; only TouchEnter is meaningful.

`Screen::Info` has no interactive elements — every input is dropped by
`handle_input()`. `Screen::Provisioning` accepts TouchUp / TouchDown to
toggle between row 0 (switch transport) and row 1 (cancel setup), and
TouchEnter opens `Screen::ProvisioningConfirm`.
`Screen::ProvisioningConfirm` accepts TouchUp / TouchDown to toggle
between `No` (index 0, default) and `Yes` (index 1); TouchEnter on `No`
returns to `Provisioning`, TouchEnter on `Yes` emits
`ConfirmSwitchProvisioningTransport` or `ConfirmCancelProvisioning`
depending on the stored kind.

The Confirm screen is shared by CO2 Calibration, Clear Data, and Battery
Calibration. `_confirm_source_setting` holds a typed action identity and
`_confirm_parent` records the owning menu. Back and No restore that menu's
cursor; Yes returns Home and emits the action for the orchestrator to execute.
The initial selection remains Back. Battery Calibration follows its existing
factory-state write and reboot path.

## Navigation Patterns

| Screen | Style | Wrapping | Scroll |
|---|---|---|---|
| Home (metrics) | None, PM2.5, CO2, Temperature, Humidity, TVOC, NOx, Pressure, Altitude; skip Temperature/Humidity below 300 s | Yes | N/A |
| MainMenu | Circular; three rows | Yes | N/A |
| TrackingMenu | Circular (6 rows) | Yes | None |
| TrackingStatus | Circular (3 selectable rows, 6 informational rows) | Yes | None; Session/GPS view switch |
| Settings / Operations / WifiSettings / DisplayTouch / HardwareTest | Circular | Yes | None; at most 9 rows including Exit/Back |
| SettingsChoice | Circular | Yes | Sliding window (8 items) |
| TagList | Circular | Yes | Page-based (8 items) |
| About | Circular | Yes | N/A (2 items) |
| Confirm | Circular | Yes | N/A (5 items, index 2 non-selectable) |
| Provisioning | Circular (2 rows) | Yes | N/A |
| ProvisioningConfirm | Circular (2 buttons, No default) | Yes | N/A |
| Shutdown | N/A (no input) | N/A | N/A |
| PairingPasskey | N/A (no input) | N/A | N/A |
| Info | N/A (no input — all touch events dropped) | N/A | N/A |
| GettingStarted | N/A (single action row; only TouchEnter acts) | N/A | N/A |

## Internal Settings State

The UI Manager stores most settings as option indices internally. It stores
Wi-Fi and measurement logging as booleans and both measurement intervals as exact
seconds, preserving valid values that do not match a fixed display choice.
This state drives the settings row labels and pre-selects the current value when
opening a SettingsChoice screen. `SettingId` identities are independent of menu row
positions. `_choice_parent` records the owning menu, whose cursor remains in
place while a choice is open.

| Setting ID | Label | Options |
|---|---|---|
| Setup Guide | `Setup Guide` (Settings row 5) | Action row — opens `Screen::GettingStarted` |
| Temperature Unit | `Temperature Unit: C / F` | C, F |
| Altitude Unit | `Altitude Unit: m / ft` | m, ft |
| PM Display | `PM Display: ug/m3 / USAQI` | ug/m3, USAQI |
| Idle Interval | Idle cadence | 5m, 15m, 1h. A non-fixed saved value prepends `Custom (<seconds>s)` |
| Tracking Interval | Recording and Paused cadence | 3s, 10s, 30s, 60s, 5m, 15m, 1h. A non-fixed saved value prepends `Custom (<seconds>s)` |
| Log Measurement | `Log Measurement Off / On` under Operations | Off, On; default Off |
| GPS Mode | `GPS: ...` (summary uses `When tracking`) | Always Off, On When Tracking, Always On |
| Wi-Fi | `Wi-Fi: Off / On` under Settings → Wi-Fi | Off, On |
| Auto Lock | `Auto Lock: Off / 10s / 30s / 60s` | Off, 10 Seconds, 30 Seconds, 60 Seconds |
| Back LED Indicator | `LED Indicator: AQI / CO2` | AQI, CO2 |
| Back LED Brightness | `LED Brightness` | Off, Dim, Mid, Bright |
| Touch LED (V1 only) | `Touch LED: ...` | Off, Dim, Bright |
| CO2 Calibration | Action row | Opens confirm dialog |
| Clear Data | Action row | Opens confirm dialog |
| Buzzer | `Buzzer: Off / On` | Off, On |
| Local Server | `Home Assistant: Off / On` under Wi-Fi | Off, On; default Off |
| Play Melody | Hardware Test action row | Chime, Tetris |

LED Indicator appears above LED Brightness in Display & Touch. Brightness omits
its value in the parent menu; its choice screen selects the current value.

Log Measurement remains selectable during Recording and Paused; the preference
applies to subsequent Idle measurements. See
[Measurement Logging](settings.md#measurement-logging).

Home Assistant is in the Wi-Fi submenu, including when Wi-Fi is off. Its
selection is retained during Tracking; see [Local Server](local_server.md).

Both interval menus retain exact saved values within their allowed ranges.
Idle choices start at five minutes; Tracking also offers shorter intervals.
The active interval follows tracking state, independently of Wi-Fi. See
[Settings](settings.md#measurement-interval-presentation).

The orchestrator calls `sync_settings(const GoSettings &)` after loading or
activating settings. A measurement interval that exactly matches a fixed choice
uses its compact label. A different valid value, such as a 420-second Idle
interval, renders as `Idle int. 420s`; its choice screen prepends and selects
`Custom (420s)`.
Selecting a fixed choice replaces the custom value and removes the custom row.

`apply_to_settings()` maps the internal state back to `GoSettings`, including
both exact intervals, `use_feet`, `local_server_enabled`, and the LED fields
(`back_led_indicator`, `back_led_brightness`, `touch_led_intensity`). Changing
an unrelated UI setting therefore preserves an active custom interval.

## Snackbar Lifecycle

`show_snackbar(text)` copies the message and marks it pending. After the display
accepts a frame containing it, `mark_snackbar_submitted()` starts its three-second
lifetime. This measures from submission, not physical refresh completion.
Repeated renders do not extend it; `clear_expired_snackbar()` removes it when due.

Opening Main Menu dismisses `Unlocked`. The orchestrator cancels obsolete expiry
timers and retries rejected Home feedback, including snackbar removal. See
[Display Update](orchestrator.md#display-update).

`show_snackbar(text, true)` creates a persistent message with no expiry.
While it is active, ordinary `show_snackbar(text)` calls, including
`show_snackbar(nullptr)`, are ignored rather than queued. Another persistent
call can update the text; `show_snackbar(nullptr, true)` explicitly clears it.
The `true` argument allows the clear through the priority guard; it does not
leave an empty persistent message.

The orchestrator owns refresh wording (`Waiting...`, `Preparing...`,
`Measuring...`) and clears it on completion or cancellation. Persistent
progress renders on Home and menu screens while the display is on and survives
menu navigation. Refresh progress changes and completion explicitly redraw
menus; ordinary background updates retain their existing suppression.
Pairing and setup screens do not display persistent progress.

## Wi-Fi Setup Surface

The Wi-Fi setup session uses three screens that the orchestrator
opens directly: `Info` (bring-up narration), `Provisioning` (transport
status + actions), and `ProvisioningConfirm` (Yes / No overlay). The
UIManager owns the per-session sub-state for these screens.

### ProvisioningUiState

Drives the Provisioning page status line. `UIManager` maps each state
to display text using the currently-active transport:

| State | BleOnly Text | WifiOnly Text |
|---|---|---|
| `Idle` | (no status line) | (no status line) |
| `WaitingForCredentials` | `Waiting for app...` | `Waiting for setup...` |
| `SwitchingTransport` | `Switching to Wi-Fi...` | `Switching to BLE...` |
| `Connecting` | `Connecting...` | `Connecting...` |
| `ConnectFailed` | `Connect failed - try again` | `Connect failed - try again` |
| `Connected` | `Connected! a.b.c.d` (`format_ipv4_be`) | `Connected! a.b.c.d` |

The orchestrator updates state via `set_provisioning_ui_state()` from
`ProvisioningStateChanged` events and via `set_provisioning_connected()`
on `ProvisioningEvent::Connected`.

### Per-Session Reset

`open_provisioning(active)` is idempotent and resets every per-session
sub-state field before showing the page:

- `_provisioning_transport = active`
- `_provisioning_row_index = 0` (switch-transport button)
- `_provisioning_ui_state = WaitingForCredentials`
- `_provisioning_confirm_kind = 0`
- `_provisioning_confirm_index = 0` (No default)
- `_provisioning_connected_ip = 0`

This guarantees the first frame of every session is clean regardless of
how the prior session was torn down (a stale `Connected! a.b.c.d` from
a previous run, a stuck Yes highlight from a previous Confirm overlay,
or a leftover `Connecting` status). Similarly,
`open_provisioning_confirm(kind)` resets the confirm cursor to `No`
before each overlay open.

### Provisioning Page Layout

The Provisioning page renders:

- Title (`Connect to Wi-Fi`, two lines, `logisoso16`)
- Transport-specific QR code with caption:
  - BleOnly: companion-app URL — `Scan to get the app`
  - WifiOnly: `WIFI:` join descriptor built from
    `airgradient-<MAC>` SSID + `_config.ap_password` —
    `Scan to auto-join`
- Transport-specific instruction lines (`Use AirGradient app` / `to
  continue` in BLE; `airgradient-<MAC>` SSID and the matching
  `Password: <ap_password>` in Wi-Fi)
- Status band between two horizontal separators with the
  auto-wrapped status text
- Helper text (`Setup without app?` / `Prefer the app?`)
- Two action rows: row 0 is the switch-transport button
  (`Use portal` / `Use app`), row 1 is `Cancel setup`

The QR matrix lives in a single `AirgradientProvisioning::QrCode` member
(`_qr`) shared by `Screen::Provisioning` and `Screen::GettingStarted`
(mutually exclusive). UIManager re-encodes it on `open_provisioning()`,
`set_provisioning_transport()`, and `show_getting_started()`, and publishes
a borrowed pointer via `DisplayValues::qr` only while one of those screens
is active.

`Screen::ProvisioningConfirm` reuses the same canvas with a centered
question line and two buttons. Question text is derived from
`_provisioning_confirm_kind` and the active transport:

| Kind | Active Transport | Question |
|---|---|---|
| 0 (switch) | BleOnly | `Switch to Wi-Fi setup?` |
| 0 (switch) | WifiOnly | `Switch to app setup?` |
| 1 (cancel) | any | `Cancel setup?` |

The switch question describes the action the user is about to take
(switch to the _other_ transport), not the source.

### Snackbar Suppression on Session Screens

`build_values()` forces `v.snackbar_text = nullptr` whenever the
current screen is `Info`, `Provisioning`, `ProvisioningConfirm`, or
`GettingStarted` —
even when a snackbar string is currently armed in the manager buffer.
This prevents a stale `Locked`, `Unlocked`, or `Wi-Fi connected` snackbar from
leaking onto the
on-screen setup flow. The orchestrator clears the buffer on session
entry; the UIManager suppression catches anything that races the
clear.

## Chart Data

`build_values()` uses `populate_display_chart()` to extract the visible metric
from corrected cache copies in `BuildContext::history`. The shared helper also
serves timer wake, validates each field, skips nonfinite samples, and supports
pressure and negative altitude. It fills `home.chart` using a 16-sample output
buffer: UIManager owns the interactive buffer; the boot path owns the timer-wake
buffer. Empty history has no sample pointer and no plotted line. Both follow the
[frame borrowing contract](display_service.md#displayvalues).

### Pinned Charts

Pinned Chart is the first setting under Settings > Display & Touch and selects
None or any of the eight metrics. PM2.5 is the initial default. The saved choice
applies while locked and whenever no metric is selected; browsing never changes
it. Locking or entering the menu clears only the transient selection.

Unlocked Up/Down browsing shows a metric header, Min/Max, and chart. Returning
to None restores the overview and the pinned chart, if enabled. Pinned Chart
None disables the automatic chart at every interval; browsing remains available.

Below 300 seconds, Temperature and Humidity are skipped during browsing. A
pinned Temperature or Humidity chart is temporarily hidden, without substituting
another chart or changing the saved choice. The empty chart area shows
“Not available”; choosing None shows “Pin a chart here”. Both are small, centered
text, visible while locked or unselected, and absent during chart browsing.
The selected thermal chart returns at 300 seconds or longer.
See [Home Charts](display_service.md#home-charts) for the visible layout.

## Edge Cases / Errors

- Input actions do not imply successful persistence or hardware operations.
  The orchestrator decides whether to activate a candidate and resynchronize UI.
- A rejected display submission leaves a transient snackbar pending; its timer
  starts only when a frame containing it is accepted.
- Unsupported board controls are omitted from navigation. Empty chart history
  has no sample pointer; hidden thermal charts preserve the saved preference.
- Entry helpers reset session state; assigning a screen enum alone can retain
  an old cursor or provisioning status.

## Verification

[`go_ui.tests.cpp`](../tests/go_ui.tests.cpp) covers navigation, settings
round-trips, display preferences, unavailable frame inputs, board capabilities,
provisioning questions and selection, snackbar timing, and chart selection.
[`go_app.tests.cpp`](../tests/go_app.tests.cpp) covers boot-frame restoration and
timer-wake charts. [Orchestrator tests](../tests/go_orchestrator.tests.cpp) cover
action execution, settings rollback and synchronization before intermediate
renders, and display admission. See the [host-test workflow](../../../tests/README.md).
These tests exercise state and frame data, not e-paper appearance or QR scanning.

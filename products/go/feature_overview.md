# AirGradient Go Feature Overview

This overview is for Go users, product and support teams, and other
non-engineering readers. Describe available features, what users observe, and
how they use the device in plain language. Avoid second-person pronouns.
Use direct instructions for actions, such as “Press Power to unlock Go.”
Keep firmware internals, protocol details, and developer terminology in the
linked technical documentation.

AirGradient Go is a portable air quality monitor for measuring personal air
quality while moving or while placed in one location. It combines environmental
sensors, GPS route tracking, an e-paper display, battery operation, BLE app
connectivity, Wi-Fi support, local storage, LEDs, and buzzer feedback.

## Product Summary

AirGradient Go is designed for people who want to understand the air quality
around them throughout the day. It can be carried outdoors, used during travel,
or placed in a fixed location. The device can work with a phone app over BLE,
connect to Wi-Fi, or save power between measurements with brief BLE broadcasts.

Key product ideas:

- Portable air quality monitoring with built-in battery.
- Live on-device readings on a low-power e-paper display.
- GPS-based route tracking for mobile measurements.
- Secure BLE connection to a phone for live data, settings, and history export.
- Wi-Fi connectivity, LAN discovery, and local integration for stationary use.
- Local storage for route and measurement history.
- Visual and audio feedback through LEDs and buzzer, where hardware supports it.

## What It Measures

AirGradient Go measures the main air quality and environmental values expected
from a portable monitor.

| Category | Measurement | User-Facing Meaning |
|---|---|---|
| Particulate Matter | PM1.0, PM2.5, PM10 | Fine particles in the air, including smoke, dust, and pollution |
| CO2 | Carbon dioxide in ppm | Ventilation and indoor air freshness indicator |
| Gases | TVOC index, NOx index | General indicators for volatile organic compounds and nitrogen oxides |
| Climate | Temperature, humidity | Ambient comfort and sensor context |
| Pressure | Barometric pressure, altitude estimate | Environmental context and altitude support |
| Location | GPS latitude, longitude, altitude, fix quality, satellites | Route tracking and map-based context |
| Power | Battery percentage, voltage, charging state | Device power and charging status |

If a sensor is warming up or temporarily unavailable, the device does not treat
that value as zero. The device display uses unavailable indicators, such as
dashes.

## Connectivity and Measurement Intervals

Go adapts to the Wi-Fi preference, tracking state and phone connection.
Wi-Fi defaults to Off. Turn it on or off from the menu or app, and use the app
to set up or change networks.

Idle Interval controls measurements without a tracking session; Tracking
Interval controls measurements during Recording and Paused. When locked,
without tracking or a phone connection, Go can save power between measurements
if Wi-Fi is off or unavailable. With Wi-Fi enabled it checks for saved networks
on later measurement wakes and reconnects when one becomes available.

## Tracking and Route Logging

Tracking is one of the key Go features. While recording, the device
combines air quality readings with GPS information and stores them as a route.

Tracking supports:

- Starting, pausing, resuming, and stopping from the device menu.
- Optional automatic stop after a selected duration, adjustable during a session.
- The same controls through a connected phone over BLE.
- GPS plus sensor data stored together as route points.
- A session ID identifying each stored tracking session.
- Adding, changing, or clearing a route name from a connected phone while
  recording, while paused, or after tracking stops. The name appears in the
  phone’s route history.
- Exporting stored route history to the phone over BLE.

Start Tracking offers a duration or Off for manual stopping. The timer can be
changed or cancelled from the Tracking menu. It continues while tracking is
paused.

Pause stops new sensor/GPS route points while retaining the session. Resume
continues the same route without filling in the paused interval. Live readings,
charts, GPS when enabled for tracking, and existing data export continue. The
display replaces the recording dot with a pause icon. A paused route must be
stopped before it can be deleted.

Starting tracking turns Wi-Fi off and makes Bluetooth available. Locking or
unlocking does not end the session. GPS may still be obtaining a fix while
sensor points are recorded. If GPS has more than a minute of sleep remaining,
Start can silently restart Go to wake it; a connected app must reconnect.
GPS On When Tracking is the default and keeps GPS running while recording or
paused. Selecting Always Off permits recording without location.

The device also keeps a short temporary measurement history for on-device charts.
This chart data is separate from the persistent route log.

## Measurement Logging

Turn on **Settings → Operations → Log Measurement** to save regular readings
on the device while not tracking. It defaults to Off and can also be changed
through Bluetooth or the local API. Logs contain sensor readings before
corrections, time, and battery percentage, without GPS data.

Logging pauses while tracking is active or paused, and resumes after tracking
stops. Turning logging off preserves saved files. Each file holds up to 1024
measurements. When storage is low, the oldest measurement-log files are
automatically deleted; a file being downloaded is temporarily protected.
This automatic deletion leaves saved routes untouched. Logs can be downloaded
over Bluetooth.

## Display and Navigation

The Go uses a 128 x 250 pixel monochrome e-paper display. E-paper is useful for a
portable device because it remains visible without constant display power.

The display can show:

- Current air quality readings.
- Battery and charging status.
- GPS, BLE, Wi-Fi, tracking, and measurement logging indicators.
- A warning when the date and time have not been set.
- Menu screens and settings.
- Pairing passkeys.
- Setup and provisioning screens.
- Warning and shutdown messages.
- Small charts based on recent measurements.

A hollow ring near the battery icon means measurement logging is on while no
route is being tracked. It stays visible between measurements. When tracking
starts, a filled dot appears in its place; pausing tracking shows two pause bars.

A clock marked with an X in the middle of the top bar means Go's date and time
have not been set. It disappears once Go receives the time from GPS or a phone.

User navigation is handled through three touch areas and physical buttons.
Common actions include opening the menu, changing settings, starting or stopping
tracking, confirming actions, and locking or unlocking the interface.

**Pinned Chart** keeps a chosen measurement chart on Home, including while
locked. It starts as PM2.5; None disables it. Unlocked Up/Down browsing shows
each available metric with its value, units, Min/Max, and history without
changing the pinned choice. It is the first setting in Display & Touch and is
also configurable through BLE and the Local Server.

Below a five-minute measurement interval, enclosure heating makes temperature
and humidity unsuitable for ambient display, so their cells and charts are
hidden. They remain in stored measurements and cloud, BLE, and local-server
payloads. A pinned temperature or humidity chart resumes when the interval
returns to five minutes or longer. Below five minutes, the empty chart area
shows “Pin a chart here” for None or “Not available” for a hidden thermal chart.

### Shake-to-Refresh

On V1, while Go is awake, shake it side to side using a natural forearm swing, roughly
three left/right pairs in about one second. An accepted shake gives a short
beep when the buzzer is enabled and requests fresh readings. If a regular
measurement is already requested, its result satisfies the refresh.

The display shows persistent `Waiting...`, `Preparing...`, or `Measuring...`
progress until the result arrives. Progress remains visible when opening menus,
and ordinary snackbar messages cannot replace it. Further shakes while refresh
is pending do not queue more measurements or beep again.

Extra shake readings update current values without adding chart-history samples,
measurement-log records, or route points, changing the regular reading schedule,
or triggering an extra cloud upload. A regular reading shared with a shake
keeps its usual chart and logging behavior. PM warmup can delay the result.
Shake-to-wake from deep sleep is
not implemented. V2 has no shake feature; its accelerometer is used only by
the Accelerometer Test.

## Lock and Power Button Behavior

The device has a lock state so accidental touches do not change settings while
it is being carried.

- A short press on the power button locks or unlocks the interface, except
  during startup and setup screens.
- Touch navigation is ignored while locked.
- A long press powers the device off on battery or enters charging-only
  operation with USB attached.
- If the user keeps holding the power button after shutdown on battery, the
  hardware can restart the device.
- Auto-lock can be configured or disabled.

## Phone App and BLE Features

Go starts unlocked, so the phone app can connect while the sensors warm up.
The app can connect whenever Go is unlocked or tracking. After automatic lock,
Go allows one minute for a connection. An existing connection remains active
when Go locks.

Main BLE features:

- Device discovery as `AirGradient Go` with a short serial suffix.
- Secure pairing using a six-digit passkey shown on the e-paper display.
- Bonding, so future connections do not need the passkey again.
- Live sensor readings, with on-demand refresh while tracking is stopped.
- GPS data while tracking or when GPS is enabled.
- Battery, charging, tracking, GPS, and storage status.
- Reading and changing device settings.
- Starting, pausing, resuming, and stopping tracking.
- Clearing data.
- Factory reset.
- CO2 calibration command.
- GPS aiding from the phone to help GPS start faster.
- Downloading stored routes and measurement logs.
- Wi-Fi scanning and network setup through the connected app.
- BLE firmware update.

Only one phone can be connected at a time. When Go is locked and not tracking,
it disconnects an idle phone connection after 60 seconds. Downloads and other
ongoing operations keep the connection open. Unlock Go to connect again.

## Wi-Fi, Local Server, and Cloud Features

Wi-Fi is a saved On/Off preference. Unlocking Go can retain its Wi-Fi connection
while the app uses Bluetooth. Tracking stops Wi-Fi; the saved preference is
retained for when tracking ends.

Wi-Fi and cloud features include:

- Connecting with saved Wi-Fi credentials.
- Wi-Fi setup through BLE or a captive portal flow.
- Dedicated factory Wi-Fi in manufacturing mode.
- Saved network reconnect behavior after temporary outages.
- Optional cloud posting of latest readings.
- Static IP support when configured during provisioning.
- Wi-Fi firmware update checks while cloud connection is
  enabled.
- Local discovery through `_airgradient._tcp` mDNS, with a hostname based on the
  device serial number.
- A versioned local HTTP API for corrected live measurements, system identity,
  and selected active configuration.

Normal setup uses saved networks or asks for credentials; it does not fall back
to factory Wi-Fi automatically.

Turning Wi-Fi from Off to On tries saved credentials. If none exist or that
attempt fails, Go opens setup while preserving an existing Bluetooth connection.
With Wi-Fi already on, app scan and credential requests work without opening
setup; successful setup keeps both connections. A failed saved-network attempt
at normal boot instead allows power saving and later retries.

### Local Network Integration

**Settings → Wi-Fi → Home Assistant** enables or disables the local API
and discovery. It defaults to Off and remains selectable while Wi-Fi is off. Disabling
it permits Wi-Fi power saving while keeping cloud connectivity available.
Cloud and local access pause while Bluetooth owns connectivity, even if Wi-Fi
remains connected. The preference survives restarts.

When enabled and connected, LAN clients can query the local API by address
once its routes are ready. After mDNS activation also succeeds,
clients can discover the Go as `airgradient_<serial>.local`. The API exposes the
latest corrected common air measurements, battery percentage, battery and
charging-input voltages, identity, and uptime. GPS position and route history
are not part of this local v1 surface.

Local clients can change this selected configuration:

- PM display standard: mass concentration or US AQI.
- Temperature unit: Celsius or Fahrenheit.
- Altitude unit: meters or feet for the device display.
- Pinned Home chart.
- Separate intervals in whole seconds: Idle from 300 through 3600; Tracking
  from 1 through 3600.
- GPS mode, LED indicator and brightness, touch LED intensity on V1, and buzzer.
- Cloud connection enabled or disabled.
- Configuration source: cloud, local, or both.
- PM2.5, temperature, and humidity measurement corrections.
- CO2 automatic background calibration period (1 to 200 days), or disabled.
- TVOC and NOx learning-time offsets.

Remote setting changes can take a moment to appear. Local integrations can also
request CO2 calibration, an LED diagnostic, or the live GPS Test screen.
Accepting a request does not confirm that a diagnostic ran or that calibration
succeeded.

The local API uses plain HTTP without API authentication or TLS. It is designed
for a trusted private LAN and should not be exposed directly to an untrusted or
public network.

### Cloud and Configuration Controls

Two settings control different concerns:

| Setting | Effect |
|---|---|
| Cloud connection | Enables cloud uploads, remote settings fetches, and automatic Wi-Fi update checks. Turning it off leaves enabled local access available; work already in progress can finish. |
| Configuration source | Selects cloud, local-network clients, or both for remote settings changes. Phone BLE controls and on-device settings remain available. |

Cloud configuration applies supported display, Tracking-interval, GPS, LED,
buzzer, sensor-learning, CO2 calibration-period, and measurement-correction
settings. It cannot change the
cloud-connection or configuration-source controls themselves. When the source
is `local`, the device does not issue cloud config Fetch requests, although
cloud measurement upload can continue. When the source is `cloud`, normal local
setting changes are blocked. A local client can still change the source itself
to local or both, allowing local control to be restored.

## Power Saving Between Measurements

When Go is locked, not tracking, has no connected Bluetooth client or pending
connection window, and Wi-Fi is off or unavailable, it can sleep between
measurements. Setup, updates and diagnostics also keep it awake. Short intervals
may leave too little time to sleep.

Eligible measurement wakes update the display and briefly broadcast readings
that nearby scanners can receive without pairing. Pressing Power wakes Go for
interaction and Bluetooth access. GPS saves power while Go sleeps between
measurements.

## Battery and Charging Features

AirGradient Go is battery-powered and includes battery management features for
portable use.

User-visible battery features:

- Battery percentage display.
- Charging status display.
- Charging while powered off, with Charging and Battery Full screens. Hold
  the power button to turn on, or unplug to power off.
- USB plugged-in indication.
- A low-battery shutdown screen when sustained low cell voltage triggers
  protective shutdown.
- Battery-temperature protection, including charge inhibition, invalid-NTC
  handling, and distinct hot/cold protective shutdowns.
- Charger-controlled charge completion and recharge; a displayed 100% does not
  itself stop charging.

The firmware also manages sensor power to reduce drain. For example, the PM
sensor's fan can sleep between measurements when the measurement interval is
long enough.

## LEDs and Buzzer Feedback

AirGradient Go supports visual feedback through LEDs. On supported board
variants, it also supports a buzzer.

LED features:

- LED Indicator selects AQI (from PM2.5) or CO2; default AQI.
- Independent LED Brightness and touch feedback settings.
- Invalid readings turn the selected indicator off.
- Boot and other short animations.

Buzzer and melody features:

- Buzzer on/off setting.
- Boot sound pattern.
- First-time welcome chime.
- Short acknowledgment beep for an accepted shake refresh.
- Play Melody under Settings > Hardware Test.
- Built-in melody choices such as Chime and Tetris.
- Synchronized buzzer and LED effects for selected melodies.

## First-Time Setup

On a fresh device, the Go shows Getting Started after initialization while
sensors warm up. Holding Menu opens Home immediately; readings show dashes
until the first measurement arrives.
This flow includes a QR code labeled `Scan for guide` that points users to the
Go usage guide. The device can be used without following the guide.

The Getting Started screen is shown until the user completes a first meaningful
engagement, such as:

- holding Menu on `Hold menu to start`, or
- successfully pairing with the phone app.

Factory reset clears this state, so the setup guide can be shown again on a
reset or refurbished unit.

## Configurable Settings

The main menu offers Exit Menu, Start Tracking / Tracking, and Settings.
During a session, Tracking opens Exit, Back, Status, Pause Tracking / Resume
Tracking, and Stop Tracking. Settings contains Operations, Wi-Fi, Display & Touch,
Setup Guide, About Device, Hardware Test, and Clear Data, in that order.

Operations groups Idle Interval, Tracking Interval, GPS mode, auto-lock,
CO2 Calibration, buzzer, and Log Measurement. Settings → Wi-Fi contains the
Wi-Fi and Home Assistant On/Off choices.
Display & Touch starts with Pinned Chart, followed by temperature/altitude units,
PM display, LED Indicator, LED Brightness, and Touch LED (V1 only).

Submenus keep Exit and Back; opening Tracking selects Status to show session
details. Settings and its list submenus select their first content item, while
value choices select the saved value. Back or double-press restores the row that
opened the child page, including Wi-Fi in Settings.

Tracking Status shows session state, recording time excluding pauses, elapsed
time including pauses, point count, last-point age, and GPS time. A second view
shows GPS signal and location details. Values refresh every five seconds while
the page is open. Unavailable values show `--`.

The page is available during Recording or Paused and does not auto-lock; use
Power to lock or leave to restore normal auto-lock.

The Go stores user settings on the device, so they survive power cycles.

Common configurable settings include:

- Idle interval choices of 5m, 15m, and 1h. Tracking also offers 3s, 10s, 30s,
  and 60s.
  Other valid values supplied through the app or local API appear as custom
  intervals. Defaults are five minutes for Idle and ten seconds for Tracking.
- Temperature unit: Celsius or Fahrenheit.
- Altitude unit: meters or feet.
- PM display: micrograms per cubic meter or US AQI.
- GPS mode: Always Off or On When Tracking (default).
- Wi-Fi On/Off and Home Assistant On/Off.
- Auto-lock timeout.
- LED Indicator (AQI or CO2) and LED Brightness.
- Touch LED brightness (V1 only).
- Buzzer enabled or disabled.
- Static IP and cloud connection preference.

Action-style settings are also available from the device or app, including CO2
calibration, clearing stored data, and factory reset.

## Firmware Updates

Updates can be sent through an authenticated Bluetooth connection or checked
over Wi-Fi while cloud connectivity is enabled. Sleep-cycle broadcasts do not
accept an update; unlock Go and connect the app for a Bluetooth update.
Stop tracking before updating firmware, including when tracking is paused.

During a firmware update, normal sensing and data transfer are paused so the
update can complete safely. During a committed Wi-Fi update, an
already-active local endpoint remains read-only while STA stays connected.
Measures and config GET requests return their last cached snapshots, while
config writes and actions are rejected until a non-rebooting update attempt
finishes. An endpoint that was already disabled remains disabled.

## Data Storage and Export

The Go keeps:

- Temporary chart history for recent readings shown on the device.
- Persistent route history for tracking sessions.
- Persistent [measurement logs](#measurement-logging) when Log Measurement is enabled.

Saved routes and measurement logs survive deep sleep and power cycles. Abrupt
power loss can lose recent records that have not yet been saved.
Users can export either through Bluetooth or clear stored data from the device menu
or app. Clear Data ends tracking and downloads, then clears charts, routes, and
measurement logs. It leaves Log Measurement enabled if it was already on.

## Product Notes for Team Members

- The firmware supports Go V1 and V2, selected by the eFuse board ID.
- V2 has four back LEDs and no touch LEDs. It hides the Touch LED setting and
  skips that Peripheral Test step and result. BLE and local-server touch LED
  writes are rejected; cloud updates ignore the field.
- V2 keeps the Accelerometer Test but has no shake-to-refresh.
- CO2 sensor hardware can vary by build; the product behavior is still presented
  to users as CO2 measurement.
- Temperature and humidity may come from a dedicated sensor or from another
  sensor fallback depending on hardware availability.
- Missing readings should be described as unavailable, warming up, or not ready,
  not as zero.
- Tracking keeps Bluetooth available and turns Wi-Fi off.
- Without tracking, Go uses Wi-Fi when enabled and available, or saves power
  between measurements when locked and no app is connected.

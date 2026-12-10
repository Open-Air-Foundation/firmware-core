# BLE Service

BLE peripheral service for AirGradient Go. Exposes sensor measurements,
device status, configuration, routes, and measurement logs to a connected phone app
over a custom data GATT service. Availability follows
[connectivity ownership](orchestrator.md#connectivity-ownership).
Called synchronously by the orchestrator for data output; NimBLE callbacks run
in the NimBLE task and post lightweight events to the orchestrator queue.
Sleep-cycle broadcasts bypass `BleService`; see
[Sleep-Cycle Broadcast Lifecycle](#sleep-cycle-broadcast-lifecycle).

The [BLE Client Reference](../go_ble_client.md) owns UUIDs, wire payloads,
commands, error values, and client procedures. This document owns firmware
lifecycle, task boundaries, and integration with the orchestrator.

## Files

| File | Purpose |
|---|---|
| [`products/go/main/go_ble.h`](../main/go_ble.h) | `BleService` class declaration |
| [`products/go/main/go_ble.cpp`](../main/go_ble.cpp) | GATT setup, CBOR encoding, NimBLE callbacks, binary history streaming |
| [`products/go/main/go_ble_protocol.h`](../main/go_ble_protocol.h) | BLE CBOR protocol string constants (`BLE_KEY_*`, `BLE_VAL_*`) shared across BLE and orchestrator |
| [`products/go/main/go_ble_advertisement.h`](../main/go_ble_advertisement.h), `.cpp` | Sleep-cycle 9-byte measurement encoder and wire constants |
| [`products/go/main/go_app.cpp`](../main/go_app.cpp) | Sleep-cycle broadcast lifecycle around display refresh |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `NimbleBleServer` | `airgradient-ble` (`drivers/nimble_ble_server.h`) | Concrete NimBLE-backed BLE server; constructed lazily by `GoBoard::ble_server()` and borrowed by `BleService` (and by `WifiService` for the standalone provisioning transport) |
| `AgBleServer`, `AgBleGattService`, `AgBleCharacteristic` | `airgradient-ble` (`hal/ble_server.h`) | Abstract BLE HAL interfaces |
| `AgBleProperty`, `AgBleIoCapability`, `AgBleAuth` | `airgradient-ble` (`hal/ble_types.h`) | Property flags, security enums, callback typedefs |
| `espressif/cbor` | ESP-IDF managed dependency (`^0.6.0~1`) | TinyCBOR `CborEncoder` for all CBOR payloads |
| `MeasuresAGo` | `airgradient-common` (`measures_types.h`) | Sensor measurement data + field-level `is_*_valid()` methods |
| `GpsData` | product ([`gps/gps_types.h`](../main/gps/gps_types.h)) | GPS position/fix data + `is_fix_valid()`, `is_latitude_valid()`, etc. |
| `PowerSnapshot` | product (`go_power.h`) | Battery voltage, percentage, charging state |
| `GoSettings` | product (`go_settings.h`) | Device configuration struct |
| `StorageService` | product (`go_storage.h`) | Route data read for history export, flash usage reporting, and command side effects |
| `RTOS`, `RtosMutex` | `airgradient-common` (`rtos.h`) | `delay_ms()`, `queue_send()`, mutex for pending write buffers |

## Public API

### GATT Responsibilities

| Characteristic | Operations | Firmware Responsibility | Client Contract |
|---|---|---|---|
| Measures | Read, Notify | Publish raw, field-validated sensor/GPS data | [Measures](../go_ble_client.md#5-measures-characteristic) |
| Status | Read, Notify | Keep a full snapshot and publish selected transition deltas | [Status](../go_ble_client.md#6-status-characteristic) |
| Config | Read, Write, Notify | Preserve the readable settings snapshot while dispatching settings and commands | [Config](../go_ble_client.md#7-config-characteristic) |
| History | Write, Notify | Export raw route records with selective retransmission | [History](../go_ble_client.md#8-history-characteristic) |

The [GATT reference](../go_ble_client.md#3-gatt-service-overview) owns UUIDs and
access requirements. DIS, provisioning, and OTA are additional services registered
on the same borrowed server; firmware version comes from DIS, not Status.

### Lifecycle

| Method | Description |
|---|---|
| `BleService(event_queue, storage, ble_server)` | Constructor. `event_queue` is `RtosQueueHandle`, `storage` is `StorageService&`, `ble_server` is the borrowed `AgBleServer&` shared with the standalone provisioning transport. Data BLE owns the server while provisioning is attached; standalone setup owns its own server lifecycle through `WifiService` and `ProvisioningManager`. |
| `init(serial)` | Convenience wrapper: `init_stack_and_register(serial)` then `start_advertising()`. Returns `false` on failure. |
| `init_stack_and_register(serial)` | Phase 1: init NimBLE, configure security (`DISPLAY_ONLY` + `BOND \| MITM`, always required), register Device Information, the AGo data service + characteristics, and connection callbacks, store the advertised name. Does **not** advertise, so extra GATT services can be slotted in before `start_advertising()`. |
| `start_advertising()` | Phase 3: set the advertised name + service UUID and begin advertising. Latches `_initialized = true` on success. |
| `set_connectable(enabled)` | Enable or suppress advertising and reconnect advertising during ownership handoff without destroying the server. |
| `deinit()` | Stop advertising, disconnect, tear down. Resets all char pointers to `nullptr`, `_connected` to false, `_export_active` to false, `_initialized` to false. Safe to call when not initialized. |
| `set_disconnect_observer(cb)` | Register an optional, nullable disconnect observer. Invoked **first** inside `on_disconnect()` on the NimBLE host task, before the existing handling (advertising restart / `BleDisconnected` post). The orchestrator uses it to forward the disconnect to `OtaService` so an in-flight BLE OTA transfer aborts synchronously. `BleService` keeps sole ownership of the server's single disconnect slot — the observer is a fan-out, not an override. |

The orchestrator drives two-phase initialization. `BleService` registers Device
Information through the shared `ble_device_information` helper; `WifiService`
then attaches the provisioning service before advertising. Attached provisioning
does not register another DIS. See
[attached provisioning](wifi_service.md#attached-ble-provisioning).

The same two-phase window co-registers the **OTA GATT service**: the orchestrator
calls `OtaService::setup_ble()` between `wifi.attach_ble_provisioning()` and
`start_advertising()`. On success it installs a disconnect observer via
`set_disconnect_observer()` so a central disconnect aborts an in-flight transfer
synchronously, and clears the observer before `deinit()`. A
failed `setup_ble()` is non-fatal (advertise without OTA). See
[`ota_service.md`](ota_service.md) and
[`orchestrator.md` → OTA](orchestrator.md#firmware-update-ota).

### Data Output

| Output | Caller Contract |
|---|---|
| Measures | `notify_measures()` updates the readable raw snapshot and attempts notification while connected. Missing characteristics make it a no-op. |
| Status | `update_status()` owns the full Read value. Tracking and charging helpers refresh that value before sending a delta; disconnect notices leave it unchanged. |
| Config | `update_config()` owns the active settings Read value. `notify_config()` refreshes it before sending changed fields. Snapshot and notification size budgets differ. |
| Command feedback | Progress and result notifications do not replace stored Config. They report application progress separately from GATT write acknowledgement. |

The [client reference](../go_ble_client.md) owns field names and payload shapes.
See [snapshot ownership](#snapshot-and-notification-ownership) for publication
ordering and [`go_ble.h`](../main/go_ble.h) for full signatures.

### Pending Write Retrieval

| Method | Thread Safety | Description |
|---|---|---|
| `take_pending_config_write(buf, buf_size)` | Locks `_config_write_mutex` | Copies raw CBOR, clears pending flag, returns byte count (0 if none pending). |
| `take_pending_history_write(buf, buf_size)` | Locks `_history_write_mutex` | Same pattern for history writes. |

### History Download and Management

| Method | Description |
|---|---|
| `handle_history_list()` | Reads sessions from storage, sends paginated CBOR session list notifications (3 per page). Includes a name when `read_route_name()` returns nonempty text. |
| `handle_history_set_name(session_id, name)` | Saves or clears the route name through `StorageService::set_route_name()` and acknowledges a successful save. |
| `handle_history_start(session_id)` | Verifies the route file exists, sends `"started"`, streams all points as binary, then sends `"done"`. Existing empty sessions complete with zero points. Aborts with `"error"` on flash failure. |
| `handle_history_fill(point_indices, count)` | Sends binary notifications for requested points, then `"done"`. |
| `handle_history_end()` | Releases the active export and measurement-file protection, then sends `"ended"` when authenticated. |
| `handle_history_delete(session_id)` | Verifies the route file exists, ends export if active for this session, deletes the route file, and sends `"deleted"` or `"error"`. Empty sessions are valid. Caller must check active tracking conflict first. |
| `notify_history_error(err)` | Sends a history error notification. Used by orchestrator for errors detected before delegation (e.g., `"session_active"`). |

All History responses can wait for BLE transmit capacity, including control
responses from List, End, and Delete.

History export encodes raw route and measurement records directly, leaving
correction policy to the BLE client. Stored files are never rewritten for export
and records do not carry a correction-version identifier. Measurement handlers
and their snapshot lifecycle are described under [History Export](#history-export).

### Connection State

`is_connected()` is an atomic GAP-link observation, not proof of authentication,
subscription, or delivery. `is_authenticated()` reads the stack's live security
state and requires an active link; the UI uses it for the connected icon.
`is_initialized()` latches only after advertising starts successfully. The
borrowed server exists before that point, so pointer presence is not readiness.
`is_connectable()` additionally requires connectable advertising to be allowed;
it becomes false during return handoff even while the stack remains initialized.
The UI shows BLE while connectable or already connected, and uses authentication
to choose the connected glyph.

## Behavior

### Registration and Teardown

```mermaid
sequenceDiagram
    participant Orch as Orchestrator
    participant BLE as BleService
    participant Provisioner as WifiService
    participant OTA as OtaService
    Orch->>BLE: Initialize stack and register data service and DIS
    Orch->>Provisioner: Attach provisioning
    Orch->>OTA: Register OTA service
    Orch->>BLE: Start advertising
    Note over Orch,BLE: Connectivity ownership releases BLE
    Orch->>BLE: Clear OTA disconnect observer
    Orch->>OTA: Tear down BLE OTA
    Orch->>Provisioner: Detach provisioning callbacks
    Orch->>BLE: Deinitialize the shared server
```

The orchestrator owns the three-second handoff debounce and the 60-second
post-auto-lock connection window. `set_connectable(false)` suppresses advertising
during return handoff. Before teardown, the orchestrator allows 200 ms for the
Config result on explicit `release_ble` or the Status disconnect notice on
[idle connection release](orchestrator.md#idle-ble-release). Shutdown uses
its post-paint dwell for its disconnect notice. Delivery is best-effort.

### Advertising

The public [advertising contract](../go_ble_client.md#advertised-name) is shared
by data BLE and standalone provisioning.

Implementation detail: the name is built by the shared
`compute_ble_adv_name(serial, ...)` helper (declared in `go_ble.h`), which
slices the last four characters of the full 12-char lowercase hex serial. The
caller builds the serial via `build_serial_number()` from `airgradient-common`.
If the serial is null or shorter than four characters, the suffix falls back
to `"0000"` so the name format stays stable.

The same helper is used by `WifiService` so that standalone
provisioning advertises the identical `AirGradient Go <last4>` name rather than
the component default `"AirGradient"`. (Attached provisioning
borrows the server `BleService` already advertises, so it inherits this name.)

The 128-bit service UUID is placed in the advertising payload. The complete
local name goes in the scan response (the UUID plus AD flags consume 21 of the
31-byte advertising payload, leaving insufficient room for the full name).
The 19-character name fits comfortably in the 29-byte scan response budget.

Advertising is single-connection: connect stops advertising, and disconnect
restarts it only while `_connectable` allows new connections.

Data BLE uses a fixed **500 ms** advertising interval, configured via
`AgBleServer::set_advertising_interval()` and retained across reconnects.
Attached provisioning shares this interval; standalone provisioning
uses the stack defaults.

### Sleep-Cycle Broadcast Lifecycle

`GoApp::execute_fast_path()` encodes raw measurements and the latest battery
percentage in the 9-byte v1 payload. It advertises the broadcast service UUID
list and manufacturer data at a **50 ms** interval during synchronous display
refresh, with no additional wait. The display's 10 ms BUSY-poll delays allow
NimBLE to run. BLE stops and deinitializes before the final sleep decision,
which includes BLE setup and teardown time.

Broadcasting is skipped when deep sleep is not expected, promotion is already
required, a button press is latched, or a shutdown request is pending. Setup
failures release BLE and allow display and sleep handling to continue. These
public advertisements require no bond and contain no GPS data. See the
[client guide](../go_ble_client.md#sleep-cycle-measurement-broadcasts) for the payload
format, deduplication guidance, and listener command.

### Authentication

`BleService` configures Display Only IO with bonding and MITM protection.
The custom characteristics require authenticated access. The passkey callback
posts `BlePairingRequest` so the orchestrator can render it; the encryption-change
callback posts `BleAuthComplete` for onboarding. Failed pairing leaves onboarding
incomplete. NVS stores bonds for subsequent reconnects.

`is_connected()` reports a GAP link only. `is_authenticated()` queries the live
stack state so a bonded reconnect does not depend on a cached event. See the
[client pairing procedure](../go_ble_client.md#2-pairing-and-security).

### Snapshot and Notification Ownership

The orchestrator publishes raw sensor and GPS data through `notify_measures()`.
The stored characteristic remains readable even without a subscriber. Status
and Config each have a full Read snapshot and separate notification deltas;
command results and disconnect notices must not overwrite those snapshots.
Use the [Status contract](../go_ble_client.md#6-status-characteristic) and
[Config contract](../go_ble_client.md#7-config-characteristic) for client behavior.

Charging transitions detected by either orchestrator BMS poll refresh the
display and publish a Status delta; see
[BMS polling](orchestrator.md#timer-management) for transition handling.
The four slow Read-only fields (`gps_fix`, `gps_sat`, `flash_kb`,
`used_kb`) are never pushed — clients poll them via Read at a ~30 s cadence
(aligned with the full BMS poll) while a relevant screen is visible.

The legacy tracking boolean derives from `TrackingState` and is true for
Recording and Paused. Route-write eligibility is the orchestrator's separate
`is_recording()` decision; BLE Status does not prove that the last append was
durable. See [Tracking Lifecycle](orchestrator.md#tracking-lifecycle).

The orchestrator sets the cached stop reason before publishing tracking status.
The same `stop` value appears in full Reads and tracking deltas. It resets on
successful Start, survives BLE reconnects, and is not persisted across reboots.
The orchestrator samples `TrackingSession::remaining_minutes()` on each Status
refresh. Tracking and charging helpers both update the readable snapshot.
Only the tracking delta includes the countdown. A duration edit from the menu
or BLE publishes that delta immediately. For a BLE edit, the orchestrator
then sends the Config command result. See the
[duration contract](../go_ble_client.md#tracking-duration).

`notify_config(prev, cur)` refreshes the full Read snapshot before publishing a
changed-fields delta, so a client reacting with a Read sees the new settings.
A no-op or a change invisible to BLE produces no delta. The stored snapshot and
notifications have separate size budgets because notifications must fit a single
ATT payload; Config Read can use Read-Long.

After taking any Config write, the orchestrator restores the stored value from
active settings, including rejected writes and commands. Otherwise a GATT write
would leave its request bytes as the subsequent Read value. Successful settings
activation refreshes the snapshot again. UI and other settings writers use the
same publication boundary; see [Configuration Updates](measurement_corrections.md#configuration-updates-and-persistence).

### Encoding and Validation

TinyCBOR encodes into caller-provided buffers. Measures uses field-specific
validators to omit invalid fields without changing the raw source data.
GPS fields are considered only for a valid fix; latitude, longitude, and
altitude also pass their own validators. The timestamp is always included.
Status uses a complete snapshot with its documented fallback values rather
than Measures-style omission. See the
[payload conventions](../go_ble_client.md#4-serialization) for numeric types.

[`go_ble_protocol.h`](../main/go_ble_protocol.h) centralizes key names,
operation/command names, and error strings used by the encoders and orchestrator.
Changing a mapping affects the client contract, so update the reference and
encoding/decoding tests together.

Config decoding records requested shared fields separately from changed values.
This lets the orchestrator reject an unsupported hardware field even when a
write would otherwise be a no-op, such as V2 `tled=0`. Rejection order is unknown
keys, invalid values, multiple recognized key occurrences, then unsupported
hardware. The occurrence count includes duplicates and BLE-only settings;
a complete correction group counts as one key. Recognized legacy interval
keys are ignored as documented in the [write contract](../go_ble_client.md#72-write-set-config).

Accepted candidates are persisted before activation. Updating a correction
recomputes the display/LED view without rewriting routes or emitting corrected
Measures. Sensor configuration changes are handed to SensorProducer; GPS aiding
is handed to GpsService. The latter can provisionally seed an unsynchronized
system clock, which affects route timestamps; see
[Set Aiding](../go_ble_client.md#set-aiding-payload) for the contract.

### Callback Handoff and Thread Safety

NimBLE callbacks copy Config and History writes into separate mutex-protected
pending buffers, then post lightweight events. The orchestrator takes and
clears each buffer before decoding. These are single pending slots, not FIFOs:
a later write can overwrite an unconsumed write. A failed event-queue send is
not retried. `has_pending_writes()` lets the orchestrator defer idle release
while a buffer is occupied; it does not consume or retry the write. Clients
must serialize operations rather than treat a GATT write
acknowledgement as application completion.

`_connected` and `_export_active` are atomic. The pending buffers have individual
`RtosMutex` guards. The NimBLE disconnect callback clears export activity and
posts the disconnect event; export cleanup and storage-protection release run
on the orchestrator task, either as the transfer exits or when that event is
handled.

```mermaid
sequenceDiagram
    participant Host as NimBLE Host Task
    participant BLE as BleService
    participant Orch as Orchestrator
    participant Settings as Settings and Services
    Host->>BLE: Config write callback
    BLE->>BLE: Copy into pending slot under mutex
    BLE-->>Orch: Post BleConfigWrite to central queue
    Orch->>BLE: Take pending bytes and decode
    Orch->>BLE: Restore active Config Read snapshot
    alt Invalid or unsupported setting
        Orch->>BLE: Notify command error
    else Accepted setting
        Orch->>Settings: Persist and activate candidate
        Orch->>BLE: Refresh snapshot and notify changed fields
    end
```

The callback's buffer copy runs on the NimBLE host task; retrieval, decoding,
and side effects run on the orchestrator task. Commands and aiding requests have
their own dispatch paths. Persistence failure leaves
active settings unchanged and produces a command error.

The `refresh` command dispatches to the orchestrator's
[BLE refresh flow](orchestrator.md#ble-refresh). Its successful command result
acknowledges acceptance; measurement completion publishes through the existing
Measures notification. The BLE service adds no sensor work or refresh-specific
measurement payload. See the [client contract](../go_ble_client.md#refresh-live-readings).

### CO2 Calibration Completion

`Co2CalibrationDone` is a shared completion event with no origin or request ID.
The orchestrator always updates the snackbar and attempts a BLE `cmd_result`;
the BLE notify is a no-op when no client is connected. Consequently, progress
is emitted only for a BLE-originated request, while a connected client can
observe a completion caused by an HTTP or on-device request.

The orchestrator tracks pending calibration for idle BLE release until
`Co2CalibrationDone`, or until stopping the sensor worker cancels the work.
This tracking does not provide a duplicate-request gate. Every decoded BLE
`co2_cal` emits progress and signals the producer, but the producer uses one
overwrite notification slot. Repeated or overlapping requests can coalesce and
results cannot be correlated to individual writes. Clients send one request at
a time and wait for a `cmd_result` before retrying, but cannot prove that result
belongs to their write.

### History Export

The client reference retains the [complete download and gap-recovery diagrams](../go_ble_client.md#84-download-protocol-flow).
The firmware keeps an export session open after the initial stream so clients
can request missing point indices with `fill`; `done` marks completion of one
send pass, while `end` releases the export session.

History uses the same [route timestamps](storage_service.md#companion-timing-metadata)
for session listing, downloads, and fill requests. Sensor readings in routes and
measurement logs remain raw for client-side measurement corrections. The orchestrator rejects
deletion of its current Recording or Paused session before delegating to BLE.

Session listing allocates a vector of IDs and sends paginated results. Start
and Delete use `route_file_exists()` to distinguish a valid empty session from
a missing file; a zero point count alone cannot make that distinction.
Measurement listing uses a sequence cursor and returns at most one readable
file per request without allocating a full list of IDs.

Measurement Start synchronizes the selected file if it is the open writer,
captures its record count, and protects it against deletion. That count bounds
the initial stream and subsequent fills even if logging later appends records.
End, replacement Start, transfer failure, disconnect cleanup, exported-log
deletion, and Clear Data release protection. There is no idle export timeout.
The dataset selector distinguishes route IDs from measurement sequences.

#### Server-Side Pacing

The server streams notifications in a blocking loop. `notify()` returns
`false` when it cannot send, including transmit-buffer pressure. The server retries with
`RTOS::delay_ms(1)` until space is available. This self-paces to the BLE
link speed.

During a stream, the orchestrator does not process other events. The retry loop
has no elapsed-time limit; persistent notification-send failure while connected
can delay all queue-driven work. Do not assume history export is non-blocking.

Implementation: `send_history_cbor()` and `send_history_binary()` both contain
the retry loop. They check the authenticated link on each retry and abort if
the client disconnects or loses authentication mid-stream.

#### Storage Read Pattern

Both Start handlers use `begin_export()` to send batches of up to four records
(`HISTORY_READ_BATCH`). Routes use `read_route_points()`; measurement logs are
read one record at a time into the outgoing batch. `handle_history_fill()` reads
and sends requested records individually. Route fill skips unreadable indices;
measurement fill rejects indices outside the snapshot and aborts on read failure.

`route_point_to_wire()` converts each native `RoutePoint` into the packed
little-endian representation using `memcpy` for floating-point bit conversion.
Do not send the native struct: its layout differs from
[RoutePointWire](../go_ble_client.md#appendix-routepointwire-binary-format).
`measurement_to_wire()` writes the 64-bit UTC followed by the same sensor/battery
encoding used for routes. Full batches are 227 bytes for routes or 159 bytes for
measurement logs, including the three-byte header; final batches can be smaller.
Batching does not adapt to the negotiated MTU. See the
[client MTU requirements](../go_ble_client.md#required-mtus-by-operation).

#### Download State Machine

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Streaming: start
    Streaming --> Ready: stream completes
    Streaming --> Idle: disconnect or transfer failure
    Ready --> Ready: fill / done
    Ready --> Idle: end or disconnect
    Ready --> Idle: delete exported session
```

- **Idle**: `_export_active = false`. Accepts `list`, `set_name`, `start`, and `delete`.
- **Streaming**: Server is in blocking loop. Transitions to Ready when done.
- **Ready**: `_export_active = true`. Accepts `fill`, `end`, `list`, `set_name`, `start`
  (new start implicitly ends current), and `delete` (ends export if deleting
  the exported session).
- **list** is allowed regardless of export state once the orchestrator can
  dispatch the request; incoming commands do not interrupt the blocking stream.
- **Disconnect**: `on_disconnect()` clears activity atomically; the transfer or
  orchestrator disconnect handler then releases the export and protected file.
- **Delete**: when dispatched, an exported session is ended before deletion.
  The orchestrator first rejects its active Recording or Paused route and
  applies provisioning/contention policy before starting export work.

## Edge Cases / Errors

- Stack, security, characteristic, service, or advertising setup failure returns
  failure with cleanup. Optional OTA setup failure permits ordinary BLE service.
- Null, empty, or oversized callback writes are logged and dropped. The pending
  buffer limit is defined in [`go_ble.h`](../main/go_ble.h).
- Encoding failure skips output. Most encoders use a 256-byte stack buffer;
  Config Read uses a separate 512-byte buffer. Do not size snapshots from the
  notification budget.
- Notifications are best-effort and require subscription. Status Read remains
  authoritative after reconnect; no retry policy makes a transition durable.
- History helpers retry backpressure with a 1 ms delay and check connection
  state on failed sends. Disconnect ends the export and restarts advertising.
- Route lookup, read, and deletion failures produce the documented
  [History errors](../go_ble_client.md#8-history-characteristic).
- History batching assumes the documented payload budget; the declared
  `MIN_USEFUL_MTU` constant does not enforce an MTU gate. Follow the
  [MTU requirements](../go_ble_client.md#12-mtu-considerations);
  do not assume large notifications are fragmented like reads.

## Build Integration

[`main/CMakeLists.txt`](../main/CMakeLists.txt) includes the BLE source and shared
component; [`main/idf_component.yml`](../main/idf_component.yml) declares TinyCBOR.
The normal product build resolves that managed dependency. Initialize repository
submodules using the [root setup](../../../README.md) before building; no separate
`add-dependency` step is needed for this checkout.

[`sdkconfig.defaults`](../sdkconfig.defaults) enables NimBLE peripheral and
broadcaster roles with one connection, NVS bond persistence, and legacy/Secure
Connections pairing support. Security is mandatory in `init_stack_and_register()`;
the product has no development-mode security bypass. The preferred ATT MTU and
NimBLE buffer pools are configured there too; changing them requires checking
the [payload budgets](../go_ble_client.md#payload-sizes-and-transport).

## Verification

[`go_ble.tests.cpp`](../tests/go_ble.tests.cpp) covers CBOR encoding and decoding,
wire conversion, refresh command decoding and result encoding, pending buffers,
snapshot versus notification behavior,
connection lifecycle, and history export/deletion. Tests inject mock BLE HAL
objects and storage stubs; they do not exercise the actual NimBLE radio or SMP.
[`go_ble_advertisement.tests.cpp`](../tests/go_ble_advertisement.tests.cpp) covers
the public broadcast encoder. Use the [host-test workflow](../../../tests/README.md).

The [BLE integration suite](../tests/ble-integration/README.md) describes device
setup and checks for discovery, pairing, GATT, commands, and history. Physical
verification is required for radio delivery, reconnects, MTU negotiation, and
teardown timing; documentation changes alone do not establish those results.

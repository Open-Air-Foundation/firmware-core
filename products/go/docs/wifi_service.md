# Wi-Fi Service

Product service that owns saved-network connections, manufacturing factory
Wi-Fi, provisioning, and the local HTTP/mDNS endpoint. The orchestrator decides
when Wi-Fi connections and network services are allowed; `WifiService` owns
radio lifecycle, deadlines, callback adapters, and endpoint ordering.
See [connectivity ownership](orchestrator.md#connectivity-ownership) for policy.

## Files

| File | Purpose |
|---|---|
| [`go_wifi.h`](../main/go_wifi.h) | `WifiService` class declaration, `Deps` and `Config` structs, public action and state APIs |
| [`go_wifi.cpp`](../main/go_wifi.cpp) | Callback adapters, saved-credential / fallback connect, provisioning lifecycle, deadline tick, event posting |
| [`go_wifi_types.h`](../main/go_wifi_types.h) | `ProvisioningEventPayload` struct shared with `go_events.h` |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `WifiManager` | `airgradient-wifi` (`services/wifi_manager.h`) | STA mode, connect / disconnect, saved-networks store, callbacks |
| `ProvisioningManager` | `airgradient-provisioning` (`services/provisioning_manager.h`) | BLE / Wi-Fi captive portal provisioning transports |
| `AgBleServer` | `airgradient-ble` (`hal/ble_server.h`) | Borrowed BLE server reused by the BLE provisioning transport |
| `HttpServer` | `airgradient-http-server` (`hal/http_server.h`) | Borrowed HTTP server used by the Wi-Fi captive portal transport |
| `LocalServer` | `airgradient-local-server` (`services/local_server.h`) | Borrowed local API route owner installed on the shared HTTP server after Wi-Fi connectivity |
| `WifiStaticIpConfig`, `WifiDisconnectReason`, `WifiStaConfig` | `airgradient-wifi` (`types/wifi_types.h`) | Static IP, disconnect reasons, STA config |
| `ProvisioningTransport`, `ProvisioningEventInfo`, `ProvisioningConfig` | `airgradient-provisioning` (`types/provisioning_types.h`) | Transport selector and event payloads |
| `Event`, `EventType` | product (`go_events.h`) | Posts `WifiConnected`, `WifiDisconnected`, `ProvisioningStateChanged`, and `WifiSuspendComplete` to the orchestrator queue |
| `RTOS` | `airgradient-common` (`rtos.h`) | Queue send, time query for deadlines |

## Public API

`WifiService` is constructed once by `GoApp` at boot, borrows four shared
network objects via the `Deps` struct, and stays alive for the lifetime of the
process. Construction installs Wi-Fi callbacks; provisioning is allocated on
demand. Lifecycle actions and deadline queries are orchestrator-task only; the
service delegates suspend work to its persistent worker. The atomic online, IP, RSSI, and disconnect mirrors are safe for cross-task
reads.

### Lifecycle and Actions

| Caller Operation | Contract |
|---|---|
| `shutdown()` | Stop provisioning and the local endpoint, drop STA, turn Wi-Fi off, detach callbacks, and clear deadlines and online latches. Saved credentials remain. |
| `request_suspend(mode)` | Asynchronously clean up after cloud has stopped. `Services` retains STA; `StopWifi` stops the radio; `ReleaseDriver` also deinitializes it. |
| `complete_suspend(success)` | Acknowledge `WifiSuspendComplete` before further endpoint or lifecycle work. Failed cleanup must be retried. |
| `resume_station(static_ip, saved_ssid)` | Reuse a retained station, or initialize Wi-Fi and start a bounded saved-network connection. An optional SSID comes from the timer-wake scan. |
| `clear_credentials()` | Erase saved networks and reset online latches. Does not itself disconnect or cancel deadlines. |
| `connect_with_saved_credentials(static_ip, retain_for_ble)` | Fresh bounded connection; optionally retain BLE ownership of services. Results arrive as events. |
| `schedule_reconnect(static_ip)` | Schedule a delayed retry while preserving online history and the credential source. |
| `try_default_fallback_credentials()` | Single-attempt factory connection without saving credentials; manufacturing only. |
| Provisioning start, switch, stop | Manage explicit setup transports; see [provisioning start](#provisioning-start). |
| Attach, handle, finish, detach BLE provisioning | Register the shared provisioning service and service requests on the existing data connection; see [attached BLE provisioning](#attached-ble-provisioning). |
| `ensure_local_http()`, `ensure_local_mdns()` | Idempotent activation, HTTP before mDNS; each reports success. |
| `stop_local_endpoint()` | Tear down discovery, listener, then routes. |
| `set_power_save_enabled(enabled)` | Apply the retained preference in STA outside provisioning without disconnecting. |
| `next_deadline_ms()`, `tick(now_ms)` | The orchestrator drives service deadlines and retained success-event delivery. |

The cleanup worker is created on the first suspend request and reused across
handoffs. Task notifications select the suspend operation; completion is an
event, not a polled flag. `WifiState` records active, suspending, suspended,
released, and failed-cleanup states, including service-only suspension.
Service-only suspension keeps station callbacks and bounded retries running.
Shutdown waits for outstanding worker cleanup before touching its resources.

### Reading Connection State

`is_online()` is the service's last observed connection state. It remains true
during the manager's internal retries until a terminal disconnect is delivered.
`ip()` and `rssi()` retain their last values after disconnect; RSSI is sampled
on got-IP or provisioning success rather than continuously refreshed. Check
online state separately before using those cached values. Lifecycle resets
clear IP to `0` and RSSI to `WIFI_RSSI_INVALID`.

`has_been_online()` distinguishes startup from runtime recovery. It latches on
the first IP and resets on shutdown, credential clearing, or a fresh connection
attempt, while scheduled reconnects preserve it. `is_connecting()` covers only
an armed connection window while offline, including initial and runtime
recovery attempts; it does not describe every internal retry. The provisioning
transport query is meaningful only while provisioning is active.

See [`go_wifi.h`](../main/go_wifi.h) for full signatures and routine state queries.

## Construction

`GoApp` constructs the service with process-lifetime `WifiManager`,
`AgBleServer`, `HttpServer`, and `LocalServer` dependencies. Construction only
installs callbacks; Wi-Fi initialization and provisioning allocation are lazy.
See [`go_app.cpp`](../main/go_app.cpp) for identity and configuration wiring.

`BleService` owns the data BLE server and registers attached provisioning before
advertising. Standalone setup instead gives the provisioning manager ownership
of BLE initialization, security, advertising, and teardown. Only one manager is
needed: `WifiService` coordinates both forms of provisioning.

Provisioning and the local API share one HTTP server. Their routes do not
overlap. Transport switches can retain a listener while replacing its routes;
BLE-only setup does not create a listener.

## Config

`WifiService::Config` carries everything that can vary per product.
Defaults are listed where they exist; the rest come from `GoApp`.

| Field | Default | Notes |
|---|---|---|
| `ap_ssid` | — (required) | Captive-portal AP SSID; `GoApp` builds `"airgradient-<MAC>"` from the device serial |
| `ap_password` | `"cleanair"` | Captive-portal AP password; also passed into `UIManager::Config::ap_password` so the Provisioning page's Wi-Fi QR (`WIFI:` descriptor) and instruction line use the same string |
| `ap_channel` | `1` | Captive-portal AP channel |
| `ble_device_name` | `"AirGradient"` | BLE advertised name during provisioning; `GoApp` overrides it to `"AirGradient Go <last4>"` (via `compute_ble_adv_name()`) so standalone setup matches the data BLE name |
| `ble_model_name` | — | DIS Model Number (set by `GoApp` to `"P-1PSG"`) |
| `ble_serial_number` | — | DIS Serial Number string (board MAC) |
| `ble_firmware_version` | — | DIS Firmware Revision string |
| `ble_manufacturer_data` | — | BLE manufacturer data after the company ID prefix |
| `ble_auth_flags` | `AgBleAuth::SC` | Just Works Secure Connections, no BOND, no MITM |
| `initial_connect_window_ms` | `30000` | Saved-credentials connect window |
| `fallback_ssid` | `"airgradient"` | Manufacturing factory AP |
| `fallback_password` | `"cleanair"` | Manufacturing factory AP password |
| `fallback_connect_window_ms` | `15000` | Manufacturing initial connection window before failure display and reboot |
| `reconnect_delay_ms` | `5000` | Delay before a scheduled retry, including before the first successful IP |
| `serial_number` / `firmware_version` / `model` | — | Local mDNS TXT identity; strings are borrowed for the service lifetime |
| `hostname` | — | Local mDNS hostname and provisioning hostname |
| `http_port` | `80` | Shared provisioning and local API listener port |

Standalone BLE setup uses `NO_INPUT_NO_OUTPUT` and `AgBleAuth::SC` (Just Works
Secure Connections, no bonding or MITM). Attached provisioning inherits the data
server's `DISPLAY_ONLY` and bonded MITM security. Attaching the service does not
replace security configuration or an existing bond.

## Behavior

### Connection Lifecycle

Connection state and service ownership are separate. A connected station can
remain online while BLE owns interaction and cloud/local HTTP/mDNS are stopped.
Tracking requires radio shutdown and driver release. Wi-Fi off or exhausted
connection attempts require radio shutdown; sleep eligibility is product policy.

Fresh saved-network attempts have a 30-second connection window. After an online
session drops, reconnect cycles share a bounded recovery window. Exhaustion
allows the orchestrator to enter power-saving fallback without changing the
saved Wi-Fi preference. See [disconnect policy](orchestrator.md#disconnect-policy).

The factory connection and provisioning flows have distinct error handling,
described below.

### Saved-Credentials Connect

`connect_with_saved_credentials()` calls `WifiManager::connect()` with an
empty SSID. The manager interprets that as auto-connect from its saved
networks. One saved network is connected directly; multiple saved networks
are scanned, ranked by RSSI, and tried with single-attempt failover. Go sets
`max_retry_count=0` so link failure reaches product policy promptly. A scan-selected
SSID passed to `resume_station()` uses `connect_saved_network()` without another
scan. The manager returns `WifiStatus::NotFound` when no
networks are saved. `NotFound` is converted to a synthetic
`WifiDisconnected{no_ap_found}` event so the orchestrator's normal disconnect
routing applies. Other non-OK statuses post a synthetic
`WifiDisconnected{unknown}`.

The initial-connect deadline is armed before calling the manager, including
when connection is rejected immediately. It is mutated only on the orchestrator
task. The IP callback sets `_clear_deadline_pending`, which `tick()` consumes to
clear the window without a cross-task deadline write.

### Manufacturing Factory Wi-Fi

`try_default_fallback_credentials()` connects with an explicit SSID, which
the manager always treats as a transient connect — the saved-networks store
is never written. (The HAL forces `WIFI_STORAGE_RAM` once at init, so
ESP-IDF never persists STA credentials either.) The attempt is single-shot
(`max_retry_count = 0`). The orchestrator selects this path only in
manufacturing, even if saved networks exist. The deadline is armed before
calling `connect()`, so immediate driver errors cannot leave the startup
screen stuck. Early disconnects wait for the same deadline; they do not retry
or start provisioning. If no IP is obtained within 15 seconds, the orchestrator
stops Wi-Fi, paints `Wi-Fi connection failed`, flushes the display, holds the
message for one second, and reboots to onboarding. Manufacturing entry must be
triggered again by the operator.

Normal Wi-Fi entry uses saved networks or opens setup when the store is empty.
Factory credentials are never selected automatically.

### Runtime Reconnect

`schedule_reconnect()` delays each retry by `reconnect_delay_ms` (5 seconds),
including retries before the first successful IP. It preserves
`has_been_online()` and the saved-network or manufacturing credential source.
An already-armed connection deadline is retained, so initial failures spend the
original 30-second window rather than starting a new window for each retry.
After an online session drops, the first scheduled retry arms a fresh recovery
window; subsequent retries share it. Successful IP clears the window. Expiry
posts `WifiConnectionTimeout` so the orchestrator can enter power-saving
fallback. Manufacturing retries retain their factory-specific behavior.

Go disables manager-level retries (`max_retry_count=0`) and schedules product
retries itself. A link loss is delivered immediately rather than keeping the
online mirror latched through an internal retry sequence. Each saved-network
retry can select across the saved list; retries do not extend the shared window.

Service-only suspension retains these callbacks and deadlines. Full radio
suspension cancels them. Ordinary connection events are best-effort central-queue
sends; provisioning success has explicit retained delivery.

While Wi-Fi services own connectivity, local routes can remain installed across
an outage. `StaIpAuto` stops discovery on link loss and restarts it at got-IP;
endpoint activation is idempotent.

### Local HTTP and mDNS

Manufacturing suppresses local HTTP and mDNS regardless of the saved Local Server
preference, including on reconnect. It uses `MaxModem` Wi-Fi power saving while
cloud communication remains available. Local endpoint behavior follows below.

Local endpoint activation follows a strict order:

```text
LocalServer.begin routes -> HttpServer.start listener -> set/start local mDNS
```

`LocalServer::begin()` is transactional. A partial route-registration failure
unregisters the routes from that attempt and suppresses listener startup. If
listener startup fails after all routes register, `LocalServer::end()` rolls
them back. An mDNS failure is independent: HTTP stays active and admitted while
the orchestrator retries discovery every 5 s.

The local profile advertises `_airgradient._tcp` on `http_port` with hostname
`airgradient_<serial>` and TXT keys `vendor=AirGradient`, `model`, `serialno`,
`fw_ver`, and `api=1`. The profile uses `WifiMdnsLifecycle::StaIpAuto`, while
`ensure_local_mdns()` explicitly starts it for the current got-IP transition.

Before either saved-network or factory-fallback STA connection, including
runtime retries, `WifiService` applies the power policy derived by the
orchestrator from Local Server:

| Local Server | Shared Mode | ESP-IDF Mode |
|---|---|---|
| Enabled | `WifiPowerSave::None` | `WIFI_PS_NONE` |
| Disabled (default) | `WifiPowerSave::MaxModem` | `WIFI_PS_MAX_MODEM` |

Changes apply live while Wi-Fi is active without disconnecting or disabling cloud
connectivity. Provisioning uses `None`, then successful handoff restores the
derived policy. Driver failures are logged without aborting connectivity; the
next connection attempt reapplies the policy. The listen interval remains at
the driver default.

`start_provisioning()` first tears the local endpoint down so provisioning owns
its transport routes exclusively. Transport switches call provisioning stop
with `stop_http_server=false`, preserving the listener when one is already bound
while route ownership changes. After setup, endpoint activation waits for Wi-Fi service ownership. With Home
Assistant disabled, the local API listener remains stopped.

Full teardown uses the reverse ownership order: clear the mDNS profile (which
stops mDNS), stop the listener, unregister local routes, then disconnect and
turn Wi-Fi off. This also stops a listener retained by an interrupted
provisioning handoff.

### Provisioning Start

After clearing retained provisioning success and tearing down the local
endpoint, `start_provisioning()` calls `WifiManager::disconnect()`
unconditionally so any in-flight STA connect releases the Wi-Fi callback slots
cleanly. The call is idempotent — a `Disconnected` manager state
returns `Ok` without side effects, and an in-flight `Connecting` state
has its retry timer cancelled and its driver-echo disconnect swallowed
through `WifiManager`'s `_disconnect_requested` latch. The
`requested_by_user` event the manager emits on this path is ignored by
`WifiService::_on_disconnected()`.

`start_provisioning()` also zeros the initial-connect deadline before
handing the Wi-Fi callbacks to `ProvisioningManager::start()`. Without
this, a fast credential-class fail during the preceding STA attempt
could leave a stale armed deadline that fires mid-provisioning and
synthesizes an unwanted `WifiDisconnected{connection_lost}`.

When `_start_provisioning_internal()` succeeds the service marks
`_provisioning_active = true` and remembers the active transport.
The manager and its event callback are created lazily. Stopping an active
session with `stop_provisioning()` deletes the manager; another session recreates
it. Transport switches reuse it. `shutdown()` stops provisioning but retains
the allocated manager for reuse or later destruction.

### Attached BLE Provisioning

`attach_ble_provisioning()` registers the provisioning GATT service on the data
server before advertising. Registration does not enable Wi-Fi or open setup.
Device Information belongs to the data server; provisioning does not duplicate it.

The NimBLE request hook copies a scan or credential request into a protected
pending slot and posts `BleProvisioningRequest`. The orchestrator admits requests
only with Wi-Fi enabled, no tracking session, an authenticated client, and no
conflicting connection, cleanup, history export, release, or OTA operation.
The slot holds only the latest request; clients should wait for each operation
to finish before submitting another. Request events are nonblocking and not
retried, so queue pressure can leave a pending request until another event arrives.
A rejected request sends status `10` on the credentials characteristic. Accepted
requests run on the orchestrator task.

Scans work with a disconnected or connected station. Scan completion is forwarded
to the manager, then `BleProvisioningScanComplete` finishes the operation. A scan
start failure reports status `10` immediately. Credential submission disconnects
the current AP before connecting to the supplied network and arms a 30-second
window. The manager saves credentials after got-IP and reports connection status.

`finish_ble_provisioning()` clears the operation and deadline, resets the manager
to listening, and restores station power saving. The BLE connection and successful
Wi-Fi connection remain up. Another request can be accepted without opening the
on-device setup page. Connectivity metadata (`static_ip`, `disable_cloud`) is
persisted by the orchestrator from the success event.

### Provisioning Completion

Explicit setup paints success before its hold and then returns Home unlocked.
Attached setup preserves the existing BLE connection. Standalone setup stops its
transport; the orchestrator then brings up data BLE for the unlocked screen.
Portal success follows the same return-to-Home flow. Setup cancellation disables
the saved Wi-Fi preference but preserves credentials.

Without an on-device setup session, attached success updates metadata and retains
both connections without changing the current screen. See the
[BLE client guide](../go_ble_client.md) for requests and status codes.

### Transport Switching

`switch_provisioning_transport()` is implemented as back-to-back
`ProvisioningManager::stop(stop_http_server = false)` + `start()` with
the new transport. A `_switching_transport` latch swallows the
intermediate `Stopped` event so the orchestrator does not interpret the
switch-internal teardown as a user abort:

```mermaid
sequenceDiagram
    participant Orch as Orchestrator
    participant Svc as WifiService
    participant Prov as ProvisioningManager

    Orch->>Svc: switch_provisioning_transport
    Svc->>Svc: _switching_transport = true
    Svc->>Prov: stop(stop_http_server=false)
    Prov-->>Svc: Stopped (swallowed)
    Svc->>Prov: start(new transport)
    Prov-->>Svc: Started
    Svc-->>Orch: ProvisioningStateChanged(Started, new transport)
    Svc->>Svc: _switching_transport = false
```

`stop_http_server = false` keeps an already-bound borrowed HTTP listener across
the switch so the product does not pay a bind / unbind cycle. It does not create
a listener for BLE-only provisioning. The new transport's `_transport` value is
set before `start()` so any `Started` event fired during the inner start carries
the destination transport and not the stale source. If `_prov->start()` returns
false the service rolls `_transport` back, clears the latch, marks
`_provisioning_active = false`, and synthesizes a
`Stopped(ProductRequested)` so the orchestrator's existing
setup-cancellation rule disables Wi-Fi if the event is admitted to the central
queue and no connection has succeeded.

### Callback Ownership

Standalone `ProvisioningManager::start()` owns the Wi-Fi result callbacks;
`stop()` clears them, and `WifiService` reinstalls its adapters afterward.

Attached provisioning calls `start_attached(..., own_wifi_callbacks=false)`.
`WifiService` keeps its callbacks and forwards relevant IP, disconnect, and scan
results through the manager's `handle_*` entry points. This preserves normal
station state and retry handling while the provisioning service is registered.
Detaching attached provisioning leaves these callbacks intact.

Fresh connection entry installs callbacks, and full shutdown detaches them.
Detachment does not retract already-queued events or callbacks in flight. The
orchestrator checks current connection eligibility before handling events.

## Events

`WifiService` posts these events to `Orchestrator::dispatch()` for both station
operation and provisioning.

| EventType | Payload | Producer Path |
|---|---|---|
| `WifiConnected` | `uint32_t wifi_ip` (network byte order) | `_on_got_ip()` after a successful STA association outside provisioning |
| `WifiDisconnected` | `uint8_t wifi_disconnect_reason` (`WifiDisconnectReason`) | `_on_disconnected()` for every reason except `requested_by_user`, plus synthetic `no_ap_found` / `unknown` on connect rejection |
| `WifiConnectionTimeout` | None | `tick()` when the bounded connection window expires |
| `WifiSuspendComplete` | `bool wifi_suspend_ok` | Persistent cleanup worker |
| `BleProvisioningRequest` | Pending request held by the service | Attached BLE request hook |
| `BleProvisioningScanComplete` | None | Attached scan result adapter |
| `ProvisioningStateChanged` | `ProvisioningEventPayload prov` | `_on_provisioning_event()` for every `ProvisioningEvent`, minus the swallowed mid-switch `Stopped` |

`ProvisioningEventPayload` (`products/go/main/go_wifi_types.h`)
carries `disable_cloud` and `static_ip` inline so the orchestrator can
persist them without querying live service state after the event.
`static_ip` is zeroed when the user selected DHCP.
`portal_used` records portal use anywhere in the session, including before a
switch back to BLE, as transport history for the session.

`Connected` is the only provisioning event retained on central queue
backpressure because losing it would strand the listener handoff. The callback
stores the complete event and `tick()` retries a non-blocking queue send until
one succeeds. Other provisioning events remain best-effort. A fresh
`start_provisioning()` and `shutdown()` clear any retained `Connected` event so
stale success cannot cross lifecycle boundaries.

## Timer Integration

The orchestrator uses `next_deadline_ms()` to bound its queue wait and calls
`tick(now_ms)`. No separate timer task advances connection policy.

`tick()` retries retained provisioning success delivery, consumes the got-IP
callback's deferred deadline clear, and handles connection-window expiry. An
attached credential timeout disconnects and reports failure to the provisioning
manager. A normal connection timeout posts `WifiConnectionTimeout`; queue pressure
leaves delivery pending. The reconnect timer starts another attempt using the
retained credential source. Both timers are mutated on the orchestrator task.

## Edge Cases / Errors

- No saved networks opens explicit setup on cold boot or explicit Wi-Fi enable.
  Timer and button wakes without credentials fall back when Wi-Fi entry is
  reached. Automatic saved-network failures retry within the armed connection
  window, then enter power-saving fallback on expiry; they do not open setup.
- Setup started by enabling Wi-Fi falls back to the setup page if saved credentials
  fail. App scans and credential changes while Wi-Fi is already enabled do not
  open that page themselves.
- Factory credentials are transient and never saved. Initial failure waits for
  the 15-second window, paints failure, and reboots to onboarding.
- `requested_by_user` disconnects from service teardown are ignored. Wi-Fi
  connection replacement waits for the manager to discard the old disconnect.
- Transport-switch `Stopped` is swallowed. Failed replacement transport posts
  `Stopped(ProductRequested)` so setup can be cancelled.
- Provisioning `Connected` is retained on queue backpressure and retried by
  `tick()`. Fresh setup or shutdown clears the retained copy.
- Failed mDNS or radio cleanup does not grant BLE ownership. Completion reports
  failure and the orchestrator retries cleanup.

Wi-Fi pull OTA uses the owned station and cloud scheduling. See
[cloud OTA scheduling](cloud_service.md#ota-interaction) and
[orchestrator OTA handling](orchestrator.md#firmware-update-ota).

## Verification

`WifiService` is host-testable via friend-class access
(`WifiServiceTestAccess`) and link-time stubs for `WifiManager`,
`ProvisioningManager`, `AgBleServer`, and `HttpServer`. Host tests live
in [`go_wifi.tests.cpp`](../tests/go_wifi.tests.cpp) and cover:

- Saved-credentials connect, including `NotFound` synthesizing a
  disconnect, deadline arming, and the IP callback latching the
  deferred clear.
- Factory-default connect (transient, never saved), single-shot retry budget,
  deadline retention on immediate driver failure, timeout delivery after queue
  pressure, and cancellation after success even if the link drops before tick.
- Standalone provisioning start (cancels in-flight STA, zeros deadlines, installs
  config), stop (reinstalls Wi-Fi callbacks), and switch (swallows the
  intermediate `Stopped`, synthesizes one on start failure).
- Online latches around `ProvisioningEvent::Connected` so
  `has_been_online()` reads true on the subsequent `Stopped`.
- Initial and runtime retries preserve the original connection deadline, including
  expiry taking precedence over a due retry and cancellation after successful IP.
- Runtime reconnect: `schedule_reconnect()` arms the reconnect timer,
  `tick()` retains the explicitly selected saved or factory credentials without
  resetting `has_been_online()`. An empty store never enables factory Wi-Fi in
  normal operation; factory retries ignore saved static IP and never persist
  credentials. Lifecycle boundaries clear the factory selection, and
  `next_deadline_ms()` returns the nearer of the two timers.
- Shutdown path (detaches callbacks, zeroes latches, sets mode `Off`).
- Local endpoint ordering, route/listener failure rollback, independent mDNS
  retries, and listener retention across provisioning and STA reconnects.
- Retention and retry of provisioning success when the central queue is full.

The orchestrator tests in [`go_orchestrator.tests.cpp`](../tests/go_orchestrator.tests.cpp)
drive the higher-level connectivity policy against a stubbed `WifiService`, including
setup entry, retries across disconnect reasons before the first IP, bounded
fallback, and fresh connection windows after button wake or timer promotion.
They also cover BLE ownership and return delays, retained-station handoff,
attached provisioning, manufacturing failure display and post-paint hold before
reboot, and manufacturing reconnection after first IP.

See the [host-test workflow](../../../tests/README.md) for running these tests.
The stubs do not exercise ESP-IDF radio behavior, real AP failover, or BLE/portal
interoperability; those require hardware verification.

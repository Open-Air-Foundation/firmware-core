# Storage Service

Storage management for AirGradient Go: a temporary chart ring buffer in RTC
memory, persistent GPS/sensor route files, and persistent raw measurement logs
on NAND. The orchestrator and timer-wake boot path call it synchronously;
there is no independent storage task.

## Files

| File | Purpose |
|---|---|
| [`products/go/main/go_storage.h`](../main/go_storage.h) | Record types, `CacheField`, and `StorageService` caller contracts |
| [`products/go/main/go_storage.cpp`](../main/go_storage.cpp) | Temporary cache delegation to `PayloadCache`; route and measurement log file I/O |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `PayloadCache` | `airgradient-payload-cache` (service) | Temporary chart ring buffer |
| `RtcPayloadCacheStorage` | `airgradient-payload-cache` (backend) | RTC memory backend wired at construction time in `GoHardwareBoard::storage()` |
| `NandStorage` | `airgradient-nand-storage` (HAL) | NAND flash filesystem mount; provides `mount_path()` for POSIX I/O |
| `GpsData` | product ([`gps/gps_types.h`](../main/gps/gps_types.h)) | GPS position and fix included in each `RoutePoint` |
| `MeasuresAGo` | `airgradient-common` (`measures_types.h`) | Sensor readings in each `RoutePoint` and in the cache |
| `ag_log.h` | `airgradient-common` | Platform-portable logging (no-ops under `TEST_HOST`) |

## Data Tiers

### Temporary (Chart Data)

| Property | Value |
|---|---|
| Backend | `PayloadCache` with `RtcPayloadCacheStorage` |
| Survives deep sleep? | Yes (RTC memory) |
| Survives power-off? | No |
| Semantics | Ring buffer — oldest entry overwritten when full |
| Stored type | `MeasuresAGo` (`CONFIG_PAYLOAD_CACHE_TYPE_AGO`) |
| Capacity | `PAYLOAD_CACHE_MAX_SIZE` (default 16, configurable via Kconfig) |

The cache delegates entirely to `PayloadCache`. `StorageService` adds no
correction logic — `cache_measurement()` calls `push()`,
`backup_cache()`/`restore_cache()` call `backup()`/`restore()`, and
`clear_cache()` calls `clean()`.

### Persistent (Route Data)

| Property | Value |
|---|---|
| Backend | `NandStorage` FATFS via POSIX file I/O |
| Survives deep sleep? | Yes |
| Survives power-off? | Yes |
| File format | Sequential `RoutePoint` structs, no header or framing |
| Directory | `<mount_path>/routes/` |
| Session files | `route_NNNNN.bin` holds the points. [Route Session Metadata](#route-session-metadata) describes the `route_NNNNN.meta` companion. |
| Session ID | Five-digit random integer (10000–99999) shared by both filenames |

### Persistent (Measurement Logs)

| Property | Value |
|---|---|
| Backend | Same NAND FATFS as routes; survives deep sleep and power-off |
| Contents | Raw `MeasuresAGo`, signed 64-bit UTC seconds, and battery percentage; no GPS |
| Directory | `<mount_path>/measures/` |
| File naming | `log_NNNNNNNNNN.bin`, using a nonzero 32-bit sequence |
| File format | Version 1 header followed by native `MeasurementLogRecord` structs |
| File limit | `LOG_RECORD_LIMIT`: 1024 complete records |
| Reclamation threshold | `STORAGE_RESERVE_KB`: 5 KiB; reclaim when whole free KiB are at or below this value |

The application supplies only scheduled Idle measurements when logging is
enabled. See [logging lifecycle](orchestrator.md#measurement-logging) for boot,
tracking, settings, and sleep transitions.

The header carries magic, version, native record size, sequence, and a reserved
word. Reads validate the header; native records are not a portable client
format. BLE converts them to the
[39-byte measurement wire format](../go_ble_client.md#appendix-measurement-record-binary-format).
Unavailable sensor fields remain invalid. Timestamps before 2020-01-01 are
stored as zero (unknown); later clock synchronization does not rewrite them.

## RoutePoint Struct

```cpp
struct RoutePoint {
    time_t      timestamp;            // Whole seconds on the tracking session timeline
    GpsData     gps;                  // Position, altitude, fix type, DOP, satellite count
    MeasuresAGo sensors;              // Primary sensor readings at this point
    float       battery_percentage;   // Battery SOC (0–100 %), -1 = invalid
};
```

Each route file is a flat sequence of `RoutePoint` structs with no header:

```text
[RoutePoint][RoutePoint][RoutePoint]...
```

Fixed struct size allows O(1) seeks within the matching firmware layout. Native
padding, `time_t`, and nested struct layouts are not a portable wire format, and
files have no schema version. External clients should use the
[BLE history format](../go_ble_client.md#appendix-routepointwire-binary-format).

Before writing a point, `append_route_point()` checks `is_fix_valid()`. If the
fix is `NoFix`, it stores `GPS_LATITUDE_INVALID`, `GPS_LONGITUDE_INVALID`, and
`GPS_ALTITUDE_INVALID` instead of any coordinates retained by the GPS driver.
The timestamp, sensor readings, battery, and GPS fix metadata are preserved.
Valid 2D/3D fixes keep their coordinates. Timer wakes update the chart cache and,
when enabled, measurement logs; they do not record route points.

Existing records are unchanged. BLE History continues exporting stored fields
through its existing encoder; newly written no-fix points contain invalid
coordinates on disk.

## CacheField Enum

Used with `read_cached_field()` to identify which measurement field to
extract from the cache history.

| Enumerator | Source Field | Unit |
|---|---|---|
| `Temperature` | `MeasuresAGo::temp_hum_a.temperature` | °C |
| `Humidity` | `MeasuresAGo::temp_hum_a.humidity` | % |
| `PM01` | `MeasuresAGo::pm_a.pm_01` (atmospheric) | µg/m³ |
| `PM25` | `MeasuresAGo::pm_a.pm_25` (atmospheric) | µg/m³ |
| `PM10` | `MeasuresAGo::pm_a.pm_10` (atmospheric) | µg/m³ |
| `CO2` | `MeasuresAGo::co2.co2` (cast to float) | ppm |
| `TvocIndex` | `MeasuresAGo::tvoc_nox.tvoc_index` (cast to float) | index |
| `NoxIndex` | `MeasuresAGo::tvoc_nox.nox_index` (cast to float) | index |

Invalid readings (per each field's own `is_*_valid()` method) are written as
the corresponding `MeasuresInvalid` sentinel so the caller can identify and
skip them during rendering.

Storage always receives raw `MeasuresAGo` values. Measurement correction is not
applied by `StorageService`, so RTC chart samples, measurement logs, and route points
retain the original sensor readings. The orchestrator corrects chart scratch
copies when rendering, while BLE History exports the raw route-point copies and
leaves correction policy to the client. See the
[measurement-correction ownership matrix](measurement_corrections.md#consumer-ownership)
for all raw and corrected consumers.

## Public API

### Initialization

| Method | Description |
|---|---|
| `init()` | Mounts NAND via `NandStorage::init()`. Returns `false` if NAND mount fails; temporary cache still works independently. |

**Important**: Call `restore_cache()` **before** `init()` after a deep sleep
wake if the previous chart data should be recovered.

### Temporary Cache Operations

The borrowed cache and NAND objects must outlive this service. Calls are
synchronous and require caller serialization; the service does not provide a
worker or general-purpose locking around file I/O. See
[`go_storage.h`](../main/go_storage.h) for complete signatures.

| Method | Description |
|---|---|
| `cache_measurement(m)` | Push `MeasuresAGo` into the ring buffer. Overwrites the oldest entry when full. |
| `read_cached_field(field, out, max_count)` | Fill `out[]` with the history of one field across all cached entries, oldest-first. Returns the number of values written. |
| `read_latest_cached_measurement(out)` | Copy the newest raw sample, preserving invalid fields. Returns `false` if empty; does not consume or modify the cache. |
| `cached_count()` | Number of measurements currently in the buffer. |
| `backup_cache()` | Persist the ring buffer to RTC memory. Call before deep sleep. |
| `restore_cache()` | Reload the ring buffer from RTC memory. Call after deep sleep wake. |

**Usage example:**

```cpp
float buf[PAYLOAD_CACHE_MAX_SIZE];
uint16_t n = storage.read_cached_field(CacheField::CO2, buf, PAYLOAD_CACHE_MAX_SIZE);
// buf[0..n-1] holds CO2 history oldest-first.
// Values equal to MeasuresInvalid::CO2 (-1) indicate missing readings.
```

### Persistent Route Operations

The open API is split into two explicit-intent methods so the resume path and
the fresh-start path cannot be confused. Both methods refuse to proceed when
a writer is already active, leaving the existing file untouched.
Route session IDs must be nonzero.

Routes and measurement logs share one writer and sync timestamp. Callers close
the current writer before opening the other type. Each new or resumed file syncs
on its first append. Route cleanup leaves an open measurement log alone, and
measurement-log cleanup leaves an open route alone.

| Method | Description |
|---|---|
| `create_route(session_id)` | Open a brand-new route file. Refuses if the file already exists (no truncating-open) or if `stat()` fails with anything other than `ENOENT`. On success performs an immediate `fflush + fsync` of the empty file so the directory entry is durable on NAND before the orchestrator tells the user / phone the session started. Marked `[[nodiscard]]`. |
| `resume_route(session_id)` | Reopen an existing route file in append mode after Pause. Truncates any torn trailing record (size not aligned to `sizeof(RoutePoint)`) via `ftruncate()` before opening so the next append lands on a clean boundary. Marked `[[nodiscard]]`. |
| `route_file_exists(session_id)` | Cheap `stat()` check used by the orchestrator's session-ID retry loop and BLE history start/delete. It distinguishes an existing empty route from a missing route. Returns `false` when NAND is not mounted. |
| `append_route_point(point)` | Write one `RoutePoint` via `fwrite`. Sync the first post-open append, then sync on an append when the durability interval has elapsed. There is no background flush timer. Returns `false` on `fwrite`, `fflush`, or `fsync` failure. Marked `[[nodiscard]]`. |
| `end_route()` | `fflush` + `fsync` + `fclose`. Returns `false` on sync or close failure; releases the file handle either way. Preserves empty files. Resets storage-local session ID, point count, and the budget anchor. Returns `true` if no route is open. |
| `is_route_active()` | Returns `true` while a route file is open. |
| `current_route_point_count()` | Total points written in the current session (includes points from previous boots when resuming). Returns 0 when no route is active. |
| `clear_routes()` | Deletes all files under `<mount_path>/routes/`. Used by Clear Data and Factory Reset. Returns `true` when all route files are removed. |
| `total_capacity_kb()` | Total FATFS capacity in kilobytes for BLE status reporting. Uses `esp_vfs_fat_info()` on target and `statvfs()` under `TEST_HOST`. |
| `used_kb()` | Used FATFS capacity in kilobytes for BLE status reporting. Uses the same target/host split as `total_capacity_kb()`. |

Capacity reporting and measurement-log reclamation use the same filesystem
space query. A failed query does not authorize deletion.

Stopping tracking before the first append leaves a zero-point route file. The
file remains a valid completed session: session listing includes it, point
count and start time are both zero, and BLE history can download or delete it.
Legacy count callers use `route_file_exists()` to distinguish this state from
a missing session. The checked query below distinguishes them directly.

### On-Demand Session Point Count

`bool try_get_session_point_count(uint32_t session_id, uint32_t &count) const`
returns `true` with the count, including zero for an existing empty session.
It returns `false` when NAND is unmounted or `stat()` fails, leaving the
caller's output unchanged.

- For the matching open writer, it uses the existing `_current_point_count`,
  including complete `fwrite` records still buffered in memory. This count
  advances even when a subsequent `fflush` or `fsync` fails; it is not a
  durability guarantee.
- Otherwise, including a paused/closed session or another session while a
  writer is open, it uses `stat()` size divided by `sizeof(RoutePoint)`.
  Partial trailing bytes are excluded from the count and left untouched.
- The query does not flush, sync, reopen, scan, or write files. It adds no
  retained count and uses the existing route-path naming convention.

The orchestrator uses this query when building the visible
[Tracking Status](ui_manager.md#tracking-status) snapshot. The UI distinguishes
a known zero count from an unavailable count. The legacy
`get_session_point_count()` and its callers keep their file-size-only behavior,
returning zero for both empty and unavailable sessions.

### Route Session Metadata

A session starts when Go creates its binary route file. At that point
`TrackingSession` asks storage to create an empty `route_NNNNN.meta` in the
same directory, even for a session that stops before recording a point. If
metadata initialization fails, recording continues. The session retries on
a later record, clock correction, pause, or stop. Repeating initialization
preserves any fields already saved. Older routes without a companion remain
readable and can acquire one on their first metadata edit.

The companion stores one `key=value` per LF-terminated line. Callers pass
only the fields they own to `update_route_metadata()`. Storage reads the
latest file on each attempt, including retries, and copies all other lines
verbatim. One storage mutex covers the route existence check through
publication. Metadata reads, route creation, deletion, and clearing take
the same mutex.

#### Route Name

`set_route_name()` writes the `name` field for an existing session. Clearing
the name writes an empty value (`name=`). Both operations preserve the timing
fields and route points. A later clock correction preserves the name.

`read_route_name()` returns the stored text in the caller's buffer. A cleared
field returns an empty string. A missing field, an unreadable file, or a value
that cannot fit with its NUL terminator returns false. The BLE service includes
the name only after a successful read of nonempty text. See the
[BLE naming command](../go_ble_client.md#set-a-route-name)
for client input rules.

#### Companion Timing Metadata

Tracking timestamps each point using wall time at session start plus elapsed
retained monotonic time. The first fresh GPS or BLE time sample during
Recording or Paused corrects the starting estimate. Tracking uses the
corrected timeline for subsequent points and saves two decimal fields together.

| Key | Field | Meaning |
|---|---|---|
| `d` | `correction_s` | Signed seconds to add to each provisional timestamp |
| `n` | `prefix_count` | Number of complete points written before Tracking adopted the correction |

An empty file means the session has no saved timing correction. A saved
`d=0` with a valid `n` means the clock sample agreed with the estimate.
Tracking freezes both values when it adopts the sample. The count includes a
complete point even if the subsequent sync failed and survives Pause. If the
write fails, Tracking retries the same pair on a later record, pause, or stop.

History adds `d` to each returned point with a zero-based index below `n`.
The session list uses the same corrected first point as export. If the
companion is missing or unreadable, or the timing pair is invalid, History
returns stored timestamps. The reader requires one signed 64-bit `d` and one
unsigned 32-bit `n`, rejects incomplete lines, and ignores unrelated keys.
A point keeps its stored timestamp if the corrected sum falls outside the
unsigned 32-bit History range. Reading preserves the binary route records.

#### Metadata Replacement and Recovery

FATFS requires the destination of a rename to be absent. Storage writes the
merged contents to `.meta.tmp`, flushes, syncs, and closes it, then renames
the previous `.meta` to `.meta.bak`. It publishes the temporary file as
`.meta` before removing the backup. A failed read or incomplete source line
aborts the update and preserves the previous metadata.

If publication stops between the two renames, the next metadata read or
update restores the backup. If both the final file and backup exist, the
final file takes precedence. A temporary file alone is never promoted.

Session listings use the binary route files. Deleting a route removes its
backup, temporary file, and companion before deleting the binary file.
A cleanup failure leaves the binary file in place. Clearing routes also
removes orphan companions. Creating a route with a reused ID must clear
stale metadata first. Resuming an existing route preserves its metadata.

### Durability Budget

Route creation, the first append, and subsequent appends have separate
synchronization rules. These prevent a successful Start from existing only in
RAM and reduce buffered data loss on a power cut:

1. **Empty-file sync** — `create_route()` syncs the newly opened (still empty)
   file before returning success. The session's existence is durable from the
   moment the orchestrator can tell the user / phone "tracking = true". A
   failure of this sync fails the whole `create_route()` call and leaves no
   half-open state.
2. **First-append sync** — both `create_route()` and `resume_route()` initialise
   the budget anchor to `FSYNC_ANCHOR_NONE` (`UINT32_MAX`) so the first successful
   `append_route_point()` after open unconditionally crosses the threshold and
   syncs. This guarantees that the first point of a fresh session, or the
   first point after Resume, lands on NAND regardless of
   cadence.
3. **Steady-state cadence** — a subsequent append syncs when at least
   `CONFIG_TRACKING_FSYNC_INTERVAL_MS` (default 30 s) has elapsed since the last
   successful sync. This is checked on append, not by a background timer.
   A buffered point can remain unsynced beyond 30 seconds if the next append
   is delayed. Pause and Stop also attempt to flush and sync before closing.

The explicit anchor sentinel makes the first-append rule work even when the
host-test clock starts at zero. A failed sync preserves the previous anchor so
the next append retries. These guarantees depend on successful filesystem
operations; neither a buffered point count nor a BLE tracking flag proves
that all points are durable.

Any `fflush` or `fsync` failure inside `append_route_point()` surfaces as a
`false` return. Storage logs the failure; the orchestrator ignores the return,
keeping the session running so subsequent appends can retry. Pause closes the file while
retaining the logical session; Stop ends it.

Repeated-append-failure auto-stop is **not implemented**. It was deferred because
the observed missing-tail problem was addressed by synchronization, while a
separate automatic-stop policy had no field evidence to justify its timeout or
user feedback. Revisit that policy if multiple field reports show nonempty routes
ending early without a power cut, write/sync failures recur in shipped logs, or
a new NAND device changes the failure profile. Historical timeout proposals
are not current configuration or behavior.

### Resume-Time Torn-Record Truncate

`resume_route()` runs a `stat()` of the file before reopening. If the
returned size is not a clean multiple of `sizeof(RoutePoint)` — i.e. a prior
boot died mid-`fwrite` and FATFS metadata caught up with the partial record —
the helper truncates the file to the nearest record boundary via
`ftruncate()` on a transient `"rb+"` open. The number of dropped bytes is
logged at `WARN`. Without this step, the next append would silently write
after a torn record and corrupt the binary stream.

The implementation uses `ftruncate()` (on an open fd) rather than the
path-based `truncate()` because ESP-IDF FATFS VFS explicitly supports
`ftruncate()`, while `truncate()` is not guaranteed across all VFS
implementations.

### Integrity Limits

Route files contain native `RoutePoint` records without a per-record checksum
or framing layer. Resume repairs a partial trailing record by size; it cannot
detect arbitrary corruption inside an otherwise complete record. Filesystem
integrity still depends on the NAND/FATFS stack.

There is no per-session file-size cap or storage-full auto-stop. Subsequent
measurements retry appends on the existing writer; automatic close/reopen recovery
after repeated write failures is not implemented. An unavailable NAND mount is
reported when the user attempts Start rather than hiding the menu action. See
[Tracking Lifecycle](orchestrator.md#tracking-lifecycle) for user-visible results.

### Host-Test Seam

Under `TEST_HOST` only, `StorageService` exposes a `StorageTestSeam` struct
and a `set_test_seam(StorageTestSeam *)` accessor. Installing a seam routes
the internal `fflush` and `fsync` calls through caller-owned counters and
return-code overrides — host tests verify cadence, failure-return
surfacing, and `_last_fsync_ms` update behavior directly via call counts
without depending on libc buffering or FATFS cache semantics. Production
builds compile to direct `fflush` / `fsync` calls with no overhead.

The seam also injects metadata write, flush, sync, close, removal, and rename
failures, partial measurement writes, capacity-query failure, and
free-space/reclamation results for log tests. The normal host capacity query
uses `statvfs()`; firmware uses `esp_vfs_fat_info()`.

## Measurement Log Lifecycle

`append_measurement()` creates a file on demand, resumes the selected sequence,
or rotates before exceeding 1024 records. `close_measurements()` flushes and
closes while retaining that sequence. `finish_measurements()` also clears the
sequence, so the next append starts a new file. Both release the handle even
on sync/close failure. See [`go_storage.h`](../main/go_storage.h) for the full
read, list, delete, and download-protection contracts.

Resume removes an incomplete trailing record. A missing file or invalid header
clears the selected sequence so the next append creates a fresh log. I/O
failures retain the sequence for a later retry. Complete records have no checksum;
header validation and tail repair do not detect all corruption.

New headers and sequence updates are synchronized before creation succeeds.
The first append after opening is synchronized; subsequent appends use the
same `CONFIG_TRACKING_FSYNC_INTERVAL_MS` interval as routes. Closing attempts
another sync. A successful buffered write is not a durability guarantee, and
recent unsynchronized records can be lost on power failure.

### Sequence and Reclamation

`measures/sequence.bin` stores the last allocated sequence and its complement.
Normal deletion, Clear Data, and factory reset preserve this counter. If missing
or damaged, it is recovered from the highest matching log filename, including
unreadable logs. Previously deleted IDs can then be reused. Creation refuses to
overwrite an existing file or wrap past `UINT32_MAX`.

At low space, the writer is finished and whole measurement files are deleted
in ascending sequence order until free space exceeds the threshold. A file
with fewer than 1024 records can also be reclaimed.
Routes are never deleted by this policy. If space cannot be obtained, the append
fails and a later scheduled measurement can retry.

One measurement file can be protected for BLE download. Starting the download
syncs it if it is the open writer, captures its record count, and protects it
from deletion. Later appends are outside that download's fixed count. Protection
remains until the export is released; see [History Export](ble_service.md#history-export).
Direct deletion also refuses the currently selected log, even when its handle
is closed for sleep or tracking.

`clear_measurements()` first closes the writer, then attempts deletion of all
matching logs. A close failure prevents that deletion pass; a file-deletion
failure can leave a partially cleared directory. The counter is retained.

## Session ID

The tracking session ID is a 5-digit random integer in the range 10000–99999.
It is generated by the orchestrator when a new tracking session starts and
included in `RtcAppState::tracking_session_id`; boot does not resume the session.
Normal deep-sleep eligibility requires Idle.

```cpp
// In go_types.h
struct RtcAppState {
    // ...
    TrackingState tracking_state = TrackingState::Idle;
    uint32_t tracking_session_id = 0; // 0 = no active session
};
```

### Generation Algorithm

The orchestrator generates a new ID each time the user starts a fresh tracking
session (not when resuming from Pause or sleep). It draws 5-digit random integers
from the shared `generate_random_number(5)` helper in `airgradient-common`
(hardware RNG on target builds, `std::rand()` under `TEST_HOST`) and probes
each candidate against `StorageService::route_file_exists()`. On a collision
it retries up to `SESSION_ID_MAX_RETRIES` (5) times before giving up.

At ~1000 stored sessions across the 90,000-slot space the
all-five-collide probability is on the order of `(1000/90000)^5 ≈ 1.7×10⁻¹⁰`,
under independent uniform draws. This estimate is not an operational guarantee:
on retry exhaustion,
`generate_tracking_session_id()` returns 0 and `start_tracking()` treats that as a
storage error — the user sees the standard `"Storage error — can't track"`
snackbar.

`StorageService` receives the ID from the orchestrator via `create_route()`
(fresh session) or `resume_route()` (after Pause) and does not generate
or persist it internally.

## Pause and Route Continuity

Pause closes the route while the orchestrator retains its Paused state and ID.
The storage-local ID resets to zero because no writer is open; BLE Status uses
the orchestrator's ID. Explicit Resume appends to the same route; failure leaves
it Paused. Stop ends the session and preserves the file for later export.
Timer wakes never reopen or append routes.

```text
Start:  create_route(N) -> ensure_route_metadata(N) -> append points
Pause:  end_route() -> retain state and ID in orchestrator
Resume: resume_route(N) -> append more points
Stop:   end_route() -> clear state and ID in orchestrator
```

History can export an existing paused route through its normal read path. The
orchestrator rejects deletion of the current Recording or Paused session.

## Orchestrator Integration

### On Sensor Data Ready

`on_sensor_data()` caches only `Scheduled` measurements, regardless of tracking
state. Manual `Refresh` results update live presentation without adding chart
samples, measurement logs, or route points. Scheduled Idle results also append
a measurement log when enabled. Scheduled results append a `RoutePoint` only when
`is_recording()` is true: state is
Recording and the route file is open. Paused measurements are not backfilled
into the route on Resume.

### On Start, Pause, Resume, and Stop

- Start generates an unused session ID and calls `create_route()`. Only success
  changes the state to Recording.
- Pause sets Paused and calls `end_route()`. A sync/close error is reported to the
  user and BLE command result, while the state stays Paused and the ID is retained.
- Resume calls `resume_route()` with the retained ID. Only success changes the
  state back to Recording; failure permits a later retry.
- Stop calls `end_route()`, sets Idle, and clears the orchestrator's session ID.
  It accepts both Recording and Paused sessions.

See [`go_orchestrator.cpp`](../main/go_orchestrator.cpp) for the lifecycle methods
and their snackbar / BLE notifications.

### On Clear Data / Factory Reset

`clear_data()` stops tracking, ends BLE History, and attempts measurement-log,
chart-cache, and route cleanup. Failure does not roll back successful deletions.
Factory reset builds on these operations. See
[Clear Data](orchestrator.md#clear_data) for result handling.

### Before Deep Sleep

Normal measurement sleep requires Idle. The orchestrator backs up the cache,
closes storage, and saves RTC state; Recording and Paused sessions prevent entry.

### After Deep Sleep Wake

Storage restores the chart cache and remounts NAND. The application initializes
tracking Idle; neither interactive boot nor the timer-wake fast path reopens a
route. Stored routes remain available for export. An awake Paused session can
explicitly Resume its route; a failed reopen leaves it Paused.

## NAND Mount Failure

If `init()` returns `false`:

- `create_route()` / `resume_route()` / `route_file_exists()` all return
  `false` immediately; route logging is unavailable.
- Temporary cache (`cache_measurement`, `read_cached_field`, etc.) still works
  independently via RTC memory.
- Measurement-log appends fail and are logged; the saved logging preference
  remains enabled so later measurements can retry.
- The orchestrator surfaces the NAND failure inline via the
  `"Storage error — can't track"` snackbar and a BLE Status notify with
  `tracking=false` whenever the user attempts to start tracking.

## Wear and File Size

Route growth is `point_count × sizeof(RoutePoint)` for the firmware build that
wrote it. At one point per minute, one hour contributes 60 records and one day
1440 records. Use the target struct size and actual free filesystem capacity
when budgeting retention; native host sizes can differ.

`append_route_point()` enforces the durability budget — at 1 s sample with a
30 s window the steady-state cost is ~2 NAND syncs per minute, plus the
empty route and metadata file syncs at session start and the unconditional
first-append sync. At long sample cadences (period ≥ window) every append syncs anyway
because each one is at least one window after the previous successful sync.

## Verification

[`go_storage.tests.cpp`](../tests/go_storage.tests.cpp) covers create/resume intent,
empty-file and first-append synchronization, sync failures, and torn-record
truncation, shared-writer ownership, measurement rotation, sequence recovery,
oldest-file reclamation, download protection, and log read/delete failures.
Metadata tests cover initialization retries, concurrent field edits and deletion,
legacy routes, backup recovery, session ID reuse, and timestamp correction on
export. Orchestrator tests also cover stopping before the first clock sync.
[`go_orchestrator.tests.cpp`](../tests/go_orchestrator.tests.cpp) and
[`go_app.tests.cpp`](../tests/go_app.tests.cpp) cover logging policy and boot paths.
Use the
[host-test workflow](../../../tests/README.md). Host fault injection verifies
control flow; real power-cut behavior still requires device verification.

- **PayloadCache tier**: Inject a `MockPayloadCacheStorage` into `PayloadCache`
  (see `airgradient-payload-cache` test infrastructure). `StorageService`
  delegates directly, so the existing cache tests cover `push`/`peek` behavior.
- **Route I/O tier**: Inject a mock `NandStorage` that returns a temporary
  directory path. POSIX `fopen`/`fwrite`/`fread`/`fclose` run natively on the
  host — no ESP-IDF dependency in the route I/O path.
- **`TEST_HOST` guard**: Logging uses `ag_log.h` which expands to silent no-ops
  under `TEST_HOST`, so `go_storage.cpp` compiles cleanly for native host tests.

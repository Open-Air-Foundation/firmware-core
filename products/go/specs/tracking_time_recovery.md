# Tracking Time Recovery

Status: Stage 1 implemented and reviewed. Storage can persist and reload
companion metadata; runtime synchronization and timestamp recovery remain
unimplemented. See [Companion Timing Metadata](../docs/storage_service.md#companion-timing-metadata)
for current behavior. Stages 2 through 4 remain pending.

Recover timestamps for the initial records of an AirGradient Go tracking
session when valid UTC becomes available from GPS or BLE. Keep the existing
route record format unchanged, persist timing metadata in a companion file,
and reconstruct timestamps in the common storage reader.

## Problem

Tracking currently saves the system clock in each route point. Synchronizing
the clock changes subsequent timestamps but leaves earlier records unchanged.
Before synchronization, the stored clock values can still preserve elapsed
time even though they do not represent valid UTC.

Current storage behavior is documented in
[Storage Service](../docs/storage_service.md). Clock updates originate in the
[GPS service](../docs/gps_service.md) and the BLE
[`set_aiding` command](../go_ble_client.md#set-aiding-payload).
The current update paths and ESP-IDF time behavior are described below.

## Goals

- Recover the initial untimed portion of a session after its first accepted
  valid GPS or BLE time, including synchronization while Paused.
- Preserve the current route record layout and existing BLE history format.
- Keep extensible session metadata in a companion file.
- Preserve actual timing gaps from pauses, delayed records, and failed writes.
- Persist enough information to reconstruct timestamps after power-off.
- Apply reconstruction through the common storage reader so history exports
  and session-start lookup use the same corrected view.

## Non-Goals

- Rewriting stored route points or adding a new route record version.
- Adding per-record elapsed timestamps.
- Recovering timestamps across a reset or discontinuity in the unsynchronized
  clock, or across separate tracking sessions.
- Repeatedly shifting recovered history after later clock adjustments.
- Recovering GPS coordinates or changing sensor readings.
- Changing Idle measurement logs or retroactively repairing legacy sessions
  that have no companion metadata.

## Design

### Companion Metadata

Associate a `route_NNNNN.meta` companion file with each new
`route_NNNNN.bin` session. Use plain text with one `key=value` pair per line.
Store short keys to reduce metadata size and map them to descriptive names
in code. The route record format remains unchanged.

| Stored Key | Code Field | Meaning |
|---|---|---|
| `c` | `start_clock_s` | Device clock value captured when tracking starts |
| `u` | `start_utc_s` | Actual tracking start UTC, calculated after synchronization; unknown until then |
| `n` | `unsynced_record_count` | Number of initial complete records written using the unsynchronized clock |

Write decimal integers without padding or spaces, followed by LF line endings.
For an initially unsynchronized session, write only `c` at tracking start;
add `u` and `n` together when the mapping is resolved. For example, a resolved
companion file could contain:

```text
c=100
u=1800000000
n=5
```

Read fields by key rather than line position. Ignore unknown keys so future
metadata can add fields without changing existing readers. Require all three
timing fields to be present and valid before applying recovery; missing,
malformed, out-of-range, or duplicate required fields must not produce a
resolved mapping. Keep existing key meanings stable as metadata grows.

Store UTC as Unix seconds. The examples below abbreviate UTC as time of day.
Represent an unresolved anchor explicitly; do not apply a correction until
the metadata contains a valid resolved anchor and record boundary.

The tracking interval is not needed for reconstruction. It may be added later
as descriptive metadata, but record position multiplied by an interval cannot
represent pauses, delayed measurements, or missing records accurately.

### Resolving the Start Time

At tracking start, capture `start_clock_s` and persist the initial companion
metadata. When valid time is accepted during that session, capture the old
clock at the synchronization instant and the boundary between records using
the old clock and records using UTC. Calculate:

```text
start_utc_s = synchronized_utc_s - (old_clock_at_sync_s - start_clock_s)
```

Persist the resolved start UTC and `unsynced_record_count` together. The count
identifies the first record that does not need correction: a count of five
means indexes 0 through 4 need correction, while index 5 onward already has
UTC. No separate first-record field is needed because the affected range
always starts at index zero.

Finalize `unsynced_record_count` once, at the first accepted valid time update.
Do not update the companion timing metadata on every record append. Snapshot
the total number of complete records in the session at the clock-change
boundary, including records written before any pause, and persist that count
with `start_utc_s`. Subsequent appends and time updates leave the count unchanged.
For example, if five records exist at synchronization, the count stays five
even when the session later contains 100 records. Persistence retries must use
the original captured boundary, not a newer record count.

If tracking starts with accepted valid UTC, no initial records need correction.
If time never becomes valid, leave the session unresolved. Never invent UTC
from the configured interval or from time received in a later session.

### Reading Records

Read the original route point, then apply the companion metadata to the
returned copy only:

```text
If the anchor is resolved and record_index < unsynced_record_count:
    returned_timestamp = start_utc_s + (stored_timestamp - start_clock_s)
Otherwise:
    no reconstruction is applied
```

Until a session has a resolved time mapping, return its stored timestamps
unchanged through the existing reader and BLE format. No new unknown-time
representation is introduced.
Without valid companion metadata, do not apply time recovery: return the
original stored timestamps unchanged. This includes missing, unreadable, or
corrupt metadata and metadata that could not be persisted. Keep the route
readable using existing behavior; no distinction between legacy routes and
new routes with missing metadata is needed.

Use signed arithmetic with appropriate range checks. Repeated reads must
always start from the stored timestamp, so the correction is never applied
twice. All other fields remain unchanged, including invalid GPS coordinates.

The existing `get_session_start_time()` reads the first route point through
`read_route_points()`. Preserve that first-point meaning while correcting its
timestamp; the actual tracking start stored in metadata can precede the first
measurement.

### Worked Example

Tracking starts at old-clock value 100 with a configured interval of ten
seconds. At old-clock value 220, synchronization supplies UTC 10:02:00. The
calculated tracking start is 10:00:00.

| Event | Old Clock | Record Index | Reconstructed UTC |
|---|---:|---:|---|
| Tracking starts | 100 | — | 10:00:00 |
| Record saved | 110 | 0 | 10:00:10 |
| Record saved | 120 | 1 | 10:00:20 |
| Delayed record saved | 137 | 2 | 10:00:37 |
| Write fails without a complete record | 147 | — | 10:00:47 |
| Next record saved | 157 | 3 | 10:00:57 |
| Pause | 160 | — | 10:01:00 |
| Resume | 190 | — | 10:01:30 |
| Record saved | 200 | 4 | 10:01:40 |
| Time synchronized | 220 | — | 10:02:00 |

The resolved metadata is conceptually (the placeholder represents decimal
Unix seconds):

```text
c=100
u=<Unix UTC for 10:00:00 on that date>
n=5
```

Record 4 returns `10:00:00 + (200 - 100)` seconds, or 10:01:40. The next
record, written after synchronization, returns its stored UTC unchanged.
Neither the failed write nor the pause compresses the reconstructed timeline.

### Clock Boundary and Persistence

The installed ESP-IDF 5.5.6 implementation and Go's local `sdkconfig` confirm
the basis for this design. Go selects `CONFIG_LIBC_TIME_SYSCALL_USE_RTC_HRT`.
ESP-IDF calculates wall time from a stored offset plus elapsed hardware-timer
time. The clock therefore advances before UTC synchronization; it does not
wait for GPS or BLE. `settimeofday()` changes that offset immediately.
See Espressif's [System Time documentation][idf-system-time]. Recording and
Paused also prevent Go's measurement-cycle deep sleep, as described in the
[storage lifecycle](../docs/storage_service.md#orchestrator-integration).

Go writes route timestamps using `time(nullptr)` in
[`go_orchestrator.cpp`](../main/go_orchestrator.cpp), so stored records have
whole-second resolution. The clock setter in
[`rtos.cpp`](../../../components/airgradient-common/rtos.cpp) supplies epoch
seconds and zero microseconds to `settimeofday()`. Reconstruction preserves
the timing available in those records; it cannot recover discarded fractional
seconds. This is an existing precision limit, not a continuity blocker or a
reason to change the record format.

The concrete integration issue is ownership of clock changes. The orchestrator
sets BLE aiding time immediately, while the GPS worker can later apply that
same aiding epoch again before its first GPS synchronization. The GPS worker
also applies GPS time independently of route writes. Capture the recovery
mapping at the first accepted clock update, rather than after a queued GPS
notification or a later reapplication of aiding time.

Coordinate timestamp capture, route appends, and clock updates so a record
cannot carry an old-clock timestamp while falling after the saved boundary.
Treat record timestamp capture plus append, and old-clock/count capture plus
clock synchronization, as mutually coordinated operations. A clock update
must not split a record's timestamp capture from its append across the saved
boundary. Apply this requirement to both GPS and BLE clock-update paths.
Counting records only when a delayed synchronization event is processed is
insufficient. Count complete records actually present, including a complete
append whose subsequent synchronization to storage reports failure.

Use Go's existing UTC-validity check when accepting a GPS/BLE clock update
for recovery, including its minimum valid UTC of 2020-01-01. No separate
time-accuracy policy is required for this feature. Freeze the initial recovery
mapping once resolved; later updates must not repeatedly shift the recovered
prefix.

Persist the resolved anchor and boundary as one recoverable metadata update.
Write the complete replacement to `route_NNNNN.meta.tmp`, flush and synchronize
it, close it, then remove the old `route_NNNNN.meta` and rename the temporary
file to that final name. This remove-then-rename adjustment is required because
the installed FATFS refuses rename over an existing destination. Readers use
only the final companion file and ignore temporary files. An interruption
between removal and rename can leave no final mapping; do not promote a
temporary file automatically. Verify this sequence against the existing
filesystem's persistence behavior; an interrupted or failed update must not
cause a partial mapping to be used. If valid resolved metadata is unavailable,
use the unchanged-record fallback described above. Filesystem power-interruption
behavior still requires user-only hardware verification.
Tie companion creation, deletion, and cleanup to the route lifecycle, including
empty routes and session ID reuse. Do not silently treat corrupt metadata as
a valid mapping.

## Implementation Plan

This is a medium-sized feature, scoped as three implementation stages followed
by a fourth stage for VHUB.
Most changes belong to storage, the orchestrator, the GPS service, and their
wiring and tests. Coordinating clock updates with route writes is the largest
part; the KV encoding and timestamp calculation are small. These are estimates
of scope, not fixed file or line-count commitments.

Stages 1 through 3 include affected host tests and a Go firmware build. If a
shared interface changes, also run its affected tests and build affected
products. Keep intermediate documentation accurate about which parts are
implemented; the complete user-visible feature is delivered in Stage 3.

### Stage 1: Companion Storage

Implement the small KV parser/writer, short-key mapping, required-field
validation, and temporary-file replacement. Integrate companion and temporary
file cleanup with route deletion, clearing, and session ID reuse. Ensure these
files do not appear as routes in session listings.

Extend storage host tests for round trips, missing and malformed fields,
unknown keys, reordered keys, duplicate keys, unresolved metadata, replacement
failures, and cleanup. Exercise resolved metadata through test fixtures;
runtime synchronization is integrated in Stage 2.

Completion criterion: storage can persist and reload a valid session mapping
and safely decline unavailable or invalid mappings without affecting route
records. Expected size: small to medium.

### Stage 2: Capture the Synchronization Boundary

Capture `start_clock_s` and create initial metadata when tracking starts.
Coordinate all existing GPS/BLE clock-update paths with record timestamp
capture and append using existing RTOS/service boundaries. At the first valid
update, capture the old clock and total session record count, calculate the
start UTC, and persist the resolved mapping once.

Handle synchronization while Paused, initial valid UTC, empty sessions,
repeated updates, delayed aiding reapplication, and persistence retries that
retain the original boundary. Count complete records even when a subsequent
storage sync fails. Keep clock synchronization functional outside tracking.

Extend application host tests to exercise these transitions and the race
between timestamp capture, append, and clock update. Test service coordination
through existing boundaries; do not introduce concrete-driver host tests.

Completion criterion: both GPS and BLE produce the correct durable mapping
for the active session, including pauses and retry paths. Expected size:
medium; this is the largest stage.

### Stage 3: Read-Time Recovery and Feature Verification

Apply the mapping in `StorageService::read_route_points()` to returned copies
of records before the saved boundary. Keep stored bytes unchanged and retain
the existing fallback for missing, invalid, or unresolved metadata. Verify
first-point session timestamps and all BLE history paths use this common view.

Extend storage, orchestrator, and BLE tests for the worked example, reads
spanning the boundary, repeated and paginated reads, metadata reload, legacy
sessions, and unchanged sensor/GPS fields. Run the combined affected suites.

Update the owning storage, GPS, and BLE documentation where contracts change,
and run Markdown checks on the changed documents.

Completion criterion: the complete feature is verified by host tests and a
firmware build, and its behavior is documented. Hardware verification remains
pending user-only checks. Expected size: small to medium.

### Stage 4: VHUB

Update the relevant [VHUB template](../../../vhub/README.md) with user-only
hardware checks for GPS/BLE synchronization, pause/resume, export after
restart, and interrupted metadata writes. Follow the VHUB validation workflow.

Completion criterion: the VHUB cases describe the implemented behavior and
pass template validation. Record hardware results when provided; otherwise
report on-device verification as pending. Agents must not flash firmware or
monitor serial ports. Expected size: small.

## Testing Strategy

Use the [host-test workflow](../../../tests/README.md) and existing service
boundaries; do not add host tests for concrete hardware drivers.

- Verify the formulas and exact boundary with GPS and BLE synchronization.
- Cover pauses, delayed records, failed writes, interval changes, zero records
  before synchronization, and synchronization while Paused.
- Cover sessions starting with valid UTC, sessions never synchronized, later
  clock updates, and legacy files without metadata.
- Verify missing, unreadable, or corrupt companion metadata leaves route
  timestamps unchanged and does not prevent reading the measurements.
- Verify repeated and paginated reads, first-point session timestamps, and
  unchanged GPS and measurement fields.
- Cover metadata reload, malformed or interrupted updates, deletion, session ID
  reuse, and appends around the synchronization boundary.
- Cover short-key mapping, reordered fields, ignored unknown keys, and
  rejection of invalid or duplicate required fields.
- Build Go firmware after production changes. Hardware verification of GPS,
  BLE history, and power-interruption behavior remains user-only.

For each implementation stage, run the checks listed in the implementation
plan, including Markdown checks when updating this specification or owning docs.

[idf-system-time]: https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32c5/api-reference/system/system_time.html

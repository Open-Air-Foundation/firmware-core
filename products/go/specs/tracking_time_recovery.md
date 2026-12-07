# Tracking Time Recovery

Status: Stages 1 through 3 are implemented. Go records the session timeline
and applies the saved correction to initial points when reading route history.
On-device verification remains pending.
See [Companion Timing Metadata](../docs/storage_service.md#companion-timing-metadata).

## Scope

Recover the start of a route when fresh UTC becomes available from GPS or BLE.
The starting clock can be near 1970 after cold boot or plausibly valid but
several seconds fast or slow after sleep. A year threshold alone cannot
identify records affected by sleep drift.

Keep the existing route-point layout, BLE history format and first-point
meaning of session start in history. Recovery applies within one tracking
session and preserves gaps from pauses, delayed measurements and failed writes.
Idle measurement logs, coordinates, sensor values and the duration timer keep
their existing behavior.

## Session Timeline

At successful route creation, TrackingSession samples the estimated wall time
in whole seconds and the retained monotonic time in milliseconds. A point at
monotonic time `t` gets this provisional timestamp:

```text
elapsed_s(t) = floor((t - start_ms) / 1000)
estimate_s(t) = start_wall_s + elapsed_s(t)
```

GPS reports the accepted UTC seconds and monotonic milliseconds sampled at its
clock update. BLE aiding supplies the same pair when it sets the clock. The
GPS notification may arrive after further records have been written. The
session keeps using its own timeline throughout that delay.

Tracking adopts the first valid sample it receives from the current session,
including while Paused. Samples predating Start and UTC before 2020-01-01
are ineligible. A later adjustment to the device clock cannot move the route
again. If a session receives no usable sample, its provisional times stand.

At adoption, compute `d = sample.utc_s - estimate_s(sample.monotonic_ms)`.
Freeze `n` at the number of complete points already appended and shift the
session origin by `d`. Subsequent point timestamps follow the corrected origin
plus elapsed seconds. Sampling and arithmetic use the same monotonic timeline
for both sides of the boundary. UTC and route records have whole-second
resolution.

## Companion Metadata

Write the signed correction in seconds (`d`) and the initial point count
(`n`, unsigned 32-bit) once the session resolves. Zero and negative corrections
are valid, as is a zero-length prefix. Before resolution there is no companion
to write. For a route with three initial points and an eight-second correction:

```text
d=8
n=3
```

Count complete writes, including a write whose later sync fails. Preserve the
count across Pause and Resume. A failed metadata write leaves the original pair
pending in RAM for another write during recording, pause or stop. A final
failure at Stop or power loss can leave the route without a usable mapping.
Use the existing replacement and cleanup behavior described in
[Storage Service](../docs/storage_service.md#companion-timing-metadata).

A valid companion contains exactly one correction and one count. Readers
ignore unknown keys and reject incomplete or malformed mappings.

## Worked Example

The device starts eight seconds slow. Relative to its starting wall time,
the first two points store +10 and +20. GPS obtains fresh UTC at monotonic
elapsed +25 s, corresponding to wall time +33. A third point stores +30
before the notification reaches Tracking. Tracking adopts `d=8, n=3`. The
fourth point stores +48 at elapsed +40 s.

Route history returns +18, +28, +38 and +48. All four points are ten seconds
apart; only the first three need correction. The same calculation handles a
fast starting clock with a negative delta or an unset clock with a large
positive delta.

## Delivery and Verification

1. **Metadata contract (implemented).** Write and reload `d/n` and
   exercise malformed, incomplete, overflowing and interrupted
   replacements through storage host tests.
2. **Session capture (implemented).** Capture GPS/BLE sync samples, adopt the
   session timeline and freeze the boundary. Verify delayed delivery, forward
   and backward corrections, cold boot, Paused sessions, complete writes
   followed by sync failure, metadata retries and session isolation.
3. **History recovery (implemented).** In `StorageService::read_route_points()`,
   apply `stored_timestamp + d` with checked signed arithmetic to returned
   copies with index below `n`. Return the original timestamp when the mapping
   is unavailable or the sum falls outside the unsigned 32-bit history timestamp
   range. Verify first-point lookup, repeated and paginated reads, metadata
   reload, BLE downloads and fills, and unchanged sensor/GPS fields.
4. **Hardware verification (pending).** Update VHUB for cold boot, sleep drift,
   GPS/BLE sync, pause/resume, export after restart and interrupted metadata
   writes. Hardware verification is user-run.

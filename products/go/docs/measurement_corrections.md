# Measurement Corrections

Measurement corrections derive a user-facing PM2.5, temperature, and humidity
view from authoritative raw AirGradient Go measurements. Corrections are
validated and persisted as device settings, while cloud, storage, and BLE
measurement transports retain raw sensor values.

## Files

| File | Purpose |
|---|---|
| [`measurement_corrections.h`](../../../components/airgradient-common/include/measurement_corrections.h) | Correction algorithms, settings types, validation, comparison, and transform API |
| [`measurement_corrections.cpp`](../../../components/airgradient-common/measurement_corrections.cpp) | Pure correction math and runtime result validation |
| [`go_config_types.h`](../main/go_config_types.h) | Shared `GoConfigUpdate`, field mask, source identity, and source-control policy |
| [`go_cloud.cpp`](../main/go_cloud.cpp) | AirGradient cloud wire parsing into `GoConfigUpdate` |
| [`go_local_api.cpp`](../main/go_local_api.cpp) | Local API mapping, semantic validation, and translation into `GoConfigUpdate` |
| [`serial_command.cpp`](../main/serial_command/serial_command.cpp) | Manufacturing USB command parser and typed correction requests |
| [`go_settings.cpp`](../main/go_settings.cpp) | Grouped correction persistence, boot-time loading, and runtime correction policy |
| [`go_orchestrator.cpp`](../main/go_orchestrator.cpp) | Persist-before-activate updates and raw/corrected consumer routing |
| [`go_app.cpp`](../main/go_app.cpp) | Timer-wake fast-path correction |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `MeasuresAGo` | `airgradient-common` ([`measures_types.h`](../../../components/airgradient-common/include/measures_types.h)) | Raw input, corrected copy, field validators, ranges, and invalid sentinels |
| `ConfigStore` | `airgradient-config` | Persistent algorithm and coefficient storage |
| `GoSettings` | product ([`go_settings.h`](../main/go_settings.h)) | Complete active and persisted correction set |
| `CloudService` | product ([`go_cloud.cpp`](../main/go_cloud.cpp)) | Parses cloud correction fields after a successful complete fetch |
| `LocalServer` | `airgradient-local-server` ([`local_config.h`](../../../components/airgradient-local-server/types/local_config.h)) | Local Config JSON types and strict nested-field parsing |
| `Orchestrator` | product ([`go_orchestrator.cpp`](../main/go_orchestrator.cpp)) | Owns raw and corrected snapshots and routes each consumer |

## Public API

| API | Purpose |
|---|---|
| `MeasurementCorrections` | Complete PM2.5, temperature, and humidity correction configuration |
| `is_pm25_correction_valid()` | Validate the PM2.5 algorithm enum |
| `is_linear_correction_valid()` | Validate the linear algorithm enum |
| `are_measurement_corrections_valid()` | Validate the complete correction set before persistence or activation |
| `measurement_corrections_equal()` | Detect whether the corrected presentation must be recomputed |
| `apply_measurement_corrections()` | Copy a raw `MeasuresAGo` and replace only corrected PM2.5, temperature, and humidity fields |
| `effective_measurement_corrections(settings, tracking, wifi_fallback)` | Return a correction copy selected for the Go runtime policy without changing saved calibration |
| `GoConfigUpdate` | Queue-copyable partial update shared by cloud fetch and the local API adapter |
| `GET /api/v1/config` | Return the active corrections using local API names and canonical shapes |
| `PUT /api/v1/config` | Submit a partial local correction update for validation and queued application |
| `GET /api/v1/measures` | Return the latest corrected presentation snapshot |

See the shared [correction header](../../../components/airgradient-common/include/measurement_corrections.h),
the product [configuration types](../main/go_config_types.h), and the
[`airgradient-local-server` API](../../../components/airgradient-local-server/README.md)
for the complete interfaces.

## Behavior

### Supported Algorithms

Algorithm and property names are case-sensitive.

| Measure | Algorithm | Behavior |
|---|---|---|
| PM2.5 | `none` | Preserve valid raw PM2.5 |
| PM2.5 | `custom_via_pm25_raw` | Apply a linear scale and intercept to raw PM2.5 |
| PM2.5 | `factory_calibration` | Same linear transform; selected through Cloud or USB Serial |
| Temperature | `none` | Preserve valid raw temperature |
| Temperature | `custom` | Apply `scaling factor * raw + intercept` in Celsius |
| Humidity | `none` | Preserve valid raw relative humidity |
| Humidity | `custom` | Apply `scaling factor * raw + intercept` |

Both linear PM algorithms preserve an exact raw zero and clamp negative results
to zero. Go ignores `useEpa2021` for both. Temperature conversion to
Fahrenheit and presentation rounding happen after correction.

### Runtime Policy

`effective_measurement_corrections()` bypasses temperature and humidity
corrections when `GoRuntimePolicy::sleep_allowed()` is true and the Idle interval
is at least 300 seconds. This means Idle with Wi-Fi disabled or runtime Wi-Fi
fallback. A shorter Idle interval, Tracking, or active Wi-Fi policy uses the saved
algorithms. PM2.5 correction remains active in every case.

The policy does not depend on lock state: a temporary button wake alone does not
change the correction. It applies to live readings and cached chart samples;
policy changes recompute presentation from raw values. Timer-wake rendering uses
the same power-saving policy. Saved calibration and raw history remain unchanged.
Unit conversion and rounding still follow correction.

### Wire Names and Shapes

The local and cloud APIs represent the same typed settings but intentionally
use different measure and PM scaling-factor names.

| Meaning | Local API | AirGradient Cloud |
|---|---|---|
| PM2.5 entry | `corrections.pm25` | `corrections.pm02` |
| Temperature entry | `corrections.temperature` | `corrections.atmp` |
| Humidity entry | `corrections.humidity` | `corrections.rhum` |
| PM linear scaling factor | `slr.scalingFactor` | `slr.scalingFactorViaPm25` |
| Linear custom scaling factor | `slr.scalingFactor` | `slr.scalingFactor` |
| Shared fields | `correctionAlgorithm`, `slr.intercept` | `correctionAlgorithm`, `slr.intercept` |

Local Config parsing is strict. Correction objects accept only `pm25`,
`temperature`, and `humidity`; each entry accepts only `correctionAlgorithm`
and `slr`; each `slr` object accepts only fields valid for that measure. Unknown
nested keys, including cloud aliases, reject the request.

Local API algorithm shapes are:

- `none` requires no SLR parameters. `slr` is absent or null, and GET emits it
  as null.
- PM2.5 `custom_via_pm25_raw` requires finite, float-representable
  `intercept` and `scalingFactor` numbers. The shared Local API schema accepts
  `useEpa2021`, but Go ignores it and omits it from GET responses.
- Temperature and humidity `custom` require finite, float-representable
  `intercept` and `scalingFactor` numbers in `slr`; `useEpa2021` is rejected.

The cloud parser tolerates unrelated root, correction-entry, and SLR fields,
but the supported values retain strict types and required names. Cloud PM2.5
custom and factory inputs require `scalingFactorViaPm25`; `scalingFactor` is not
an alias. Linear inputs require both coefficients, while `none`
ignores `slr`. Go ignores `useEpa2021` when it is present. A malformed cloud measure
leaves only that measure's update bit clear, so valid siblings remain
applicable.

Local API reads expose factory calibration as `custom_via_pm25_raw`; BLE reads
and notifications use the same custom algorithm (ID `2`). Coefficients are
unchanged, and reads preserve the stored factory algorithm. Neither interface
accepts factory calibration writes. Writing the returned PM group back selects
custom, so omit that group when changing unrelated settings.

USB Serial `SET_SLR PM` selects factory calibration; `GET_SLR PM` returns
coefficients for either linear algorithm without an algorithm name. See
[Serial Command Service](serial_command_service.md#settings-operations).

See the local component
[`config_json.tests.cpp`](../../../components/airgradient-local-server/tests/config_json.tests.cpp),
the product [`go_local_api.tests.cpp`](../tests/go_local_api.tests.cpp), and
[`go_cloud.tests.cpp`](../tests/go_cloud.tests.cpp) for accepted and rejected
wire shapes.

### Configuration Updates and Persistence

Cloud parsing and local API translation both produce a `GoConfigUpdate`. Its
`update_mask` identifies the successfully supplied fields; missing fields keep
their current values. An explicit valid `none` entry selects the identity
configuration and is the command that disables a correction.

The orchestrator checks source-control policy, merges selected fields into a
candidate `GoSettings`, validates the complete candidate, and ignores an
unchanged candidate. For a changed candidate, `save_go_settings()` writes all
settings and commits `ConfigStore` before the orchestrator replaces its active
settings. Any validation, write, or commit failure leaves the previous active
corrections and corrected snapshot unchanged.

This activation is atomic only in memory. Multi-key `ConfigStore` persistence
is best-effort and non-transactional: a successful write that precedes a later
write or commit failure is not rolled back.

After successful activation, the orchestrator recomputes the corrected view
from the latest raw snapshot, refreshes the selected back LED indicator and display, and
publishes updated Local Config and Local Measures snapshots. It does not emit a
BLE Measures notification because that transport remains raw.

Corrections load from `GoSettings` regardless of runtime policy. Each measure loads
as a group: a missing or invalid algorithm, or an incomplete or non-finite
custom or factory group, falls back independently to `none`. The other groups
remain usable. See [`go_settings.tests.cpp`](../tests/go_settings.tests.cpp) and
the orchestrator's
[`go_orchestrator.tests.cpp`](../tests/go_orchestrator.tests.cpp) for grouped
loading, commit failure, recomputation, and routing coverage.

### Runtime Validation

The transform starts with a copy of the raw `MeasuresAGo`; PM1, PM10, CO2,
TVOC, NOx, pressure, power, and all other fields remain unchanged. Before any
math, each target uses its field-specific validator. Invalid raw values become
that field's existing invalid sentinel in the corrected copy.

Temperature and humidity results outside their valid ranges become invalid
sentinels. PM2.5 results are floored at zero without a separate finite or
overflow check. Interfaces and persisted loading validate finite coefficients.

### Consumer Ownership

Raw measurements remain authoritative. Corrected measurements are temporary
presentation values and are not written back into `MeasuresAGo` storage
records.

| Consumer or State | Value Ownership | Behavior |
|---|---|---|
| Local API Measures | Corrected | Publishes the latest corrected snapshot |
| Current display | Corrected | Applies unit and AQI presentation after correction |
| Display charts | Corrected | Corrects raw cache copies in the chart scratch buffer at render time |
| Back LED indicator | Selected field | AQI uses corrected PM2.5; CO2 uses the unchanged CO2 reading |
| AirGradient cloud POST | Raw | Cloud receives the authoritative sensor snapshot |
| RTC measurement cache | Raw | Preserves chart samples without a correction version |
| Persistent routes and measurement logs | Raw | Preserves stored readings without a correction version |
| BLE Measures | Raw | Clients choose whether to apply the correction settings |
| BLE History | Raw | Exports route and measurement records for client-side policy |
| SGP41 temperature/humidity compensation | Raw | Compensation is independent of presentation correction |
| Sensor health and recovery logic | Raw | User correction cannot affect hardware diagnostics |
| RTC display snapshot | Corrected presentation | Seeds only the wake display view and never authoritative cloud or storage state |

See [Storage Service](storage_service.md#data-tiers) for cache, route, and log
ownership. Raw BLE history export is verified in
[`go_ble.tests.cpp`](../tests/go_ble.tests.cpp).

### Timer-Wake Fast Path

The locked Timer-wake path loads persisted `GoSettings` before sensor
measurement and does not construct the cloud service or orchestrator. It keeps
the one-shot measurement raw for the RTC cache and optional persistent log,
without route recording. Then `build_fast_path_display()` applies the shared transform with the effective
Go corrections to a copy for the e-paper frame. Temperature and humidity bypass corrections only with an Idle interval of at
least five minutes under the sleep policy, including chart history. PM2.5 keeps
its configured correction.

If the fast path promotes to interactive operation, its boot handoff carries
the raw measurement. The orchestrator derives a fresh corrected view from that
raw value. A separate RTC display snapshot contains corrected presentation
state and can seed the display after wake, but it never seeds the authoritative
raw snapshot. See [`go_app.tests.cpp`](../tests/go_app.tests.cpp) for fast-path
presentation coverage and [`go_orchestrator.tests.cpp`](../tests/go_orchestrator.tests.cpp)
for raw handoff and RTC snapshot isolation.

### Button-Wake Initialization

Button wake restores the newest raw RTC cache sample, allowing runtime policy changes to
reapply corrections before a fresh measurement arrives. Fast-path handoff data
takes priority. An empty cache uses the saved display snapshot for presentation
only. Normal acquisition still runs and replaces the restored reading.

## Edge Cases / Errors

- Unsupported or case-mismatched algorithms do not replace an active
  correction. Local API requests are rejected; cloud updates retain valid
  sibling measures.
- Missing correction entries are no-ops. Explicit `none` resets that measure
  to canonical identity parameters.
- Numeric strings, Booleans in numeric fields, non-finite values, and numbers
  outside finite `float` representation are rejected before persistence.
- A local correction entry with unknown nested fields is rejected. The cloud
  parser ignores unrelated fields but never treats a wrong required name as an
  alias.
- Invalid or incomplete persisted custom or factory groups fall back to `none` per
  measure, without disabling valid sibling groups.
- Temperature and humidity are not clamped into range.
- A settings write or commit failure retains the previous in-memory settings
  and corrected presentation.

## Verification

[Shared transform tests](../../../components/airgradient-common/tests/measurement_corrections.tests.cpp)
cover correction math and invalid inputs. [Settings tests](../tests/go_settings.tests.cpp)
cover grouped loading and persistence; [cloud](../tests/go_cloud.tests.cpp),
[local API](../tests/go_local_api.tests.cpp), and [BLE](../tests/go_ble.tests.cpp)
tests cover transport mappings. [Orchestrator](../tests/go_orchestrator.tests.cpp)
and [app](../tests/go_app.tests.cpp) tests cover raw/corrected routing and
power-saving presentation. See the [host-test workflow](../../../tests/README.md).
These tests verify software transforms, not the physical accuracy of calibration
coefficients supplied by an operator or server.

# Persistent settings

OneOpenAir keeps its active configuration in `Settings` on the main task.
`SettingsData` supplies the defaults and is the value callers copy when
requesting an update. The board owns the NVS store. At boot, `app_main()`
loads the settings before the orchestrator reads the frontlight brightness.
[Settings interface](../main/ooa_settings.h) · [Application entry point](../main/main.cpp)

## Fields and storage

Each field has a typed key in the `oneopenair` NVS namespace. The table uses
firmware field names. Fourteen match the shared local API v1 vocabulary.
`display_compensated_values`, `extended_pm_measures`, and `offline_mode` are
product-local. The update interface is C++ only in this firmware. A local HTTP
endpoint and cloud configuration transport are future integrations.
[v1 configuration catalog](../../../docs/local_http_api.md#read-configuration)

| Field | NVS key | Default | Accepted values |
|---|---|---|---|
| `country` | `ctry` | `TH` | Two ASCII letters, either case |
| `temperature_unit` | `tu` | Celsius | Celsius (0), Fahrenheit (1) |
| `pm_standard` | `pms` | `ugm3` | µg/m³ (0), US AQI (1) |
| `display_brightness` | `db` | 100 | 0–100% frontlight brightness |
| `display_compensated_values` | `dcv` | false | Boolean |
| `led_mode` | `lm` | CO₂ | CO₂ (0), PM (1), IAQS (2), off (3) |
| `led_bar_brightness` | `lbb` | 100 | 0–100% |
| `co2_abc_days` | `cad` | 8 | 0 disables automatic baseline calibration, otherwise 1–200 days |
| `tvoc_learning_offset` | `tlo` | 12 | 1–1000 hours |
| `nox_learning_offset` | `nlo` | 12 | 1–1000 hours |
| `extended_pm_measures` | `epm` | false | Boolean |
| `offline_mode` | `offl` | false | Boolean, set through `set_offline_mode()` |
| `cloud_connection` | `ce` | true | Boolean, set through `set_cloud_connection()` |
| `post_data_to_cloud` | `pdc` | true | Boolean, permits measurement uploads |
| `configuration_control` | `cc` | Both | Cloud (0), Local (1), Both (2) |
| `http_domain` | `hd` | Empty string | Up to 255 bytes, excluding embedded NUL |
| `mqtt_broker_url` | `mbu` | Empty string | Up to 255 bytes, excluding embedded NUL |

The three connectivity preferences are stored independently. For example,
turning cloud connectivity back on preserves a disabled upload preference.
Network service integration will apply those preferences. The current startup
consumer is the display frontlight. [Display behavior](display.md#frontlight)

## Boot restore and diagnostics

`load()` starts from defaults and reads each key independently. A missing
key, invalid value, or failed read leaves that field at its default. Other
valid keys are still restored. Loading performs no writes. An empty store
returns `NOT_FOUND`; a backend read error returns `ERROR` and the application
logs a warning before continuing startup.

At the end of every load, `OneOpenAirSettings` logs the effective values,
including defaults. Enum fields appear as the integers in the table. Endpoint
strings containing `@`, `?`, or `#` appear as `<redacted>`.
[Persistence and logging](../main/ooa_settings.cpp)

## Updating settings

On the main task, copy `settings.data()`, edit the desired fields, and pass
the complete target to `update()` with the request source. This example
requests 40% brightness from a local caller.

```cpp
SettingsData target = settings.data();
target.display_brightness = 40;
const auto result = settings.update(SettingsSource::Local, target);
```

An identical target returns `Unchanged` before checking ownership or touching
storage. For a changed target, the current control mode and the fields that
differ determine whether the whole request is allowed.

| Current control | Local changes | Cloud changes |
|---|---|---|
| Both | Accepted | Accepted for cloud-writable fields |
| Local | Accepted | Rejected |
| Cloud | Accepted if the same request restores control to Local or Both | Accepted for cloud-writable fields |

Only a local request can change `configuration_control`, `http_domain`, or
`post_data_to_cloud`. Both sources must use the existing values for the two
device-managed fields, `offline_mode` and `cloud_connection`. Their dedicated
setters operate independently of control mode. All other fields follow the
source rules in the table.

A disallowed change returns `Forbidden`. An allowed request with an invalid
value returns `Invalid`. Both outcomes leave storage and active values intact.
A valid update writes the changed keys, commits once, and then makes the
target active and returns `Applied`. Callers read the active values through
`settings.data()`. Applying a runtime change to a service is a separate
caller responsibility. [Settings implementation](../main/ooa_settings.cpp)

## Reset and storage failures

`settings.reset()` takes no source and works in every control mode. It writes
all 17 defaults and commits once, even when the active values already equal
the defaults. This also repairs stored values that fell back to defaults at
boot. Its scope is the fields in `SettingsData`. It performs no reboot or Wi-Fi credential removal.

A failed write or commit returns `StorageError` and keeps the previous
in-memory configuration. Since individual key writes can take effect before
commit, the firmware attempts to restore the previous values. A second
storage failure is logged and may leave partially written values in NVS.
[Reset and failure tests](../tests/ooa_settings.tests.cpp)

## Checking persistence on hardware

On a ONE Gen 10 development unit with Local or Both control, use a test
build to submit a local
brightness change after `load()` and before orchestrator startup. Record the
original brightness and select a different value, such as 40%. Confirm that
`update()` returns `Applied`. Then boot the ordinary firmware with the same
NVS partition intact. The second boot must load the value without running
the test write again.

Check the `OneOpenAirSettings` boot log for `display_brightness=40` (or the
chosen value). At 40% brightness, a scope on GPIO3 should show about 6%
duty at 5 kHz. Restore the original
brightness using the same procedure. The host suite covers restore, validation,
ownership, writes, reset, and error recovery using a fake store. The physical
reboot check verifies the ESP32-C5 NVS path. [Host test commands](../README.md#build-and-test)

# airgradient-touch

The Microchip CAP1133 and CAP1203 drivers expose three capacitive touch
channels through the shared `CapTouchSensor` interface.

## Status

`Stable`.

## Scope

This component owns:

- I2C device registration and identity verification (product /
  manufacturer ID)
- device configuration: sensitivity, per-channel thresholds, enabled
  channels, interrupt channel mask
- touch status reads (which channels are currently touched)
- noise flag reads (optional capability)
- manual recalibration trigger (optional capability)
- interrupt acknowledgement through `CapTouchSensor::clear_interrupt()`
- optional hardware linking of the three CAP1133 LEDs to their touch pads

This component does not own:

- debounce, short-press, long-press, or chord detection
- product-level touch policy

## Directory Layout

```text
components/airgradient-touch/
  hal/
  drivers/
  CMakeLists.txt
  README.md
```

- `hal/` — `TouchChannel` flags, `TouchData` struct, `CapTouchSensor`
  abstract interface with feature-check methods
- `drivers/` — [CAP1133](drivers/cap1133.h) and [CAP1203](drivers/cap1203.h) concrete drivers

## Public Includes

```cpp
#include "cap_touch_sensor.h"
#include "cap1133.h"
#include "cap1203.h"
```

## Design

Both controllers default to I2C address `0x28`. To select a driver at runtime,
read the product ID at register `0xFD`. CAP1133 returns `0x54` and CAP1203
returns `0x6D`. Each driver's `init()` verifies the product and manufacturer IDs.

The caller owns the I2C bus and keeps it alive for the driver's lifetime.
Each driver owns its device handle and releases it on destruction. Services
can borrow a `CapTouchSensor &` to read pads and acknowledge interrupts.
Read and process the latched state in task context, then call
`clear_interrupt()` to acknowledge it.

### Driver Capabilities

| Capability | CAP1133 | CAP1203 |
|---|---|---|
| Pad state and per-channel noise | `read()` | `read()` |
| Calibration | Recalibrates all pads during initialization | `calibrate(mask)` triggers recalibration |
| Sleep control | `set_sleep()` returns `false` | `set_sleep()` sets and verifies the power mode |
| Pad LED feedback | `enable_pad_leds()` | No LED outputs |

After a successful CAP1133 initialization, call `enable_pad_leds()` to link
each LED to its corresponding pad. The controller drives each LED on at rest
and off while touched. Check the return value to detect an LED setup failure.

## Usage

```cpp
bool service_touch(CapTouchSensor &touch) {
    TouchData data{};
    if (!touch.read(data)) {
        return false;
    }
    // Process data.touched and data.noise before acknowledging the interrupt.
    return touch.clear_interrupt();
}
```

## Dependencies

- `esp_driver_i2c` (private) — I2C master driver

## Tests

This component does not currently own host tests. Touch-dependent
behavior is exercised at the product level via a mocked
`CapTouchSensor &`.

## Notes

### CAP1203 Register Map

| Constant | Address | Description |
|---|---|---|
| `REG_MAIN_CONTROL` | `0x00` | INT bit (bit 0) |
| `REG_GENERAL_STATUS` | `0x02` | Touch event latch |
| `REG_SENSOR_INPUT_STATUS` | `0x03` | Per-channel touch flags |
| `REG_NOISE_FLAG_STATUS` | `0x0A` | Per-channel noise flags |
| `REG_SENSITIVITY_CONTROL` | `0x1F` | delta_sense \[7:4\], base_shift \[3:0\] |
| `REG_SENSOR_INPUT_ENABLE` | `0x21` | Channel enable mask |
| `REG_CALIBRATION_ACTIVATE` | `0x26` | Recalibration trigger mask |
| `REG_INTERRUPT_ENABLE` | `0x27` | Per-channel interrupt mask |
| `REG_REPEAT_RATE_ENABLE` | `0x28` | Per-channel repeat-rate enable mask |
| `REG_THRESHOLD_CH1–3` | `0x30–0x32` | Per-channel threshold (0–127) |
| `REG_PRODUCT_ID` | `0xFD` | Expected: `0x6D` |
| `REG_MANUFACTURER_ID` | `0xFE` | Expected: `0x5D` |
| `REG_REVISION` | `0xFF` | Logged at init, not validated |

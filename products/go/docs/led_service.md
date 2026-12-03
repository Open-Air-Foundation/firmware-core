# LED Service

Product-specific LED service for AirGradient Go. Drives the LP5036
36-channel I2C LED controller on the mobile-display sub-PCB through an
adaptive render loop. The service manages two independent LED groups
(back indicator and touch feedback) and supports time-evolving
effects such as blink, breathe, fade, chase, and sequenced animations.

## Files

| File | Purpose |
|---|---|
| [`products/go/main/led/go_led_types.h`](../main/led/go_led_types.h) | Public types: `LedBrightness`, `TouchLedIntensity`, `TouchPad`, `BackStep`, `BackAnimation` |
| [`products/go/main/led/go_led_hal.h`](../main/led/go_led_hal.h) | Abstract `LedDriver` interface |
| [`products/go/main/led/go_led_driver.h`](../main/led/go_led_driver.h) | `LP5036` concrete driver declaration |
| [`products/go/main/led/go_led_driver.cpp`](../main/led/go_led_driver.cpp) | LP5036 I2C implementation |
| [`products/go/main/led/go_led.h`](../main/led/go_led.h) | `LedService` class declaration |
| [`products/go/main/led/go_led.cpp`](../main/led/go_led.cpp) | Service implementation (effect engine, render loop, touch flash) |
| [`products/go/tests/go_led.tests.cpp`](../tests/go_led.tests.cpp) | Host tests with mocked `LedDriver` |

## Dependencies

| Dependency | Source | Usage |
|---|---|---|
| `LedDriver` | `go_led_hal.h` | Abstract driver surface mocked in tests |
| `LP5036` | `go_led_driver.h` | Concrete I2C driver for hardware builds |
| `RTOS` | `airgradient-common` (`rtos.h`) | Queue, task, time for the adaptive render loop |
| `air_quality`, `Rgb` | `airgradient-common` (`air_quality.h`, `rgb.h`) | Shared AQI/CO2 classification and unscaled RGB colors |

## Public API

### Config

| Field | Type | Default | Purpose |
|---|---|---|---|
| `driver` | `LedDriver*` | `nullptr` | Driver instance; `nullptr` = inert mode |
| `task_stack_size` | `uint16_t` | 2048 | Worker task stack depth |
| `task_priority` | `uint8_t` | 3 | Worker task RTOS priority |
| `queue_depth` | `uint8_t` | 8 | Command queue capacity |
| `touch_flash_ms` | `uint32_t` | 120 | Touch flash duration |
| `frame_interval_ms` | `uint32_t` | 30 | Frame tick interval (~33 fps) |
| `back_channels` / `back_channel_count` | Array / `uint8_t` | Zero-filled / `0` | Up to five populated RGB groups, in animation order |
| `touch_channels` / `touch_channel_count` | Array / `uint8_t` | Zero-filled / `0` | Up to three RGB groups in Select/Left/Right order; zero disables output |

### Lifecycle

| Method | Returns | Purpose |
|---|---|---|
| `init(preserve_output = false)` | `bool` | Init driver, create queue; optionally retain controller output after deep sleep. Cached: second call returns first result. |
| `start()` | `bool` | Spawn worker task. Idempotent. |

### Output Contracts

Back commands select a static color or a timed effect. Indicator helpers map
valid PM2.5 or CO2 readings to colors; brightness scales physical output without
losing logical state. See the [effect engine](#back-effect-engine) and
[sequence ordering](#sequence-ordering) before mixing steady updates and overlays.

Touch commands select a transient pad flash or steady illumination of all mapped
pads. V2 has no touch LEDs, so those commands are inert. Commands are copied into
a bounded queue and return without waiting for rendering or confirming I2C
success. The borrowed driver must outlive the service.

See [`go_led.h`](../main/led/go_led.h) for full signatures and
[`go_led_types.h`](../main/led/go_led_types.h) for animation types.

## LED Groups and Channel Map

The board supplies both layouts. Each number is a blue-channel base; green
and red use the next two LP5036 outputs.

| Board | Back Channels | Touch Channels (Select / Left / Right) |
|---|---|---|
| V1 | `6, 12, 15, 18, 24` | `27, 3, 0` |
| V2 | `0, 3, 6, 9` | None |

V2's four RGB LEDs all belong to the back group. Touch LED commands do not
enqueue work or write outputs on V2. Chase rendering and duration use the
configured count (`count × step_ms`). V2 uses LED1–LED4 order; physical animation
order still requires hardware confirmation.

V1 wiring:

| Logical LED | LP5036 Channel(s) | Group |
|---|---|---|
| LED1 | OUT0/1/2 (B/G/R) | Touch Right |
| LED2 | OUT3/4/5 | Touch Left |
| LED3 | OUT6/7/8 | Back (index 0) |
| LED5 | OUT12/13/14 | Back (index 1) |
| LED6 | OUT15/16/17 | Back (index 2) |
| LED7 | OUT18/19/20 | Back (index 3) |
| LED9 | OUT24/25/26 | Back (index 4) |
| LED10 | OUT27/28/29 | Touch Select |

LED8 (OUT21/22/23) is reserved for a future follow-up.

## Brightness and PWM Tables

### Back Scale

| `LedBrightness` | Scale Factor |
|---|---:|
| Off | 0 |
| Dim | 64 |
| Mid | 128 |
| Bright | 255 |

Output per channel: `(effect_value * scale) / 255`.

### Touch PWM

| `TouchLedIntensity` | PWM |
|---|---:|
| Off | 0 |
| Dim | 64 |
| Bright | 255 |

## Behavior

### Selected Indicator

`LED Indicator` selects AQI (default) or CO2, independently of `LED Brightness`.
The orchestrator uses corrected PM2.5 for AQI and the unchanged CO2 reading for
CO2. Selecting a source immediately uses its latest reading; invalid or missing
data turns the back LEDs off, without falling back to the other source. There
is no hysteresis. PM Display units do not affect either indicator.

Diagnostic and melody overrides restore the selected indicator afterward.
Brightness Off preserves the selection and logical color for later use.

Button wake and timer-wake promotion preserve the controller's back output:
driver initialization skips the output-register clear, and the orchestrator
loads the brightness preference with `back_restore_brightness()`.
Startup does not calculate or restore a logical indicator color. The next
measurement updates the indicator normally. An explicit brightness change uses
the latest cached reading to establish the selected color before applying the
new brightness, including before the first wake measurement. This assumes the
LED controller remains powered through deep sleep. Cold boot still clears every
channel and retains its startup animation.

Interactive [shutdown](orchestrator.md#shutdownreason) queues a back-LED off
command when brightness is enabled, before its settle delay and transition to
charging-only mode or power-off.

### Composite LED Test

The orchestrator provides a blocking diagnostic that exercises every mapped
LED group. Back LEDs show red, green, and blue for one second each: five on V1,
four on V2. V1's three touch LEDs remain bright during the test. After three
seconds, the orchestrator restores the configured group levels and the latest
valid selected indicator color, or clears the back LEDs when its reading is invalid.

The delay blocks only the orchestrator task; the LED worker continues rendering
the back sequence. Requests are ignored while an interactive hardware-test
screen owns the LEDs.

### Adaptive Render Loop

The worker task uses an adaptive queue timeout:

- **Back animation active:** tick at `frame_interval_ms` (~33 fps).
- **Touch off-edge pending:** wake at the deadline.
- **All static:** block on queue indefinitely (zero CPU).

Each group has an independent dirty flag. The back renderer caches its last
successful uniform physical output and skips the full group when the effective
RGB value has not changed. Logical indicator and effect state therefore remain
current while back brightness is Off without repeatedly writing zero over I2C.
Enabling brightness renders the latest logical state. Chase frames remain
per-LED and invalidate the uniform cache.

Dirty flags are cleared after each render pass. A failed uniform write clears
the output cache, but it is not retried until another state change requests a
render.

### Back Effect Engine

The back LED group supports time-evolving effects through a tagged-union
state machine. No virtual dispatch, no heap allocation.

Effects:

- **Off / Solid**: Static. Worker sleeps.
- **Blink**: First half on, second half off. Looping.
- **Breathe**: Cosine waveform `(1 + cos(2*pi*t/period)) / 2`. Starts
  at 100%. Looping.
- **Fade**: Linear interpolation from captured `fade_from` to target.
  One-shot; transitions to Solid on completion.
- **Chase**: Sequential per-LED fill. One-shot; transitions to Solid on
  completion.
- **Sequence**: Ordered chain of sub-effects (up to 6 steps). Each step
  runs to completion, then the next starts. When done, auto-restore
  fires (see below).

### Auto-Restore

Sequences are transient overlays. When `back_play()` is called, the
worker saves the current back effect if it is static. When the sequence
completes:

- **Saved effect exists**: restore it.
- **No saved effect** (previous was non-static): hold final frame.

Rules:

- Direct primitive calls (`back_solid`, `back_off`, `back_update_aqi`,
  `back_update_co2`, etc.) **clear** the saved effect.
- `back_set_brightness()` does **not** clear it.
- A new `back_play()` during an active sequence **keeps** the original
  saved effect.

### Sequence Ordering

Transient animations (`back_animate`, `back_play`) must be called
**after** steady-state updates (`back_update_aqi`, `back_solid`, etc.),
not before. A direct primitive call replaces any active sequence and
clears the saved effect, which cancels a preceding animation before it
can render.

Correct ordering:

```cpp
led.back_update_aqi(pm25);            // set steady-state AQI color
led.back_animate(BackAnimation::Boot); // overlay plays, auto-restores to AQI color
```

Wrong ordering:

```cpp
led.back_animate(BackAnimation::Boot); // starts sequence, saves current state
led.back_update_aqi(pm25);            // kills sequence immediately, clears saved state
```

### Zero Timing Parameters

| Call | `param_ms = 0` |
|---|---|
| `back_blink(color, 0)` | Treated as `back_solid(color)` |
| `back_breathe(color, 0)` | Treated as `back_solid(color)` |
| `back_fade_to(color, 0)` | Immediate snap to target |
| `back_chase(color, 0)` | All configured back LEDs immediately lit |

### Touch Flash

- `touch_flash(pad)` turns off the previous pad (if any), writes white
  to the new pad, schedules off-edge at `now + touch_flash_ms`.
- A new flash before the off-edge preempts: old pad off, new pad on.
- `TouchLedIntensity::Off` suppresses all flashes immediately without driver
  writes or an off-edge wake.

### Touch Steady (All Pads)

- `touch_set_all(true)` lights all three touch pads white at the current
  intensity with no off-edge; they hold until `touch_set_all(false)`.
- Independent of the flash path (`_touch_steady` render gate), so it does
  not interfere with `touch_flash()`. Used by the V1 hardware peripheral test
  so an operator can visually confirm the touch LEDs.

### V1 Input Source to Touch Pad Mapping

| `InputSource` | `TouchPad` | Physical LED |
|---|---|---|
| `TouchEnter` | `Select` | LED10 (OUT27/28/29) |
| `TouchUp` | `Left` | LED2 (OUT3/4/5) |
| `TouchDown` | `Right` | LED1 (OUT0/1/2) |

## AQI Color Map

`back_update_aqi(pm25)` resolves color using
`air_quality::pm25_to_us_aqi()`, `air_quality::us_aqi_to_category()`, and
`air_quality::category_to_rgb()`.

| AQI Range | Category | RGB |
|---:|---|---|
| 0..50 | Good | 0, 255, 0 |
| 51..100 | Moderate | 255, 255, 0 |
| 101..150 | Unhealthy for Sensitive Groups | 255, 128, 0 |
| 151..200 | Unhealthy | 255, 0, 0 |
| 201..300 | Very Unhealthy | 128, 0, 128 |
| 301..500 | Hazardous | 139, 69, 19 |
| Invalid | n/a | `back_clear_aqi()` sends Off |

## CO2 Color Map

`back_update_co2(ppm)` uses `air_quality::co2_to_category()` and
`air_quality::category_to_rgb()`. These are CO2 categories, not US AQI values.

| CO2 (ppm) | Category | Color | RGB |
|---|---|---|---|
| 0–800 | Excellent | Green | 0, 255, 0 |
| 801–1000 | Acceptable | Yellow | 255, 255, 0 |
| 1001–1500 | Not Ideal | Orange | 255, 128, 0 |
| 1501–2000 | To Be Avoided | Red | 255, 0, 0 |
| 2001–3000 | Unhealthy | Purple | 128, 0, 128 |
| 3001–10000 | Very Unhealthy | Brown | 139, 69, 19 |

`CO2Data::is_valid()` accepts 0–10000 ppm. Values outside that range turn the
indicator off. RGB values above are unscaled; brightness applies afterward.

## Predefined Animations

### `BackAnimation::Boot`

White chase fill (100 ms per LED) followed by white hold (400 ms).
Played by `GoApp::run_interactive()` on `WakeCause::PowerOn` before
display init, so it fires immediately on power-on. Auto-restores to Off;
the orchestrator sets the selected indicator when the first measurement arrives.

## Persistence

The orchestrator applies indicator and brightness preferences at boot and after
successful settings activation. [Settings](settings.md#display-and-feedback)
owns defaults, NVS keys, and validation. The
[BLE client reference](../go_ble_client.md#72-write-set-config) owns wire names
and error responses. `LedService` itself does not read or write configuration.

## Inert Mode

When `Config::driver == nullptr`:

- `init()` and `start()` return `true` without creating queue or task.
- All public methods return immediately without enqueuing.
- `pump_for_test()` is a no-op.

## Edge Cases / Errors

- **Invalid counts**: initialization rejects counts beyond the channel arrays.
- **Driver errors**: Failed I2C writes are logged (edge-triggered:
  first failure WARN, first recovery INFO) and not retried. The dirty
  flag is cleared unconditionally to avoid busy-looping on a faulty bus.
- **Queue full**: The command is dropped silently without replay. A later call
  updates only the state addressed by that command.
- **Mutators before init/start**: All are no-ops. No crash, no queue
  access.
- **Fade from Chase**: `_last_rendered_back` stores the chase base color
  (uniform), so fading from an active chase may produce a visible jump
  for partially-lit LEDs. Acceptable because chase typically completes
  before a fade begins.

## Verification

Under `TEST_HOST`, the service uses the host RTOS queue implementation and
exposes `pump_for_test(now_ms)` to drain commands and render at a supplied time.
Tests mock `LedDriver` and use friend access for internal timeout checks.
The LP5036 `.cpp` is not linked into host tests.

See [`go_led.tests.cpp`](../tests/go_led.tests.cpp) and the
[host-test workflow](../../../tests/README.md). These tests cover effect timing,
restoration, board channel maps, and write suppression; physical color,
brightness, and LED order still need device verification.

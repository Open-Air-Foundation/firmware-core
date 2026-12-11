# Display and UI

The Gen 10 diagnostic screen shows the latest published averages for CO₂,
PM1, PM2.5, PM10, raw VOC and NOx, temperature, humidity, and pressure.
Each field shows `--` until its first valid average and returns to `--`
when the producer reports it as unavailable. [Sensor producer](sensor_producer.md)

## From Readings to Pixels

1. At startup and after each sensor event, the orchestrator passes its
   latest readings to `UIManager::build_values()`. The UI manager selects
   `Screen::Diagnostic` and returns a `DisplayValues` snapshot by value.
   [UI manager](../main/ui/ooa_ui_manager.cpp) · [Snapshot](../main/display/ooa_display_values.h)
2. The orchestrator submits the snapshot to `DisplayService::update()`.
   The worker copies the latest pending snapshot under a mutex, then releases
   the mutex before drawing. Updates received during a transfer are eligible
   for the next frame. [Display service](../main/display/ooa_display_service.cpp)
3. The worker clears its framebuffer and calls `draw_diagnostic_screen()`.
   This function borrows the u8g2 renderer and draws the labels, units and
   values. The service configures the 250 × 122 landscape orientation and
   passes the complete frame to the SSD1680 for a full refresh.
   [Diagnostic layout](../main/display/screens/ooa_diagnostic_screen.cpp) ·
   [Panel interface and driver](../../../components/airgradient-display/README.md)

The first snapshot is eligible for immediate refresh. After a refresh
finishes, the worker waits at least 10 s before issuing another. Sensor
updates during that interval share the next frame. A failed refresh is
logged and retried after the same interval using the latest snapshot.

## Frontlight

The board initializes the frontlight at 0% duty. At startup the
orchestrator applies the saved `display_brightness`, which defaults to 100%.
[Persistent settings](settings.md)

`set_frontlight_brightness(percent)` accepts 0–100. The driver maps this
range linearly to 0–15% duty on GPIO3 using active-high PWM at 5 kHz.
Zero turns the light off. At 100% brightness, the output uses 153 of 1024
ticks per period (14.94% duty). Brightness changes take effect independently
of panel refresh. An unavailable frontlight, an out-of-range value, or a failed write
returns `false`. A frontlight initialization failure still allows the panel
to start. [LEDC frontlight](../main/display/ooa_ledc_frontlight.cpp)

[Display service tests](../tests/ooa_display_service.tests.cpp) cover layout,
refresh batching, failure recovery, and independent brightness control.
[UI manager tests](../tests/ooa_ui_manager.tests.cpp) check that each
diagnostic snapshot preserves its own copy of the readings.

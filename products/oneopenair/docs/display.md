# Display and UI

The Gen 10 diagnostic screen shows the latest published averages for CO₂,
PM1, PM2.5, PM10, raw VOC and NOx, temperature, humidity, and pressure.
Each field shows `--` until its first valid average and returns to `--`
when the producer reports it as unavailable. [Sensor producer](sensor_producer.md)

## From Readings to Pixels

1. At startup and after each sensor event, the orchestrator passes its
   latest readings to `UIManager::build_update()`. The UI manager selects
   `Screen::Diagnostic` and returns a `DisplayUpdate` by value: the
   `DisplayValues` snapshot of what to draw and the `RefreshRequest` of how
   and when to draw it.
   [UI manager](../main/ui/ooa_ui_manager.cpp) · [Display types](../main/display/ooa_display_types.h)
2. The orchestrator submits the update to `DisplayService::update()`.
   The worker copies the latest pending snapshot under a mutex, then releases
   the mutex before drawing. Updates received during a transfer are eligible
   for the next frame. [Display service](../main/display/ooa_display_service.cpp)
3. The worker clears its framebuffer and calls `draw_diagnostic_screen()`.
   This function borrows the u8g2 renderer and draws the labels, units and
   values. The service configures the 250 × 122 landscape orientation and
   passes the complete frame to the SSD1680 with the snapshot's refresh.
   [Diagnostic layout](../main/display/screens/ooa_diagnostic_screen.cpp) ·
   [Panel interface and driver](../../../components/airgradient-display/README.md)

## Refresh Policy

`RefreshPolicy` decides when the worker draws and which refresh it uses.
It has no hardware or RTOS calls; the display service calls it under its
mutex. [Refresh policy](../main/display/ooa_refresh_policy.h)

Each update requests a refresh: partial (differential, no flash), fast (one
flash) or full (clears afterimages). Sensor updates ask for partial and are
drawn at most every 5 s; updates during that interval share the next
frame. An immediate request skips the wait. Requests merged before the
worker draws keep the strongest refresh of their kind, and an immediate
request keeps its own refresh even when an interval update is pending.

The policy makes a refresh full for the first image, after a failed
refresh, and when 3 minutes have passed since the last full one, which
clears afterimages. A failed
refresh is logged and retried after the interval using the latest snapshot.
A partial refresh sends the whole frame as its region.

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
refresh batching, refresh modes, failure recovery, and independent brightness control.
[Refresh policy tests](../tests/ooa_refresh_policy.tests.cpp) cover the interval,
merging, immediate requests, and when a refresh becomes full.
[UI manager tests](../tests/ooa_ui_manager.tests.cpp) check that each
diagnostic snapshot preserves its own copy of the readings.

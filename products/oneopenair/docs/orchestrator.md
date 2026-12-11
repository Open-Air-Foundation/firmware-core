# Orchestrator

The orchestrator runs on the ESP-IDF main task. It owns the latest readings
and the UI manager, and borrows the application event queue, services,
watchdog timer, and a read-only settings reference for the lifetime of the loop. [Interface](../main/ooa_orchestrator.h)
· [Implementation](../main/ooa_orchestrator.cpp)

## Startup

Before `start()`, the entry point passes the board's device details with
`set_device_info()`; the UI manager shows them on the System view.
[Display and UI](display.md)

`start()` reads `display_brightness` from the restored settings, applies it
to the frontlight, and starts the display service. If display startup succeeds,
it submits an initial snapshot. It then starts the LED service, touch service,
and sensor producer, in that order. A worker
startup failure is logged. The entry point still calls `run()` so the
available services can continue. [Persistent settings](settings.md) ·
[Application entry point](../main/main.cpp)

## Event Handling

`process_next_event()` passes each event to its handler,
`handle_sensor_data()` or `handle_touch()`.

- **`SensorDataReady`.** The orchestrator stores the producer’s averaged
  fields for the tagged sensor. A CO₂ event replaces the previous CO₂
  value, including when the producer publishes it as unavailable. A gas
  event logs both averaged raw signals and both averaged indices.
  The orchestrator adds the event to the UI manager's trend history, asks
  the UI manager to build a snapshot from those readings and submits it to
  the display service. During bring-up,
  each sensor event also requests the green `WifiConnected` LED indication.
  [Sensor producer](sensor_producer.md) · [Display and UI](display.md) · [RGB bar](led.md)
- **`TouchChanged`.** The orchestrator logs the named pad and its action,
  then passes the event to the UI manager. When the input changes the view,
  it submits a new snapshot to the display service.
  The touch service has already translated the physical channel into a pad
  before the event reaches the queue.
  [Touch service](touch.md) · [Touch input](display.md#touch-input)

## Watchdog Timing

`process_next_event()` waits for one event with a timeout equal to the time
remaining until the next watchdog feed. It checks the timer after every
receive, whether it handled an event or the wait timed out. This keeps the
watchdog serviced both when the queue is idle and when events arrive
continuously. The timer callback on the board pulses the hardware.
[Event loop tests](../tests/ooa_orchestrator.tests.cpp) · [Board](board.md)

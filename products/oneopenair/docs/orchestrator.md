# Orchestrator

The orchestrator runs on the ESP-IDF main task. It owns the latest readings
and the UI manager, and borrows the application event queue, services, and
watchdog timer for the lifetime of the loop. [Interface](../main/ooa_orchestrator.h)
· [Implementation](../main/ooa_orchestrator.cpp)

## Startup

`start()` requests 10% frontlight brightness, starts the display service,
and submits an initial snapshot if startup succeeds. It then starts the LED
service, the touch service, and the sensor producer, in that order. A worker
startup failure is logged. The entry point still calls `run()` so the
available services can continue. [Application entry point](../main/main.cpp)

## Event Handling

- **`SensorDataReady`.** The sensor tag selects which fields in the latest
  readings to replace and log. For example, a CO₂ event updates CO₂ while
  preserving the last PM reading. An invalid CO₂ reading also replaces the
  previous value. The orchestrator asks the UI manager to build a snapshot
  from those readings and submits it to the display service. During bring-up,
  each sensor event also requests the green `WifiConnected` LED indication.
  [Display and UI](display.md) · [RGB bar](led.md)
- **`TouchChanged`.** The orchestrator logs the named pad and whether it was
  pressed or released, then passes the transition to the UI manager. When the
  resulting input changes what is shown, it submits a new snapshot to the
  display service. The touch service has already translated the physical
  channel into a pad before the event reaches the queue.
  [Touch service](touch.md) · [Touch input](display.md#touch-input)

## Watchdog Timing

`process_next_event()` waits for one event with a timeout equal to the time
remaining until the next watchdog feed. It checks the timer after every
receive, whether it handled an event or the wait timed out. This keeps the
watchdog serviced both when the queue is idle and when events arrive
continuously. The timer callback on the board pulses the hardware.
[Event loop tests](../tests/ooa_orchestrator.tests.cpp) · [Board](board.md)

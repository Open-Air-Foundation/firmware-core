# Touch Service

`TouchService` converts CAP1133 channel changes into `TouchChanged` events.
On Gen 10, the board maps channels 1, 2, and 3 to **Left**, **Select**, and
**Right**, respectively. Each event names the pad and its action:
`Pressed` when touched, then `ShortPress` when released within
`LONG_PRESS_MS` (1 s). A pad still held after `LONG_PRESS_MS` reports
`LongPress` at that moment, once, and its release reports nothing. A
release first seen after `LONG_PRESS_MS`, for example after a missed wake,
reports `LongPress`. The
orchestrator logs each pad name with its action and passes the event to the
UI manager.
[Board mapping](../main/board/ooa_board.cpp) ·
[Event dispatch](../main/ooa_orchestrator.cpp) · [Touch input](display.md#touch-input)

## Interrupt Handling

A falling edge on GPIO25 wakes the touch worker through a single-slot
signal queue. The interrupt handler only posts the wake signal. The worker
reads the controller over I²C, filters channels flagged as noisy, and sends
one application event per changed pad. It samples once at startup to handle
an interrupt that was already asserted.

After publishing the changes, the worker acknowledges the interrupt and
reads again to catch a release that occurred during a short tap. It records
each transition as reported only after the application queue accepts it.
A failed read, a full queue, or an interrupt line that stays low leads to
another attempt within the 100 ms retry wait. While a pad is held, the
worker also wakes when its long-press time is reached. With an idle
controller and no pad held the worker waits indefinitely for the next
interrupt.
[Touch service](../main/touch/ooa_touch_service.cpp) ·
[Touch service tests](../tests/ooa_touch_service.tests.cpp)

## Pad LEDs

At bring-up the board enables the CAP1133’s hardware link between each pad
and its LED. The LEDs are lit at rest and go dark while touched. The
controller drives this feedback directly. If LED configuration fails, the
board logs the failure and keeps the initialized touch sensor available for
input. [CAP1133 driver](../../../components/airgradient-touch/README.md)

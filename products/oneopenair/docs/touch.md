# Touch Service

`TouchService` converts CAP1133 channel changes into `TouchChanged` events.
On Gen 10, the board maps channels 1, 2, and 3 to **Left**, **Select**, and
**Right**, respectively. The orchestrator logs each pad name with
`pressed` or `released` and passes the transition to the UI manager.
[Board mapping](../main/board/ooa_board.cpp) ·
[Event dispatch](../main/ooa_orchestrator.cpp)

The UI manager turns transitions into UI inputs: **Left** and **Right** act
when pressed, **Select** when released, as a select after a short touch or a
hold after 1 s or longer. The UI model applies the input to the screen state,
and the orchestrator submits a new display snapshot when the input changes
what is shown. [UI manager](../main/ui/ooa_ui_manager.cpp) ·
[UI model](../main/ui/ooa_ui_model.h)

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
another attempt within the 100 ms retry wait. With an idle controller the
worker waits indefinitely for the next interrupt.
[Touch service](../main/touch/ooa_touch_service.cpp) ·
[Touch service tests](../tests/ooa_touch_service.tests.cpp)

## Pad LEDs

At bring-up the board enables the CAP1133’s hardware link between each pad
and its LED. The LEDs are lit at rest and go dark while touched. The
controller drives this feedback directly. If LED configuration fails, the
board logs the failure and keeps the initialized touch sensor available for
input. [CAP1133 driver](../../../components/airgradient-touch/README.md)

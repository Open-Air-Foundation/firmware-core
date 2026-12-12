# AirGradient OneOpenAir Architecture

OneOpenAir shares its application logic across models. The board selects
the hardware at startup. During operation, producers publish typed events
and the orchestrator coordinates how services respond.

## System Structure

### Service Ownership

| Owner | What It Owns | Responsibility |
|---|---|---|
| [Application entry point](main/main.cpp) | Board, application event queue, settings, sensor producer, orchestrator | Composes the application and runs the event loop. |
| [Board](docs/board.md) | Buses, peripheral drivers, NVS settings store, display, touch and LED service instances, watchdog timer | Identifies the model, configures its wiring, and lends initialized drivers to services. |
| [Settings](docs/settings.md) | Active settings and defaults | Restores and logs settings at boot, checks write ownership, and persists accepted changes through the board’s store. |
| [SensorProducer](main/sensor/ooa_sensor_producer.cpp) | Sampling task, per-sensor timers, averaging windows, and optional gas sampler | Reads the sensors, collects queued gas samples, and publishes each sensor’s averaged measurements. [Sensor acquisition](docs/sensor_producer.md) |
| [TouchService](main/touch/ooa_touch_service.cpp) | Touch task, interrupt handler, wake queue, last reported pad states and press times | Reads the CAP1133 and publishes each pad's press, short press on release, and long press once held 1 s. [Touch](docs/touch.md) |
| [Orchestrator](docs/orchestrator.md) | Latest readings and UI manager | Dispatches events, logs readings and touch actions, passes touch actions to the UI manager, submits display updates, requests LED indications, and services the watchdog. |
| [UIManager](main/ui/ooa_ui_manager.cpp) | UI state: current Home view, one-hour trend history and device details | Turns touch actions into UI inputs, applies them to the UI state, records published averages in the trends, and builds the display update of the current view (its values and refresh request) on the orchestrator task. [Display and UI](docs/display.md) |
| [DisplayService](main/display/ooa_display_service.cpp) | Display task, pending snapshot, u8g2 renderer, framebuffer and refresh policy | Calls the selected screen’s drawing function, drives the borrowed panel with the refresh `RefreshPolicy` chooses, and applies frontlight brightness. [Display and UI](docs/display.md) |
| [LedService](main/led/ooa_led_service.cpp) | RGB bar task and indication handling | Translates an indication into a color and writes it through the borrowed LED bar driver. [RGB bar](docs/led.md) |

## Boot and Lifecycle

1. `app_main()` constructs the board and calls `Board::init()`. The board
   checks the model identity before configuring any product pins. A supported
   board initializes its hardware and exposes the available services.
   [Board identification and initialization](docs/board.md)
2. The entry point creates the application event queue. If allocation fails,
   startup ends here. Otherwise it constructs `Settings` with the board’s
   store and loads the effective configuration before starting any workers.
   [Persistent settings](docs/settings.md)
3. The entry point constructs the sensor producer and passes the queue,
   services, and a read-only settings reference to the orchestrator, together
   with the board's device details for the System view.
   [Application entry point](main/main.cpp)
4. The orchestrator applies the restored frontlight brightness, starts the
   workers, and submits the initial screen.
   It then runs the event loop on the ESP-IDF main task.
   [Orchestrator startup](docs/orchestrator.md#startup)

## Runtime Interactions and Data Flow

```mermaid
flowchart LR
    Gas[SGP41 gas sampler] -->|Timestamped raw signals and indices| Sensor[SensorProducer]
    Sensor -->|SensorDataReady| Queue[Event queue]
    Touch[TouchService] -->|TouchChanged| Queue
    Queue --> Main[Orchestrator]
    Main -->|Readings and touch actions| Log[Serial log]
    Main -->|Latest readings and touch actions| UI[UIManager]
    UI -->|DisplayUpdate| Main
    Main -->|Submit snapshot| Display[Display worker]
    Main -->|Show indication| LED[RGB bar worker]
```

Each sensor event carries one sensor’s averaged fields by value.
The orchestrator merges them into the latest readings so the
UI can build a screen from sensors sampled at different times. The display
worker refreshes the panel asynchronously, leaving the orchestrator free to
handle touch events and feed the watchdog. [Sensor producer](docs/sensor_producer.md)
· [Event handling](docs/orchestrator.md#event-handling) · [Display and UI](docs/display.md)

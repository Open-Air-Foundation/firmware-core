# AirGradient OneOpenAir Architecture

OneOpenAir shares its application logic across models. The board selects
the hardware at startup. During operation, producers publish typed events
and the orchestrator coordinates how services respond.

## System Structure

### Service Ownership

| Owner | What It Owns | Responsibility |
|---|---|---|
| [Application entry point](main/main.cpp) | Board, application event queue, sensor producer, orchestrator | Composes the application and runs the event loop. |
| [Board](docs/board.md) | Buses, peripheral drivers, display, touch and LED service instances, watchdog timer | Identifies the model, configures its wiring, and lends initialized drivers to services. |
| [SensorProducer](main/ooa_sensor_producer.cpp) | Sampling task and per-sensor timers | Reads the board’s sensor interfaces and publishes tagged samples. [Sensor acquisition](docs/sensor_producer.md) |
| [TouchService](main/touch/ooa_touch_service.cpp) | Touch task, interrupt handler, wake queue, last reported pad states | Reads the CAP1133 and publishes pad transitions. [Touch](docs/touch.md) |
| [Orchestrator](docs/orchestrator.md) | Latest readings and UI manager | Dispatches events, logs readings and touch transitions, passes touch transitions to the UI manager, submits display snapshots, requests LED indications, and services the watchdog. |
| [UIManager](main/ui/ooa_ui_manager.cpp) | Active screen selection, UI state and middle-pad hold timing | Turns touch transitions into UI inputs, applies them to the UI state, and builds a snapshot of the selected screen and its values on the orchestrator task. [Display and UI](docs/display.md) |
| [DisplayService](main/display/ooa_display_service.cpp) | Display task, pending snapshot, u8g2 renderer, framebuffer and refresh timing | Calls the selected screen’s drawing function, drives the borrowed panel, and applies frontlight brightness. [Display and UI](docs/display.md) |
| [LedService](main/led/ooa_led_service.cpp) | RGB bar task and indication handling | Translates an indication into a color and writes it through the borrowed LED bar driver. [RGB bar](docs/led.md) |

## Boot and Lifecycle

1. `app_main()` constructs the board and calls `Board::init()`. The board
   checks the model identity before configuring any product pins. A supported
   board initializes its hardware and exposes the available services.
   [Board identification and initialization](docs/board.md)
2. The entry point creates the application event queue, constructs the sensor
   producer with the available sensor interfaces, and passes the queue and
   service references to the orchestrator. If queue creation fails, startup
   ends here. [Application entry point](main/main.cpp)
3. The orchestrator starts the workers and submits the initial screen.
   It then runs the event loop on the ESP-IDF main task.
   [Orchestrator startup](docs/orchestrator.md#startup)

## Runtime Interactions and Data Flow

```mermaid
flowchart LR
    Sensor[SensorProducer] -->|SensorDataReady| Queue[Event queue]
    Touch[TouchService] -->|TouchChanged| Queue
    Queue --> Main[Orchestrator]
    Main -->|Readings and touch transitions| Log[Serial log]
    Main -->|Latest readings and touch transitions| UI[UIManager]
    UI -->|DisplayValues| Main
    Main -->|Submit snapshot| Display[Display worker]
    Main -->|Show indication| LED[RGB bar worker]
```

Each sensor has its own sampling interval. A sensor event carries one
reading by value. The orchestrator merges it into the latest readings so the
UI can build a screen from sensors sampled at different times. The display
worker refreshes the panel asynchronously, leaving the orchestrator free to
handle touch events and feed the watchdog. [Sensor producer](docs/sensor_producer.md)
· [Event handling](docs/orchestrator.md#event-handling) · [Display and UI](docs/display.md)

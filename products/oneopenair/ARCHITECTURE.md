# AirGradient OneOpenAir Architecture

The ONE Gen 10 runs a sensor producer, an orchestrator on the ESP-IDF main
task, and an LED worker. The producer sends readings through the application
event queue. The orchestrator logs each reading and requests an LED indication
through a task notification. The product follows [Go’s service pattern](../go/ARCHITECTURE.md).

## System Structure

| Owner | Responsibility |
|---|---|
| [Board](main/board/ooa_board.h) | Owns the buses, sensor drivers, LED driver, LED service, and watchdog timer. Supplies sensor interfaces and a configured LED service to the application. |
| [Application entry point](main/main.cpp) | Initializes the board, creates the event queue, constructs the sensor producer and diagnostic consumer, then starts and runs the orchestrator. |
| [SensorProducer](main/ooa_sensor_producer.cpp) | Owns the sampling schedule. Reads each initialized sensor through its shared interface and publishes one typed event per read attempt. |
| [Orchestrator](main/ooa_orchestrator.cpp) | Starts the workers, dispatches sensor events, and feeds the external watchdog when due. |
| [DiagnosticConsumer](main/ooa_diagnostic_consumer.h) | Formats the borrowed reading for the serial log during dispatch. |
| [LedService](main/led/ooa_led_service.cpp) | Maps indications to bar output and performs the write in its own task through the [LED driver interface](main/led/ooa_led_hal.h). |

Product source and host-test filenames use the `ooa_` prefix. The ESP-IDF
entry point is `main.cpp`. Board wiring lives under `main/board/`, and the
LED interface, service, and RMT driver live under `main/led/`.

## Board Bring-Up

`Board::init()` reads byte 0 of the user-data eFuse block before configuring
product pins. Only `0xA6` selects Gen 10. A blank byte (`0x00`), Gen 9
(`0xA5`), Open Air (`0x5A`), an unknown value, or a read failure causes
the firmware to log once and park. A fitted external watchdog can reset a
parked board because it receives no DONE pulses. The planned ESP32-C3 build
will serve both Gen 9 and Open Air. [Identity selection](main/board/ooa_board_identity.h)

On Gen 10, the board initializes the watchdog, LED bar, I²C, display SPI,
and CO₂ UART, then initializes the sensor drivers. Peripheral failures allow
bring-up of the remaining hardware to continue. Pin assignments use
MCU-side signal names from the `one_gen10` namespace. [Board implementation](main/board/ooa_board.cpp)

| Connection | ESP32-C5 GPIOs | Current Use |
|---|---|---|
| External watchdog | DONE 15 | Pulse at startup, then every 60 s from the orchestrator. |
| LED bar | DATA 27 | RMT drives 11 addressable GRB pixels. |
| Sensor I²C | SDA 7, SCL 6 | I²C master with external pull-ups for the sensor bus. |
| S8/S88 CO₂ | RX 4, TX 5, BUSY 26 | The S8 driver uses LP UART0 at 9600 baud. BUSY is reserved. |
| PMS5003 | RX 12, TX 11 | UART0 at 9600 baud for the PM fallback when USB Serial/JTAG is the primary console. |
| E-ink | CLK 0, MOSI 1, CS 2, D/C 8, BUSY 9, RESET 10 | The board deselects the panel and initializes SPI2. Panel commands and rendering are pending. |
| Touch | INT 25, PWM 3 | Reserved for the touch stage. |

## Sensor Acquisition

The board tries the SPS30 on I²C first. If the bus is unavailable or SPS30
initialization fails, it tries the PMS5003 on UART0 when the console setting
permits it. Only one PM driver is selected. The SPL07-003 probe tries
addresses `0x76` and `0x77` in order. The producer borrows the initialized
drivers from the board. [Board implementation](main/board/ooa_board.cpp) · [Shared sensor interfaces and drivers](../../components/airgradient-sensors/README.md)

| Sensor | Interval | Diagnostic Output |
|---|---|---|
| S8/S88 | 4 s | CO₂ in ppm |
| SPS30 or PMS5003 | 2 s | PM1, PM2.5, and PM10 in µg/m³ |
| SGP41 | 1 s after 10 s of conditioning | Raw VOC and NOx signals |
| SHT40 | 6 s | Temperature in °C and relative humidity in percent |
| SPL07-003 | 6 s | Pressure in hPa |

Each initialized sensor has its own periodic timer. The producer task sleeps
until the next deadline and waits indefinitely if all timers are stopped.
SGP41 conditioning runs while other sensors continue sampling. If conditioning
cannot start, gas sampling stays disabled. Valid SHT40 readings update the gas
driver’s temperature and humidity compensation. [Sampling logic](main/ooa_sensor_producer.cpp) · [Periodic timer](../../components/airgradient-common/include/periodic_timer.h)

A failed read publishes the sensor’s default invalid values and the producer
tries again on its next deadline. Unsupported fields retain their individual
invalid values. Diagnostics report these readings directly, including raw gas
signals. [Measurement validity](../../components/airgradient-common/README.md#measurement-validity)

## Event and LED Data Flow

```mermaid
sequenceDiagram
    participant P as SensorProducer task
    participant Q as Event queue
    participant O as Orchestrator on main task
    participant D as DiagnosticConsumer
    participant L as LED worker
    P->>Q: Send SensorDataReady with one tagged reading
    Q-->>O: Deliver event
    O->>D: Log reading
    O->>L: Notify WifiConnected for bench check
    L->>L: Fill bar green
    O->>O: Feed watchdog if due
```

The queue holds ten events and copies each event by value. The sensor tag
selects the active payload. If the queue is full, the producer logs the drop,
leaves pending readings in place, and continues sampling. The orchestrator
waits for an event until the watchdog deadline, so it can feed the watchdog
even when the queue is idle. [Event definition](main/ooa_events.h) · [Event loop](main/ooa_orchestrator.cpp)

During bring-up, **any** dispatched sensor reading requests
`LedIndication::WifiConnected`, including a reading with invalid fields.
Green therefore indicates sensor-event delivery during this bench test.
The name is reserved for eventual Wi-Fi integration. The LED worker blocks
on a value notification, applies the latest pending indication, and logs a
failed write. With an unavailable bar or worker, indication requests have no
effect. [LED service](main/led/ooa_led_service.cpp) · [RMT driver](main/led/ooa_rmt_led_bar.cpp)

If event queue creation fails, the entry point logs the error and returns.
If LED task creation fails, the orchestrator logs it and proceeds with the
sensor producer. If sensor task creation fails, the main task still enters
the event loop and services the watchdog. [Startup handling](main/main.cpp)

## Verification

The host tests cover [identity decoding](tests/ooa_board_identity.tests.cpp),
[sampling, validity, and full-queue handling](tests/ooa_sensor_producer.tests.cpp),
[event dispatch and watchdog timing](tests/ooa_orchestrator.tests.cpp), and
[LED notifications and failure handling](tests/ooa_led_service.tests.cpp).
The [product README](README.md#build-and-test) gives the build and test commands.

On a provisioned Gen 10 board, check the following over USB Serial/JTAG:

1. Confirm the boot log identifies ONE Gen 10 and reports the expected PM
   source for the fitted hardware. Verify the UART fallback with the SPS30
   absent and the PMS5003 connected.
2. Check for readings from each fitted sensor at its sampling interval.
   For the PMS5003, a valid PM reading confirms communication with the sensor.
3. Observe the green bar after the first sensor event. This bench path has
   been exercised on Gen 10. Use the serial log to check the individual values.
4. Observe operation beyond a watchdog feed interval. With an optional
   peripheral absent, confirm the remaining sensors continue reporting.

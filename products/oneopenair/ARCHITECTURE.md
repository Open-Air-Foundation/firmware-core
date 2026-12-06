# AirGradient OneOpenAir Architecture

The ONE Generation 10 skeleton follows Go’s producer, orchestrator, and consumer
pattern. A single startup measurement exercises the path on the ESP-IDF main
task. The queue separates sample production from delivery even though both
currently run on that task. [Go architecture](../go/ARCHITECTURE.md)

## System Structure

| Owner | Responsibility |
|---|---|
| [Board](main/board/board.cpp) | Reads the eFuse identity and uses the detected model to initialize the buses and watchdog. |
| [Application entrypoint](main/main.cpp) | Owns the event queue and the lifetime of the producer, orchestrator, and diagnostic consumer. Passes service references to the orchestrator and starts it. |
| [SensorProducer](main/sensor_producer.cpp) | Builds a placeholder measurement on request and reports whether the queue accepted it. |
| [Orchestrator](main/orchestrator.cpp) | Owns the event loop. Requests the startup measurement, dispatches readings, and services the watchdog deadline. |
| [MeasurementConsumer](main/orchestrator.h) | Receives a measurement during dispatch. The temporary `DiagnosticConsumer` logs it. A future display or reporting service can implement the same interface. |

## Boot and Data Flow

```mermaid
sequenceDiagram
    participant A as app_main
    participant O as Orchestrator
    participant P as SensorProducer
    participant Q as Event queue
    participant C as DiagnosticConsumer
    A->>A: Identify board, initialize buses, create queue and services
    A->>O: Start
    O->>P: Request one measurement
    P->>Q: Enqueue SensorDataReady with sample
    A->>O: Run event loop
    O->>Q: Wait for event until watchdog deadline
    Q-->>O: Measurement payload
    O->>C: Consume sample and log placeholder CO2
    O->>O: Service watchdog if due
```

The producer sets only CO₂ to 500 ppm. Temperature, humidity, PM, and gas
index fields retain their shared invalid defaults. After dispatch, the main
task waits on the queue until the next watchdog feed. Periodic acquisition and a sampling interval are
future product decisions. [Measurement validity](../../components/airgradient-common/README.md#measurement-validity)

The queue has one slot for the one outstanding startup request. It copies
the complete event by value, so the producer can return as soon as the send
succeeds. The consumer borrows the dispatched measurement for the duration
of `consume()`. A consumer that needs the sample later must copy it.
[Event definition](main/events.h)

If queue creation fails, the entrypoint logs the error and returns. If the
startup measurement cannot be queued, the entrypoint logs the error and
starts the event loop, which can still dispatch any pending event.
[Startup handling](main/main.cpp)

## Board Bring-Up

All models share one application startup path. The entrypoint owns one concrete
`Board`. At startup the board stores the detected model and passes its pins
to the peripheral initialization functions. The Gen 10 wiring lives in the
`one_gen10` namespace. [Board implementation](main/board/board.cpp)

The first byte of the user-data eFuse block selects the board. The firmware
reads the identity before configuring product pins. Only `0xA6` enables the
Gen 10 buses. A blank byte (`0x00`), legacy Indoor (`0xA5`),
Open Air (`0x5A`), other values, and a failed read stop service startup.
On these paths the board logs the identity error once and blocks before
configuring any GPIOs or starting the watchdog timer. A
fitted external watchdog can reset the parked board because it receives no
DONE pulses.
[Identity selection](main/board/board_identity.h)

| Gen 10 Connection | ESP32-C5 GPIOs | Bring-Up Behavior |
|---|---|---|
| Sensor I²C | SDA 7, SCL 6 | Initialize the master using the board pull-ups. |
| S8/S88 CO₂ serial | RX 4, TX 5, BUSY 26 | Initialize LP UART0 at 9600 baud. |
| PMS5003 serial | RX 12, TX 11 | Initialize UART0 at 9600 baud with the USB Serial/JTAG primary console selected. |
| E-ink | CLK 0, MOSI 1, CS 2, D/C 8, BUSY 9, RESET 10 | Deselect the panel and initialize SPI2. Panel commands belong to the display stage. |
| External watchdog | DONE 15 | On supported hardware, pulse at startup and every 60 seconds from the application task. |
| Touch and LED bar | Touch INT 25, PWM 3, LED data 27 | Pins reserved for the input and LED services. |

An individual bus failure is logged and the remaining controllers are still
initialized. The readiness messages establish that the MCU controller was
configured. Sensor presence and display operation require their own driver
checks. [Pin definitions](main/board/board.cpp)

For bench verification, observe the native USB log for the raw identity
and each bus result. On a provisioned board, check that the system
continues running beyond a full external watchdog period. With a blank
board, verify the unsupported message and parked behavior.

## Hardware and Service Integration

- **Build targets.** Generation 10 uses the ESP32-C5 build. The planned
  ESP32-C3 binary will serve both ONE Generation 9 and Open Air, so choosing
  the chip at build time will still leave an indoor or outdoor board to
  identify at startup.
- **Sensor acquisition.** The shared sensor stack supplies `SensorManager`
  and drivers including S8, PMS5003, and SGP41. Once the Indoor hardware is
  confirmed, the producer can request readings through the manager and publish
  them using the existing event path. Define sampling cadence and handling of
  absent sensors at that stage. Outdoor dual-PM acquisition will also need
  a payload decision because `MeasuresBasic` carries one PM channel.
  [Sensor stack](../../components/airgradient-sensors/README.md) · [Measurement types](../../components/airgradient-common/include/measures_types.h)
- **Outputs.** The first real consumer can replace the diagnostic logger at
  application startup. If display and network reporting both need a sample,
  the orchestrator will need to deliver it to each. Slow display or network
  operations inside `consume()` would block event dispatch. Existing shared
  components provide Wi-Fi management and the cloud HTTP client.
  [Wi-Fi](../../components/airgradient-wifi/README.md) · [Cloud client](../../components/airgradient-client/README.md)

## Verification

The host suite runs the product producer and orchestrator against the shared
in-memory RTOS queue and a recording consumer. It checks that delivery occurs
only after dispatch, occurs once, and preserves unavailable fields. A second
case fills the queue first and verifies that the rejected startup request
leaves the original sample available. A simulated clock checks watchdog feeds
on an idle queue and when a reading arrives at the deadline. The ESP32-C5 build verifies target
compilation and linkage. Host tests also check identity selection, including
an unreadable or blank eFuse. Electrical verification remains a bench check.
[Orchestrator tests](tests/orchestrator.tests.cpp) · [Board identity tests](tests/board_identity.tests.cpp)

# AirGradient OneOpenAir Architecture

The ONE Generation 10 skeleton follows Go’s producer, orchestrator, and consumer
pattern. A single startup measurement exercises the path on the ESP-IDF main
task. The queue separates sample production from delivery even though both
currently run on that task. [Go architecture](../go/ARCHITECTURE.md)

## System Structure

| Owner | Responsibility |
|---|---|
| [Indoor board definition](main/board/one_indoor.h) | Supplies the model name at build time. This is the product-owned home for confirmed Indoor wiring. |
| [Application entrypoint](main/main.cpp) | Owns the event queue and the lifetime of the producer, orchestrator, and diagnostic consumer. Wires them together before requesting the first sample. |
| [SensorProducer](main/sensor_producer.cpp) | Builds a placeholder measurement on request and reports whether the queue accepted it. |
| [Orchestrator](main/orchestrator.cpp) | Requests the startup measurement, receives events, and dispatches each `SensorDataReady` payload to its consumer. |
| [MeasurementConsumer](main/orchestrator.h) | Receives a measurement during dispatch. The temporary `DiagnosticConsumer` logs it. A future display or reporting service can implement the same interface. |

## Boot and Data Flow

```mermaid
sequenceDiagram
    participant A as app_main
    participant O as Orchestrator
    participant P as SensorProducer
    participant Q as Event queue
    participant C as DiagnosticConsumer
    A->>A: Log model, create queue, wire services
    A->>O: Start
    O->>P: Request one measurement
    P->>Q: Enqueue SensorDataReady with sample
    A->>O: Process next event
    O->>Q: Receive event
    Q-->>O: Measurement payload
    O->>C: Consume sample and log placeholder CO2
```

The producer sets only CO₂ to 500 ppm. Temperature, humidity, PM, and gas
index fields retain their shared invalid defaults. After dispatch, the main
task blocks on the queue. Periodic acquisition and a sampling interval are
future product decisions. [Measurement validity](../../components/airgradient-common/README.md#measurement-validity)

The queue has one slot for the one outstanding startup request. It copies
the complete event by value, so the producer can return as soon as the send
succeeds. The consumer borrows the dispatched measurement for the duration
of `consume()`. A consumer that needs the sample later must copy it.
[Event definition](main/events.h)

If queue creation fails, the entrypoint logs the failure and returns. A
send to a full queue fails immediately and preserves the pending event. If
the startup send fails, the entrypoint logs the failure, deletes the queue,
and returns before entering the receive loop. [Startup handling](main/main.cpp)

## Hardware and Service Integration

- **Build targets.** Generation 10 uses the ESP32-C5 build. The planned
  ESP32-C3 binary will serve both ONE Generation 9 and Open Air, so choosing
  the chip at build time will still leave an indoor or outdoor board to
  identify at startup. The board identification mechanism remains open.
- **Board bring-up.** Confirm the Indoor pin map, bus assignments, and fitted
  peripherals. Construct drivers in the product board layer and pass available
  interfaces to the acquisition service. Keep model selection and wiring in
  that layer when adding an outdoor board. The shared GPIO and serial
  components provide pin and transport interfaces.
  [GPIO](../../components/airgradient-gpio/README.md) · [Serial](../../components/airgradient-serial/README.md)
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
leaves the original sample available. The ESP32-C5 build verifies target
compilation and linkage. Peripheral behavior will need on-device verification
when the board integration lands. [Orchestrator tests](tests/orchestrator.tests.cpp)

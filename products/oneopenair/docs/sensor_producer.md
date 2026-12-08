# Sensor Producer

`SensorProducer` samples each initialized sensor on its own schedule. It
borrows the board’s sensor interfaces and publishes one `SensorDataReady`
event per read attempt. The sensor tag identifies the active payload.
[Board and sensor selection](board.md#one-gen-10) · [Producer](../main/sensor/ooa_sensor_producer.cpp) · [Reading types](../main/ooa_types.h)

## Sampling

| Sensor | Sampling Interval | Diagnostic Fields |
|---|---|---|
| Senseair S8/S88 | 4 s | CO₂ in ppm |
| SPS30 or PMS5003 | 2 s | PM1, PM2.5 and PM10 in µg/m³ |
| SGP41 | 1 s after 10 s of conditioning | Raw VOC and NOx signals |
| SHT40 | 6 s | Temperature in °C and relative humidity in percent |
| SPL07-003 | 6 s | Pressure in hPa |

The task sleeps until the next sensor deadline. Missing sensors have no
active timers. SGP41 conditioning allows other sensors to continue sampling.
If conditioning fails to start, the gas timer stays inactive. When both SHT40
fields are valid, the producer supplies temperature and humidity to the gas
driver for compensation. [Periodic timer](../../../components/airgradient-common/include/periodic_timer.h)

## Failed Reads and Queue Pressure

A failed read publishes the default invalid values for that sensor. The
producer tries again at the next scheduled interval. Consumers validate
each field independently, so an unavailable PM field can appear alongside
a valid one. If the event queue is full, the producer logs and drops the
new sample. The orchestrator keeps the last delivered reading until another
sample arrives. [Measurement validity](../../../components/airgradient-common/README.md#measurement-validity) ·
[Sensor producer tests](../tests/ooa_sensor_producer.tests.cpp)

# Sensor Producer

`SensorProducer` publishes the rolling averages for one sensor in each
`SensorDataReady` event. It borrows the board’s initialized sensor interfaces
and owns the averaging windows and the optional SGP41 gas sampler.
[Board and sensor selection](board.md#one-gen-10) · [Producer](../main/sensor/ooa_sensor_producer.cpp) · [Event payload](../main/ooa_types.h)

## Sampling and Publication

| Sensor | Sampling and Publication Interval | Valid Samples per Field | Published Measurements |
|---|---|---|---|
| SGP41 | 1 s after conditioning | 12 | VOC and NOx raw signals and indices |
| SPS30 or PMS5003 | 2 s | 6 | PM mass concentrations and particle counts supported by the driver |
| Senseair S8/S88 | 4 s | 3 | CO₂ in ppm |
| SHT40 | 6 s | 2 | Temperature in °C and relative humidity in percent |
| SPL07-003 | 6 s | 2 | Pressure in hPa and altitude in metres |

Each sensor publishes on its own interval. A missed deadline produces at
most one event when the producer next runs. Missing sensors have no active
timer. [Sampling schedule](../main/sensor/ooa_sensor_producer.h) · [Periodic timer](../../../components/airgradient-common/include/periodic_timer.h)

## Rolling Averages and Missing Readings

Each field keeps its most recent valid samples, up to the count in the table.
At publication, the producer averages only samples **younger than 60 seconds**
from acquisition. Each field uses its own count and can publish from its
first valid sample. A failed read adds nothing. An out-of-range or nonfinite
field leaves its own window intact, and valid fields from the same read still
contribute. The producer rounds CO₂, raw gas signals, and gas indices to the
nearest integer at publication. Half units round up. Other fields retain
their fractional averages.
[Measurement window](../main/sensor/ooa_measurement_window.h) · [Field validity](../../../components/airgradient-common/README.md#measurement-validity)

For example, if the only valid PM2.5 readings are 10 and 30 µg/m³ taken
40 seconds apart, the producer publishes 20 µg/m³. On the first scheduled
poll where the older reading is at least 60 seconds old, it publishes
30 µg/m³ if there have been no further valid readings. Once both expire,
the next poll publishes the field’s unavailable value. Expiry is evaluated
on the regular publication interval. [Producer tests](../tests/ooa_sensor_producer.tests.cpp)

## Gas Startup and Acquisition

When an SGP41 is present, a dedicated task starts conditioning, waits 10 s,
then reads the sensor at 1 Hz. It uses the latest SHT40 reading with both
temperature and humidity valid for compensation. Each valid raw gas signal
advances its own index algorithm. Raw values can reach consumers during
the initial roughly 45 s algorithm blackout. Each index stays unavailable
until its algorithm produces a nonzero value. Missed or invalid samples
can delay one index independently of the other.
[Gas sampler](../main/sensor/ooa_gas_sampler.cpp) · [Shared gas-index processor](../../../components/airgradient-sensors/README.md#gas-index-algorithm)

The sampler queues each timestamped read attempt. On its 1 s publication
interval, the producer drains the queue and emits one gas event with the
averages. Gas publication begins when the first attempt arrives. Subsequent
polls continue to evaluate sample age even if the gas task falls silent.
If the sampler fails to start or conditioning fails, the other sensors
continue on their own schedules. [Producer](../main/sensor/ooa_sensor_producer.cpp)

## Queue Pressure

The gas queue holds six unread attempts. If it fills, the sampler logs and
drops the incoming attempt. If the application event queue fills, the producer
logs and drops that publication. The averaging windows retain the accepted
samples for the next scheduled publication. [Gas sampler](../main/sensor/ooa_gas_sampler.cpp) · [Producer tests](../tests/ooa_sensor_producer.tests.cpp)

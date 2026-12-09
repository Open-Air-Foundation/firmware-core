/**
 * AirGradient OneOpenAir — Sensor producer
 *
 * Declares the worker that samples the available sensors.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_SENSOR_PRODUCER_H
#define OOA_SENSOR_PRODUCER_H

#include <optional>

#include "ooa_gas_sampler.h"
#include "ooa_measurement_window.h"
#include "ooa_types.h"
#include "periodic_timer.h"
#include "rtos.h"

struct Sensors;

class SensorProducer {
public:
  SensorProducer(RtosQueueHandle events, const Sensors &sensors);
  // Called once at startup. The producer and its drivers live for the application lifetime.
  bool start();

  // Single-task scheduling operations, also used with a simulated clock in host tests.
  void begin_sampling();
  uint32_t sample_due();
  void process_next_sample();

private:
#ifdef TEST_HOST
  friend class SensorProducerTestAccess;
#endif
  static void task_entry(void *arg);
  void run();
  void sample_co2();
  void sample_pm();
  void sample_temp_hum();
  void sample_pressure();
  void sample_gas();
  void publish(const SensorData &reading);

  static constexpr uint32_t CO2_INTERVAL_MS = 4000;
  static constexpr uint32_t PM_INTERVAL_MS = 2000;
  static constexpr uint32_t TEMP_HUM_INTERVAL_MS = 6000;
  static constexpr uint32_t PRESSURE_INTERVAL_MS = 6000;

  static constexpr size_t CO2_SAMPLES = 3;
  static constexpr size_t PM_SAMPLES = 6;
  static constexpr size_t TEMP_HUM_SAMPLES = 2;
  static constexpr size_t PRESSURE_SAMPLES = 2;
  static constexpr size_t GAS_SAMPLES = 12;

  RtosQueueHandle _events;
  const Sensors &_sensors;
  std::optional<GasSampler> _gas;

  SampleWindow _co2{CO2_SAMPLES, MeasuresInvalid::CO2};

  SampleWindow _pm_01{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_25{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_10{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_01_sp{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_25_sp{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_10_sp{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_03_pc{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_05_pc{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_01_pc{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_25_pc{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_5_pc{PM_SAMPLES, MeasuresInvalid::PM};
  SampleWindow _pm_10_pc{PM_SAMPLES, MeasuresInvalid::PM};

  SampleWindow _temperature{TEMP_HUM_SAMPLES, MeasuresInvalid::TEMPERATURE};
  SampleWindow _humidity{TEMP_HUM_SAMPLES, MeasuresInvalid::HUMIDITY};

  SampleWindow _pressure{PRESSURE_SAMPLES, MeasuresInvalid::PRESSURE};
  SampleWindow _altitude{PRESSURE_SAMPLES, MeasuresInvalid::ALTITUDE};

  SampleWindow _tvoc_index{GAS_SAMPLES, MeasuresInvalid::TVOC};
  SampleWindow _tvoc_raw{GAS_SAMPLES, MeasuresInvalid::TVOC};
  SampleWindow _nox_index{GAS_SAMPLES, MeasuresInvalid::NOX};
  SampleWindow _nox_raw{GAS_SAMPLES, MeasuresInvalid::NOX};

  bool _gas_started_sampling = false;
  PeriodicTimer _gas_timer;
  PeriodicTimer _co2_timer;
  PeriodicTimer _pm_timer;
  PeriodicTimer _temp_hum_timer;
  PeriodicTimer _pressure_timer;
};

#endif // OOA_SENSOR_PRODUCER_H

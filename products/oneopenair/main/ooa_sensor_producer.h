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

  RtosQueueHandle _events;
  const Sensors &_sensors;
  std::optional<GasSampler> _gas;
  using CO2Window = SampleWindow<int, 3>;
  CO2Window _co2{MeasuresInvalid::CO2};

  using PMWindow = SampleWindow<float, 6>;
  PMWindow _pm_01{MeasuresInvalid::PM};
  PMWindow _pm_25{MeasuresInvalid::PM};
  PMWindow _pm_10{MeasuresInvalid::PM};
  PMWindow _pm_01_sp{MeasuresInvalid::PM};
  PMWindow _pm_25_sp{MeasuresInvalid::PM};
  PMWindow _pm_10_sp{MeasuresInvalid::PM};
  PMWindow _pm_03_pc{MeasuresInvalid::PM};
  PMWindow _pm_05_pc{MeasuresInvalid::PM};
  PMWindow _pm_01_pc{MeasuresInvalid::PM};
  PMWindow _pm_25_pc{MeasuresInvalid::PM};
  PMWindow _pm_5_pc{MeasuresInvalid::PM};
  PMWindow _pm_10_pc{MeasuresInvalid::PM};

  using TempHumWindow = SampleWindow<float, 2>;
  TempHumWindow _temperature{MeasuresInvalid::TEMPERATURE};
  TempHumWindow _humidity{MeasuresInvalid::HUMIDITY};

  using PressureWindow = SampleWindow<float, 2>;
  PressureWindow _pressure{MeasuresInvalid::PRESSURE};
  PressureWindow _altitude{MeasuresInvalid::ALTITUDE};

  using GasWindow = SampleWindow<int, 12>;
  GasWindow _tvoc_index{MeasuresInvalid::TVOC};
  GasWindow _tvoc_raw{MeasuresInvalid::TVOC};
  GasWindow _nox_index{MeasuresInvalid::NOX};
  GasWindow _nox_raw{MeasuresInvalid::NOX};

  bool _gas_started_sampling = false;
  PeriodicTimer _gas_timer;
  PeriodicTimer _co2_timer;
  PeriodicTimer _pm_timer;
  PeriodicTimer _temp_hum_timer;
  PeriodicTimer _pressure_timer;
};

#endif // OOA_SENSOR_PRODUCER_H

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

#include "ooa_events.h"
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

private:
  static void task_entry(void *arg);
  void run();
  void sample_co2();
  void sample_pm();
  void sample_gas();
  void sample_temp_hum();
  void sample_pressure();
  void publish(const SensorData &reading);

  RtosQueueHandle _events;
  const Sensors &_sensors;
  PeriodicTimer _co2_timer;
  PeriodicTimer _pm_timer;
  PeriodicTimer _gas_timer;
  PeriodicTimer _temp_hum_timer;
  PeriodicTimer _pressure_timer;
  bool _conditioning = false;
};

#endif // OOA_SENSOR_PRODUCER_H

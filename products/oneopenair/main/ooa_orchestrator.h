/**
 * AirGradient OneOpenAir — Orchestrator interface
 *
 * Declares the event loop and the services it coordinates.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_ORCHESTRATOR_H
#define OOA_ORCHESTRATOR_H

#include "ooa_types.h"
#include "rtos.h"

class LedService;
class PeriodicTimer;
class SensorProducer;
class TouchService;

class MeasurementConsumer {
public:
  virtual ~MeasurementConsumer() = default;
  virtual void consume(const SensorData &reading) = 0;
};

class Orchestrator {
public:
  // The referenced services must outlive the orchestrator.
  struct Services {
    SensorProducer &sensor_producer;
    TouchService &touch_service;
    MeasurementConsumer &consumer;
    LedService &led_service;
    PeriodicTimer &watchdog;
  };

  Orchestrator(RtosQueueHandle events, Services services) : _events(events), _svc(services) {}

  bool start();
  [[noreturn]] void run();
  bool process_next_event();

private:
  RtosQueueHandle _events;
  Services _svc;
};

#endif // OOA_ORCHESTRATOR_H

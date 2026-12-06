#pragma once

#include "measures_types.h"
#include "rtos.h"

class PeriodicTimer;
class SensorProducer;

class MeasurementConsumer {
public:
  virtual ~MeasurementConsumer() = default;
  virtual void consume(const MeasuresBasic &measures) = 0;
};

class Orchestrator {
public:
  // The referenced services must outlive the orchestrator.
  struct Services {
    SensorProducer &sensor_producer;
    MeasurementConsumer &consumer;
    PeriodicTimer &watchdog;
  };

  Orchestrator(RtosQueueHandle events, Services services) : _events(events), _services(services) {}

  bool start();
  [[noreturn]] void run();
  bool process_next_event();

private:
  RtosQueueHandle _events;
  Services _services;
};

#pragma once

#include "events.h"
#include "rtos.h"

class LedService;
class PeriodicTimer;
class SensorProducer;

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

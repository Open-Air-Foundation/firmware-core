#pragma once

#include "measures_types.h"
#include "rtos.h"

namespace oneopenair {

class SensorProducer;

class MeasurementConsumer {
public:
  virtual ~MeasurementConsumer() = default;
  virtual void consume(const MeasuresBasic &measures) = 0;
};

class Orchestrator {
public:
  Orchestrator(RtosQueueHandle events, SensorProducer &producer, MeasurementConsumer &consumer)
      : _events(events), _producer(producer), _consumer(consumer) {}

  bool start();
  bool process_next_event(uint32_t timeout_ms);

private:
  RtosQueueHandle _events;
  SensorProducer &_producer;
  MeasurementConsumer &_consumer;
};

} // namespace oneopenair

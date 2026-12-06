#pragma once

#include "rtos.h"

class SensorProducer {
public:
  explicit SensorProducer(RtosQueueHandle events) : _events(events) {}
  bool request_measurement();

private:
  RtosQueueHandle _events;
};

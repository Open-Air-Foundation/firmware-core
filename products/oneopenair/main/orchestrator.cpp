#include "orchestrator.h"

#include "events.h"
#include "sensor_producer.h"

namespace oneopenair {

bool Orchestrator::start() { return _producer.request_measurement(); }

bool Orchestrator::process_next_event(uint32_t timeout_ms) {
  Event event{};
  if (!RTOS::queue_receive(_events, &event, timeout_ms)) {
    return false;
  }

  switch (event.type) {
  case EventType::SensorDataReady:
    _consumer.consume(event.measures);
    break;
  }
  return true;
}

} // namespace oneopenair

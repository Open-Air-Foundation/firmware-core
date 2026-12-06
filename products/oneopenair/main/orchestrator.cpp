#include "orchestrator.h"

#include "events.h"
#include "periodic_timer.h"
#include "sensor_producer.h"

bool Orchestrator::start() { return _services.sensor_producer.request_measurement(); }

void Orchestrator::run() {
  for (;;) {
    process_next_event();
  }
}

bool Orchestrator::process_next_event() {
  const uint32_t timeout_ms = _services.watchdog.remaining_ms(RTOS::get_time_ms());
  Event event{};
  const bool received = RTOS::queue_receive(_events, &event, timeout_ms);
  if (received) {
    switch (event.type) {
    case EventType::SensorDataReady:
      _services.consumer.consume(event.measures);
      break;
    }
  }
  _services.watchdog.run_if_due(RTOS::get_time_ms());
  return received;
}

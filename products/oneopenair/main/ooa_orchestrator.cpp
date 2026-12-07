/**
 * AirGradient OneOpenAir — Event loop
 *
 * Dispatches sensor events and services the watchdog deadline.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_orchestrator.h"

#include "ag_log.h"
#include "ooa_events.h"
#include "led/ooa_led_service.h"
#include "periodic_timer.h"
#include "ooa_sensor_producer.h"

bool Orchestrator::start() {
  if (!_svc.led_service.start()) {
    AG_LOGW("Orchestrator", "Failed to start LED service task");
  }
  return _svc.sensor_producer.start();
}

void Orchestrator::run() {
  for (;;) {
    process_next_event();
  }
}

bool Orchestrator::process_next_event() {
  const uint32_t timeout_ms = _svc.watchdog.remaining_ms(RTOS::get_time_ms());
  Event event{};
  const bool received = RTOS::queue_receive(_events, &event, timeout_ms);
  if (received) {
    switch (event.type) {
    case EventType::SensorDataReady:
      _svc.consumer.consume(event.sensor_data);
      _svc.led_service.show(LedIndication::WifiConnected);
      break;
    }
  }
  _svc.watchdog.run_if_due(RTOS::get_time_ms());
  return received;
}

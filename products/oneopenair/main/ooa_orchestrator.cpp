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
#include "touch/ooa_touch_service.h"

namespace {
constexpr char TAG[] = "Orchestrator";
const char *pad_name(TouchPad pad) {
  switch (pad) {
  case TouchPad::Left:
    return "Left";
  case TouchPad::Select:
    return "Select";
  case TouchPad::Right:
    return "Right";
  }
  return "Unknown";
}
} // namespace

bool Orchestrator::start() {
  if (!_svc.led_service.start()) {
    AG_LOGW(TAG, "Failed to start LED service task");
  }
  if (!_svc.touch_service.start(_events)) {
    AG_LOGW(TAG, "Failed to start touch service");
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
    case EventType::TouchChanged:
      AG_LOGI(TAG, "Touch %s %s", pad_name(event.touch.pad),
              event.touch.pressed ? "pressed" : "released");
      break;
    }
  }
  _svc.watchdog.run_if_due(RTOS::get_time_ms());
  return received;
}

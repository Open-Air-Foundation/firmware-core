/**
 * AirGradient OneOpenAir — LED indication worker
 *
 * Receives task notifications and renders each requested indication on the bar.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_led_service.h"

#include "ag_log.h"

namespace {
constexpr char TAG[] = "LedService";
constexpr uint32_t TASK_STACK_BYTES = 3072;
constexpr uint32_t TASK_PRIORITY = 3;
constexpr Rgb WIFI_CONNECTED_COLOR{0, 255, 0};
} // namespace

LedService::~LedService() {
  if (_task) {
    RTOS::task_delete(_task);
  }
}

bool LedService::init(LedBar &bar) {
  if (!bar.init()) {
    return false;
  }
  _bar = &bar;
  return true;
}

bool LedService::start() {
  if (!_bar || _task) {
    return true;
  }
  return RTOS::task_create(task_entry, "led_service", TASK_STACK_BYTES, this, TASK_PRIORITY,
                           &_task);
}

void LedService::show(LedIndication indication) {
  if (_task) {
    RTOS::task_notify_send(_task, static_cast<uint32_t>(indication));
  }
}

void LedService::task_entry(void *arg) {
  auto &led_service = *static_cast<LedService *>(arg);
  for (;;) {
    led_service.process_next_indication();
  }
}

void LedService::process_next_indication() {
  uint32_t value;
  if (!RTOS::task_notify_wait(&value, UINT32_MAX)) {
    return;
  }
  switch (static_cast<LedIndication>(value)) {
  case LedIndication::WifiConnected:
    if (!_bar->fill(WIFI_CONNECTED_COLOR)) {
      AG_LOGW(TAG, "LED bar fill failed");
    }
    break;
  }
}

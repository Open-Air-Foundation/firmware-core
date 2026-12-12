/**
 * AirGradient OneOpenAir — Touch acquisition
 *
 * Wakes on touch INT and performs all sensor reads and event delivery in task context.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_touch_service.h"

#include <algorithm>

#include "ooa_events.h"

namespace {
constexpr uint32_t TASK_STACK_BYTES = 3072;
constexpr uint32_t TASK_PRIORITY = 4;
constexpr uint32_t RETRY_MS = 100;
} // namespace

TouchService::~TouchService() { stop(); }

bool TouchService::init(CapTouchSensor &sensor, int interrupt_pin, const PadMap &pads) {
  if (!sensor.init() || !_gpio.configure(interrupt_pin, gpio::Mode::Input, gpio::PullMode::PullUp,
                                         gpio::InterruptType::FallingEdge)) {
    return false;
  }
  _sensor = &sensor;
  _interrupt_pin = interrupt_pin;
  _pads = pads;
  return true;
}

bool TouchService::start(RtosQueueHandle events) {
  if (!_sensor || _task) {
    return true;
  }
  if (!events) {
    return false;
  }
  _events = events;
  // A single pending wake is enough: the controller latches INT until acknowledged.
  _signals = RTOS::queue_create(1, sizeof(Signal));
  if (_signals && _stopped.create()) {
    _handler_installed = _gpio.add_interrupt_handler(_interrupt_pin, interrupt_handler, this);
    if (_handler_installed && _gpio.enable_interrupt(_interrupt_pin) &&
        RTOS::task_create(task_entry, "touch_service", TASK_STACK_BYTES, this, TASK_PRIORITY,
                          &_task)) {
      return true;
    }
  }
  stop();
  return false;
}

void TouchService::stop() {
  if (_handler_installed) {
    _gpio.disable_interrupt(_interrupt_pin);
    _gpio.remove_interrupt_handler(_interrupt_pin);
    _handler_installed = false;
  }
  if (_task) {
    const Signal stop_signal = Signal::Stop;
    RTOS::queue_send(_signals, &stop_signal, UINT32_MAX);
    _stopped.take();
    _task = nullptr;
  }
  _stopped.destroy();
  RTOS::queue_delete(_signals);
  _signals = nullptr;
  _events = nullptr;
}

void TouchService::interrupt_handler(void *arg) {
  auto *touch_service = static_cast<TouchService *>(arg);
  const Signal signal = Signal::Interrupt;
  RTOS::queue_send_from_isr(touch_service->_signals, &signal);
}

void TouchService::task_entry(void *arg) {
  static_cast<TouchService *>(arg)->run();
  RTOS::task_delete(nullptr);
}

void TouchService::run() {
  // Sample once on startup in case INT was already low when the handler was installed.
  for (;;) {
    const bool idle = read_touch(_events) && publish_long_presses(_events) &&
                      _gpio.get_level(_interrupt_pin) == 1;
    // A held pad wakes the worker when its long-press time is reached.
    const uint32_t wait_ms = std::min(idle ? UINT32_MAX : RETRY_MS, ms_to_next_long_press());
    Signal signal;
    if (RTOS::queue_receive(_signals, &signal, wait_ms) && signal == Signal::Stop) {
      break;
    }
  }
  _stopped.give();
}

bool TouchService::read_touch(RtosQueueHandle events) {
  TouchData data{};
  if (!_sensor->read(data) || !publish_changes(events, data) || !_sensor->clear_interrupt()) {
    return false;
  }
  // A short tap may already have ended while the press was latched.
  return _sensor->read(data) && publish_changes(events, data);
}

bool TouchService::publish_changes(RtosQueueHandle events, const TouchData &data) {
  const uint8_t changed = (data.touched ^ _reported) & ~data.noise;
  for (unsigned channel = 0; channel < _pads.size(); ++channel) {
    const uint8_t bit = 1u << channel;
    if (changed & bit) {
      const bool touched = (data.touched & bit) != 0;
      const uint64_t now_ms = RTOS::get_time_ms();
      if (!touched && (_long_reported & bit)) {
        // The long press was reported while the pad was held.
        _long_reported &= ~bit;
        _reported &= ~bit;
        continue;
      }
      TouchAction action = TouchAction::Pressed;
      if (!touched) {
        action = now_ms - _pressed_ms[channel] >= LONG_PRESS_MS ? TouchAction::LongPress
                                                                : TouchAction::ShortPress;
      }
      const Event event{.type = EventType::TouchChanged,
                        .touch = {.pad = _pads[channel], .action = action}};
      if (!RTOS::queue_send(events, &event)) {
        return false;
      }
      if (touched) {
        _pressed_ms[channel] = now_ms;
      }
      _reported ^= bit;
    }
  }
  return true;
}

bool TouchService::publish_long_presses(RtosQueueHandle events) {
  const uint64_t now_ms = RTOS::get_time_ms();
  for (unsigned channel = 0; channel < _pads.size(); ++channel) {
    const uint8_t bit = 1u << channel;
    if ((_reported & bit) && !(_long_reported & bit) &&
        now_ms - _pressed_ms[channel] >= LONG_PRESS_MS) {
      const Event event{.type = EventType::TouchChanged,
                        .touch = {.pad = _pads[channel], .action = TouchAction::LongPress}};
      if (!RTOS::queue_send(events, &event)) {
        return false;
      }
      _long_reported |= bit;
    }
  }
  return true;
}

uint32_t TouchService::ms_to_next_long_press() const {
  const uint64_t now_ms = RTOS::get_time_ms();
  uint32_t wait_ms = UINT32_MAX;
  for (unsigned channel = 0; channel < _pads.size(); ++channel) {
    const uint8_t bit = 1u << channel;
    if ((_reported & bit) && !(_long_reported & bit)) {
      const uint64_t due_ms = _pressed_ms[channel] + LONG_PRESS_MS;
      wait_ms = std::min(wait_ms, due_ms > now_ms ? static_cast<uint32_t>(due_ms - now_ms) : 0u);
    }
  }
  return wait_ms;
}

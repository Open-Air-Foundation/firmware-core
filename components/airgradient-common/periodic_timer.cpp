/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "periodic_timer.h"

#include <utility>

PeriodicTimer::PeriodicTimer(std::function<void()> callback) : _callback(std::move(callback)) {}

bool PeriodicTimer::start(uint32_t interval_ms, uint64_t now_ms) {
  if (!_callback || interval_ms == 0 || interval_ms == UINT32_MAX) {
    return false;
  }
  _interval_ms = interval_ms;
  _period_start_ms = now_ms;
  return true;
}

void PeriodicTimer::stop() { _interval_ms = 0; }

uint32_t PeriodicTimer::remaining_ms(uint64_t now_ms) const {
  if (_interval_ms == 0) {
    return UINT32_MAX;
  }
  const uint64_t elapsed_ms = now_ms - _period_start_ms;
  return elapsed_ms >= _interval_ms ? 0 : _interval_ms - static_cast<uint32_t>(elapsed_ms);
}

bool PeriodicTimer::run_if_due(uint64_t now_ms) {
  if (remaining_ms(now_ms) != 0) {
    return false;
  }

  // Advance before dispatch so a callback can rearm the timer on its own schedule.
  _period_start_ms = now_ms - (now_ms - _period_start_ms) % _interval_ms;
  _callback();
  return true;
}

/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#pragma once

#include <cstdint>
#include <functional>

/// Periodic callback driven by one owning task. Supply monotonic milliseconds
/// from the same clock to all methods (e.g. RTOS::get_time_ms()).
class PeriodicTimer {
public:
  explicit PeriodicTimer(std::function<void()> callback);
  PeriodicTimer(const PeriodicTimer &) = delete;
  PeriodicTimer &operator=(const PeriodicTimer &) = delete;

  /// Arm or restart. The first callback is due one interval after now_ms.
  /// An empty callback, zero interval or UINT32_MAX is rejected without rearming.
  [[nodiscard]] bool start(uint32_t interval_ms, uint64_t now_ms);
  void stop();

  /// Milliseconds until due, zero if overdue, or UINT32_MAX if stopped.
  uint32_t remaining_ms(uint64_t now_ms) const;

  /// Invoke the callback once if due, skipping missed periods on the original cadence.
  /// The callback runs in the caller's task and may stop or restart this timer.
  bool run_if_due(uint64_t now_ms);

private:
  std::function<void()> _callback;
  uint32_t _interval_ms = 0;
  uint64_t _period_start_ms = 0;
};

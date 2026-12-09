/**
 * AirGradient OneOpenAir — E-paper refresh policy
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_refresh_policy.h"

#include <algorithm>

bool RefreshPolicy::request(Refresh refresh, bool immediate) {
  const bool replaces = !_pending || (immediate && !_pending_immediate);
  if (replaces) {
    _pending_refresh = refresh;
  } else if (immediate == _pending_immediate) {
    _pending_refresh = std::max(_pending_refresh, refresh);
  }
  _pending_immediate = (_pending && _pending_immediate) || immediate;
  _pending = true;
  return replaces;
}

uint32_t RefreshPolicy::wait_ms(uint64_t now_ms) const {
  if (!_pending) {
    return NOTHING_PENDING;
  }
  if (_pending_immediate || now_ms >= _next_interval_ms) {
    return 0;
  }
  return static_cast<uint32_t>(_next_interval_ms - now_ms);
}

Refresh RefreshPolicy::take(uint64_t now_ms) {
  _pending = false;
  _pending_immediate = false;
  if (!_has_image || now_ms - _last_full_ms >= FULL_INTERVAL_MS) {
    return Refresh::Full;
  }
  return _pending_refresh;
}

void RefreshPolicy::finished(Refresh used, bool ok, uint64_t now_ms) {
  _next_interval_ms = now_ms + INTERVAL_MS;
  if (!ok) {
    // The glass may hold a mix of two images: the retry is a full refresh.
    _has_image = false;
    _pending = true;
    return;
  }
  _has_image = true;
  if (used == Refresh::Full) {
    _last_full_ms = now_ms;
  }
}

void RefreshPolicy::reset_pending() {
  _pending = false;
  _pending_refresh = Refresh::Partial;
  _pending_immediate = false;
  _next_interval_ms = 0;
}

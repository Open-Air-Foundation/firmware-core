/**
 * AirGradient OneOpenAir — E-paper refresh policy
 *
 * Decides when the display worker draws and which refresh it uses. Free of
 * hardware and RTOS calls so it can be host-tested; the display service
 * serializes access.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_REFRESH_POLICY_H
#define OOA_REFRESH_POLICY_H

#include <cstdint>

#include "ooa_display_values.h"

class RefreshPolicy {
public:
  // Interval updates are drawn at most this often.
  static constexpr uint32_t INTERVAL_MS = 5000;
  // A full refresh clears afterimages at least this often.
  static constexpr uint32_t FULL_INTERVAL_MS = 180000;
  // wait_ms() result when nothing is pending.
  static constexpr uint32_t NOTHING_PENDING = UINT32_MAX;

  // Records a request. Requests that arrive before the worker draws merge:
  // an immediate request keeps its own refresh, the strongest of the
  // immediate ones; interval requests merged with it do not change it.
  // Returns true when the worker should be woken.
  bool request(Refresh refresh, bool immediate);

  // Milliseconds until the pending request is due, 0 when it is due now.
  uint32_t wait_ms(uint64_t now_ms) const;

  // Takes the due request and returns the refresh to draw it with: full for
  // the first image, after a failed refresh, and once FULL_INTERVAL_MS has
  // passed since the last full one.
  Refresh take(uint64_t now_ms);

  // Reports the refresh taken by take(). The next interval update waits
  // INTERVAL_MS from now. A failure keeps the request pending and makes the
  // retry a full refresh.
  void finished(Refresh used, bool ok, uint64_t now_ms);

  // Forgets pending requests and the interval; keeps what is on the glass.
  void reset_pending();

private:
  bool _pending = false;
  Refresh _pending_refresh = Refresh::Partial;
  bool _pending_immediate = false;
  uint64_t _next_interval_ms = 0;
  bool _has_image = false;
  uint64_t _last_full_ms = 0;
};

#endif // OOA_REFRESH_POLICY_H

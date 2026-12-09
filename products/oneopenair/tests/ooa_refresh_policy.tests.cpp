/**
 * AirGradient OneOpenAir — E-paper refresh policy tests
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include "display/ooa_refresh_policy.h"

namespace {
// Draws the due request at now_ms and reports it as successful.
Refresh draw(RefreshPolicy &policy, uint64_t now_ms, bool ok = true) {
  REQUIRE(policy.wait_ms(now_ms) == 0);
  const Refresh refresh = policy.take(now_ms);
  policy.finished(refresh, ok, now_ms);
  return refresh;
}
} // namespace

TEST_CASE("Interval updates are partial and wait for the interval",
          "[oneopenair][refresh_policy]") {
  RefreshPolicy policy;
  CHECK(policy.wait_ms(0) == RefreshPolicy::NOTHING_PENDING);

  // The first image is full and due at once.
  CHECK(policy.request(Refresh::Partial, false));
  CHECK(draw(policy, 0) == Refresh::Full);
  CHECK(policy.wait_ms(1) == RefreshPolicy::NOTHING_PENDING);

  // Later updates merge, wait for the interval and stay partial.
  CHECK(policy.request(Refresh::Partial, false));
  CHECK_FALSE(policy.request(Refresh::Partial, false));
  CHECK(policy.wait_ms(1000) == RefreshPolicy::INTERVAL_MS - 1000);
  CHECK(draw(policy, RefreshPolicy::INTERVAL_MS) == Refresh::Partial);
}

TEST_CASE("Immediate requests skip the interval and keep their refresh",
          "[oneopenair][refresh_policy]") {
  RefreshPolicy policy;
  policy.request(Refresh::Partial, false);
  draw(policy, 0);

  // An immediate request wakes the worker even with an update pending.
  CHECK(policy.request(Refresh::Partial, false));
  CHECK(policy.request(Refresh::Fast, true));
  CHECK(policy.wait_ms(1) == 0);
  CHECK(policy.take(1) == Refresh::Fast);
  policy.finished(Refresh::Fast, true, 1);

  // An interval update merged after it does not change its refresh.
  policy.request(Refresh::Partial, true);
  policy.request(Refresh::Full, false);
  CHECK(draw(policy, 2) == Refresh::Partial);

  // Immediate requests merged together take the strongest.
  policy.request(Refresh::Fast, true);
  CHECK_FALSE(policy.request(Refresh::Partial, true));
  CHECK(draw(policy, 3) == Refresh::Fast);
}

TEST_CASE("A full refresh follows the full interval and a failure",
          "[oneopenair][refresh_policy]") {
  constexpr uint64_t FULL = RefreshPolicy::FULL_INTERVAL_MS;
  RefreshPolicy policy;
  policy.request(Refresh::Partial, true);
  CHECK(draw(policy, 0) == Refresh::Full);
  policy.request(Refresh::Partial, true);
  CHECK(draw(policy, FULL - 1) == Refresh::Partial);
  policy.request(Refresh::Fast, true);
  CHECK(draw(policy, FULL) == Refresh::Full);
  policy.request(Refresh::Partial, true);
  CHECK(draw(policy, FULL + 1) == Refresh::Partial);

  // A failed refresh stays pending until the interval and is retried full.
  const uint64_t failed_at = FULL + 2;
  policy.request(Refresh::Partial, true);
  CHECK(draw(policy, failed_at, false) == Refresh::Partial);
  CHECK(policy.wait_ms(failed_at + 1) == RefreshPolicy::INTERVAL_MS - 1);
  CHECK(draw(policy, failed_at + RefreshPolicy::INTERVAL_MS) == Refresh::Full);
  policy.request(Refresh::Partial, true);
  CHECK(draw(policy, failed_at + RefreshPolicy::INTERVAL_MS + 1) == Refresh::Partial);
}

TEST_CASE("Resetting pending requests keeps the image on the glass",
          "[oneopenair][refresh_policy]") {
  RefreshPolicy policy;
  policy.request(Refresh::Partial, false);
  draw(policy, 0);
  policy.request(Refresh::Partial, false);
  policy.reset_pending();
  CHECK(policy.wait_ms(1) == RefreshPolicy::NOTHING_PENDING);
  policy.request(Refresh::Partial, false);
  CHECK(draw(policy, 1) == Refresh::Partial);
}

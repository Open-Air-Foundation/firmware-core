#include <algorithm>

#include <catch2/catch_test_macros.hpp>

#include "periodic_timer.h"

TEST_CASE("Periodic timers expose the earliest wait and dispatch simultaneous deadlines",
          "[periodic_timer]") {
  int fast_calls = 0;
  int slow_calls = 0;
  PeriodicTimer fast([&] { ++fast_calls; });
  PeriodicTimer slow([&] { ++slow_calls; });
  // Cross the 32-bit uptime boundary during the first wait.
  uint64_t now = UINT32_MAX - 1000;
  const auto next_wait = [&] { return std::min(fast.remaining_ms(now), slow.remaining_ms(now)); };

  REQUIRE(next_wait() == UINT32_MAX);
  REQUIRE(fast.start(2000, now));
  REQUIRE(slow.start(4000, now));
  REQUIRE(next_wait() == 2000);
  CHECK_FALSE(fast.run_if_due(now + 1999));

  now += next_wait();
  CHECK(fast.run_if_due(now));
  CHECK_FALSE(slow.run_if_due(now));
  REQUIRE(next_wait() == 2000);

  now += next_wait();
  CHECK(slow.run_if_due(now));
  CHECK(fast.run_if_due(now));
  CHECK(fast_calls == 2);
  CHECK(slow_calls == 1);

  fast.stop();
  CHECK(next_wait() == 4000);
  slow.stop();
  CHECK(next_wait() == UINT32_MAX);
  CHECK_FALSE(fast.run_if_due(now + 10000));
}

TEST_CASE("A delayed periodic timer fires once and keeps its original phase", "[periodic_timer]") {
  int calls = 0;
  PeriodicTimer timer([&] { ++calls; });
  REQUIRE(timer.start(100, 50));
  CHECK(timer.remaining_ms(1085) == 0);
  REQUIRE(timer.run_if_due(1085));
  CHECK_FALSE(timer.run_if_due(1085));
  CHECK(calls == 1);
  CHECK(timer.remaining_ms(1085) == 65);
  REQUIRE(timer.run_if_due(1150));
  CHECK(calls == 2);
}

TEST_CASE("Periodic timer validates the interval and callback before arming", "[periodic_timer]") {
  PeriodicTimer no_callback(nullptr);
  CHECK_FALSE(no_callback.start(10, 0));
  CHECK_FALSE(no_callback.run_if_due(10));

  PeriodicTimer timer([] {});
  REQUIRE(timer.start(UINT32_MAX - 1, 0));
  CHECK_FALSE(timer.start(0, 100));
  CHECK_FALSE(timer.start(UINT32_MAX, 100));
  CHECK(timer.remaining_ms(100) == UINT32_MAX - 101);
}

TEST_CASE("A periodic callback can restart or stop its own timer", "[periodic_timer]") {
  uint64_t now = 0;
  int calls = 0;
  PeriodicTimer timer([&] {
    ++calls;
    if (calls == 1) {
      REQUIRE(timer.start(30, now));
    } else {
      timer.stop();
    }
  });
  REQUIRE(timer.start(10, now));
  now = 10;
  REQUIRE(timer.run_if_due(now));
  CHECK(timer.remaining_ms(now) == 30);
  now += 30;
  REQUIRE(timer.run_if_due(now));
  CHECK(timer.remaining_ms(now) == UINT32_MAX);
  CHECK_FALSE(timer.run_if_due(now + 30));
  CHECK(calls == 2);
}

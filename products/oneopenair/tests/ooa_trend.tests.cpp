/**
 * AirGradient OneOpenAir — Trend history tests
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include "ui/ooa_trend.h"

TEST_CASE("A trend stores bucket means and gaps, oldest first", "[oneopenair][trend]") {
  Trend trend;
  float value = 0;
  CHECK(trend.size() == 0);
  CHECK_FALSE(trend.at(0, value));

  trend.add(10);
  trend.add(20);
  trend.close_bucket();
  trend.close_bucket(); // no samples: a gap
  trend.add(5);
  trend.close_bucket();
  REQUIRE(trend.size() == 3);
  CHECK(trend.at(0, value));
  CHECK(value == 15);
  CHECK_FALSE(trend.at(1, value));
  CHECK(trend.at(2, value));
  CHECK(value == 5);
  CHECK_FALSE(trend.at(3, value));
}

TEST_CASE("A full trend drops its oldest point", "[oneopenair][trend]") {
  Trend trend;
  for (int i = 0; i < Trend::POINTS + 2; ++i) {
    trend.add(static_cast<float>(i));
    trend.close_bucket();
  }
  REQUIRE(trend.size() == Trend::POINTS);
  float value = 0;
  REQUIRE(trend.at(0, value));
  CHECK(value == 2);
  REQUIRE(trend.at(Trend::POINTS - 1, value));
  CHECK(value == Trend::POINTS + 1);
}

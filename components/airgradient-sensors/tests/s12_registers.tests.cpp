/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

// The S12 register helpers that need no I2C (Senseair TDE15927 rev 3).

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>

#include "drivers/s12/s12_registers.h"

TEST_CASE("S12 barometric pressure is written in 0.1 hPa", "[S12]") {
  uint16_t v = 0;
  REQUIRE(s12::pressure_register_value(1013.25f, v));
  CHECK(v == 10133); // rounded to the nearest 0.1 hPa
  REQUIRE(s12::pressure_register_value(1030.947f, v));
  CHECK(v == 10309);
  REQUIRE(s12::pressure_register_value(300.0f, v));
  CHECK(v == 3000);
  REQUIRE(s12::pressure_register_value(1300.0f, v));
  CHECK(v == 13000);
}

TEST_CASE("S12 barometric pressure outside 300..1300 hPa is refused", "[S12]") {
  uint16_t v = 4242;
  CHECK_FALSE(s12::pressure_register_value(299.9f, v));
  CHECK_FALSE(s12::pressure_register_value(1300.1f, v));
  CHECK_FALSE(s12::pressure_register_value(-1.0f, v));
  CHECK_FALSE(s12::pressure_register_value(std::numeric_limits<float>::quiet_NaN(), v));
  CHECK_FALSE(s12::pressure_register_value(std::numeric_limits<float>::infinity(), v));
  CHECK(v == 4242); // untouched when refused
}

// TDE15927 rev 3: ABC is off with meter control bit 1 set, or with an ABC
// period of 0 or 65535 hours.
TEST_CASE("S12 ABC is on only with bit 1 clear and a period of 1..65534 h", "[S12]") {
  CHECK(s12::abc_enabled(0xE0, 180));
  CHECK(s12::abc_enabled(0xE0, 1));
  CHECK(s12::abc_enabled(0xE0, 65534));
  CHECK_FALSE(s12::abc_enabled(0xE2, 180));
  CHECK_FALSE(s12::abc_enabled(0xE0, 0));
  CHECK_FALSE(s12::abc_enabled(0xE0, 65535));
}

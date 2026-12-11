/**
 * AirGradient OneOpenAir — UI manager tests
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include "ui/ooa_ui_manager.h"

TEST_CASE("The UI manager builds independent diagnostic snapshots", "[oneopenair][ui_manager]") {
  UIManager ui;
  Measures readings{};
  const DisplayUpdate startup_update = ui.build_update(readings);
  CHECK(startup_update.refresh.refresh == Refresh::Partial);
  CHECK_FALSE(startup_update.refresh.immediate);
  const DisplayValues &startup = startup_update.values;
  CHECK(startup.screen == Screen::Diagnostic);
  CHECK_FALSE(startup.readings.co2.is_valid());

  readings.co2.co2 = 640;
  readings.temp_hum_a.humidity = 40.0f;
  const DisplayValues sample = ui.build_update(readings).values;
  readings.co2 = {};
  CHECK(sample.screen == Screen::Diagnostic);
  CHECK(sample.readings.co2.co2 == 640);
  CHECK(sample.readings.temp_hum_a.humidity == 40.0f);
  CHECK_FALSE(sample.readings.temp_hum_a.is_temp_valid());
  CHECK_FALSE(startup.readings.temp_hum_a.is_hum_valid());
}

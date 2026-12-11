/**
 * AirGradient OneOpenAir — UI model tests
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include <string>

#include "ui/ooa_ui_model.h"

using ui_model::Input;
using ui_model::Redraw;
using ui_model::View;

TEST_CASE("Home: left and right step through the views and wrap around", "[oneopenair][ui_model]") {
  ui_model::State state;
  REQUIRE(state.view == View::Summary);

  const View order[] = {View::Co2,       View::Pm25,    View::Co2Trend, View::Pm25Trend,
                        View::TempTrend, View::RhTrend, View::System,   View::Summary};
  for (const View view : order) {
    CHECK(ui_model::handle(state, Input::Right).redraw == Redraw::Fast);
    CHECK(state.view == view);
  }

  CHECK(ui_model::handle(state, Input::Left).redraw == Redraw::Fast);
  CHECK(state.view == View::System);
  ui_model::handle(state, Input::Right);
  CHECK(state.view == View::Summary);
}

TEST_CASE("Home: middle and hold change nothing", "[oneopenair][ui_model]") {
  ui_model::State state;
  ui_model::handle(state, Input::Right);
  CHECK(ui_model::handle(state, Input::Middle).redraw == Redraw::None);
  CHECK(ui_model::handle(state, Input::Hold).redraw == Redraw::None);
  CHECK(state.view == View::Co2);
}

TEST_CASE("Sensor status names the sensors without a valid reading", "[oneopenair][ui_model]") {
  Measures readings;
  readings.co2.co2 = 600;
  readings.pm_a.pm_25 = 5.0f;
  readings.temp_hum_a.temperature = 22.0f;
  readings.temp_hum_a.humidity = 40.0f;
  readings.tvoc_nox.tvoc_raw = 30000;
  readings.pressure.pressure = 1013.0f;
  char status[48];
  ui_model::sensor_status(status, sizeof(status), readings);
  CHECK(std::string(status) == "All OK");

  readings.pm_a.pm_25 = MeasuresInvalid::PM;
  ui_model::sensor_status(status, sizeof(status), readings);
  CHECK(std::string(status) == "Check PM2.5");

  readings.pressure.pressure = MeasuresInvalid::PRESSURE;
  ui_model::sensor_status(status, sizeof(status), readings);
  CHECK(std::string(status) == "Check PM2.5, hPa");
}

TEST_CASE("Air quality categories have display names", "[oneopenair][ui_model]") {
  using air_quality::Co2Category;
  using air_quality::UsAqiCategory;
  CHECK(std::string(ui_model::level_name(Co2Category::Excellent)) == "Excellent");
  CHECK(std::string(ui_model::level_name(Co2Category::NotIdeal)) == "Not ideal");
  CHECK(std::string(ui_model::level_name(Co2Category::VeryUnhealthy)) == "Very unhealthy");
  CHECK(std::string(ui_model::level_name(Co2Category::Invalid)).empty());
  CHECK(std::string(ui_model::level_name(UsAqiCategory::Good)) == "Good");
  CHECK(std::string(ui_model::level_name(UsAqiCategory::UnhealthySensitive)) ==
        "Unhealthy (sensitive)");
  CHECK(std::string(ui_model::level_name(UsAqiCategory::Hazardous)) == "Hazardous");
  CHECK(std::string(ui_model::level_name(UsAqiCategory::Invalid)).empty());
}

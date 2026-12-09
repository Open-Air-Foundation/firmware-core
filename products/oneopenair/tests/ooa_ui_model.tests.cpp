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

TEST_CASE("CO2 levels follow the LED bar ranges", "[oneopenair][ui_model]") {
  CHECK(ui_model::co2_level(400) == 1);
  CHECK(ui_model::co2_level(600) == 1);
  CHECK(ui_model::co2_level(601) == 2);
  CHECK(ui_model::co2_level(1000) == 3);
  CHECK(ui_model::co2_level(2000) == 7);
  CHECK(ui_model::co2_level(3000) == 8);
  CHECK(ui_model::co2_level(3001) == 9);
  CHECK(std::string(ui_model::co2_level_name(1)) == "Good");
  CHECK(std::string(ui_model::co2_level_name(3)) == "Moderate");
  CHECK(std::string(ui_model::co2_level_name(9)) == "Hazardous");
  CHECK(std::string(ui_model::co2_level_name(0)).empty());
  CHECK(std::string(ui_model::co2_level_name(10)).empty());
}

TEST_CASE("PM2.5 levels follow the LED bar ranges", "[oneopenair][ui_model]") {
  CHECK(ui_model::pm25_level(0.0f) == 1);
  CHECK(ui_model::pm25_level(5.0f) == 1);
  CHECK(ui_model::pm25_level(5.1f) == 2);
  CHECK(ui_model::pm25_level(35.4f) == 4);
  CHECK(ui_model::pm25_level(225.4f) == 9);
  CHECK(ui_model::pm25_level(300.0f) == 10);
  CHECK(std::string(ui_model::pm25_level_name(1)) == "Excellent");
  CHECK(std::string(ui_model::pm25_level_name(7)) == "Unhealthy");
  CHECK(std::string(ui_model::pm25_level_name(10)) == "Hazardous");
  CHECK(std::string(ui_model::pm25_level_name(11)).empty());
}

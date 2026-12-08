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
  const DisplayValues startup = ui.build_values(readings);
  CHECK(startup.screen == Screen::Diagnostic);
  CHECK_FALSE(startup.readings.co2.is_valid());

  readings.co2.co2 = 640;
  readings.temp_hum_a.humidity = 40.0f;
  const DisplayValues sample = ui.build_values(readings);
  readings.co2 = {};
  CHECK(sample.screen == Screen::Diagnostic);
  CHECK(sample.readings.co2.co2 == 640);
  CHECK(sample.readings.temp_hum_a.humidity == 40.0f);
  CHECK_FALSE(sample.readings.temp_hum_a.is_temp_valid());
  CHECK_FALSE(startup.readings.temp_hum_a.is_hum_valid());
}

TEST_CASE("The UI manager turns pad transitions into UI inputs", "[oneopenair][ui_manager]") {
  using ui_model::Screen;
  using ui_model::View;
  UIManager ui;
  REQUIRE(ui.state().screen == Screen::Home);
  REQUIRE(ui.state().view == View::Summary);

  // Left and right act on press; their release does nothing.
  ui_model::Result r = ui.handle_touch({TouchPad::Right, true}, 0);
  CHECK(r.redraw != ui_model::Redraw::None);
  CHECK(ui.state().view != View::Summary);
  r = ui.handle_touch({TouchPad::Right, false}, 10);
  CHECK(r.redraw == ui_model::Redraw::None);
  ui.handle_touch({TouchPad::Left, true}, 20);
  CHECK(ui.state().view == View::Summary);

  // A short middle touch acts on release and opens Settings.
  r = ui.handle_touch({TouchPad::Select, true}, 100);
  CHECK(r.redraw == ui_model::Redraw::None);
  CHECK(ui.state().screen == Screen::Home);
  ui.handle_touch({TouchPad::Select, false}, 100 + UIManager::kHoldMs - 1);
  CHECK(ui.state().screen == Screen::Settings);

  // A hold goes back to Home.
  ui.handle_touch({TouchPad::Select, true}, 5000);
  ui.handle_touch({TouchPad::Select, false}, 5000 + UIManager::kHoldMs);
  CHECK(ui.state().screen == Screen::Home);

  // A release without a press is ignored.
  r = ui.handle_touch({TouchPad::Select, false}, 9000);
  CHECK(r.redraw == ui_model::Redraw::None);
  CHECK(ui.state().screen == Screen::Home);
}

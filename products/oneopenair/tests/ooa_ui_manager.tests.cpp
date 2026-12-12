/**
 * AirGradient OneOpenAir — UI manager tests
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <string>
#include <variant>

#include "ui/ooa_ui_manager.h"

TEST_CASE("The UI manager builds independent Summary snapshots", "[oneopenair][ui_manager]") {
  UIManager ui;
  Measures readings{};
  const DisplayUpdate startup_update = ui.build_update(readings, 0);
  const DisplayValues &startup = startup_update.values;
  CHECK(startup.screen == Screen::Summary);
  CHECK(startup.page == 0);
  CHECK(startup.page_count == ui_model::VIEW_COUNT);
  CHECK(startup_update.refresh.refresh == Refresh::Partial);
  CHECK_FALSE(startup_update.refresh.immediate);
  CHECK_FALSE(startup.readings.co2.is_valid());

  readings.co2.co2 = 640;
  readings.temp_hum_a.humidity = 40.0f;
  const DisplayValues sample = ui.build_update(readings, 0).values;
  readings.co2 = {};
  CHECK(sample.screen == Screen::Summary);
  CHECK(sample.readings.co2.co2 == 640);
  CHECK(sample.readings.temp_hum_a.humidity == 40.0f);
  CHECK_FALSE(sample.readings.temp_hum_a.is_temp_valid());
  CHECK_FALSE(startup.readings.temp_hum_a.is_hum_valid());
}

TEST_CASE("The UI manager turns touch actions into UI inputs", "[oneopenair][ui_manager]") {
  using ui_model::View;
  UIManager ui;
  REQUIRE(ui.state().view == View::Summary);

  // Left and right act on press; their release does nothing.
  ui_model::Result r = ui.handle_touch({TouchPad::Right, TouchAction::Pressed});
  CHECK(r.redraw == ui_model::Redraw::Fast);
  CHECK(ui.state().view == View::Co2);
  r = ui.handle_touch({TouchPad::Right, TouchAction::ShortPress});
  CHECK(r.redraw == ui_model::Redraw::None);
  ui.handle_touch({TouchPad::Left, TouchAction::Pressed});
  CHECK(ui.state().view == View::Summary);

  // The middle pad acts on its short or long press, not on the press itself;
  // neither changes the Home view.
  r = ui.handle_touch({TouchPad::Select, TouchAction::Pressed});
  CHECK(r.redraw == ui_model::Redraw::None);
  r = ui.handle_touch({TouchPad::Select, TouchAction::ShortPress});
  CHECK(r.redraw == ui_model::Redraw::None);
  r = ui.handle_touch({TouchPad::Select, TouchAction::LongPress});
  CHECK(r.redraw == ui_model::Redraw::None);
  CHECK(ui.state().view == View::Summary);
}

TEST_CASE("Glance snapshots name the view, its level and the refresh", "[oneopenair][ui_manager]") {
  UIManager ui;
  Measures readings{};
  readings.co2.co2 = 900;
  readings.pm_a.pm_25 = 30.0f;

  ui.handle_touch({TouchPad::Right, TouchAction::Pressed});
  DisplayUpdate update = ui.build_update(readings, 0, ui_model::Redraw::Fast);
  CHECK(update.values.screen == Screen::Co2Glance);
  CHECK(update.values.page == 1);
  CHECK(std::string(std::get<GlanceData>(update.values.data).level) == "Acceptable");
  CHECK(update.refresh.refresh == Refresh::Fast);
  CHECK(update.refresh.immediate);

  ui.handle_touch({TouchPad::Right, TouchAction::Pressed});
  update = ui.build_update(readings, 0, ui_model::Redraw::Partial);
  CHECK(update.values.screen == Screen::Pm25Glance);
  CHECK(update.values.page == 2);
  CHECK(std::string(std::get<GlanceData>(update.values.data).level) == "Moderate");
  CHECK(update.refresh.refresh == Refresh::Partial);

  // Without a valid reading there is no level; a sensor update waits for the
  // refresh interval.
  readings.pm_a.pm_25 = MeasuresInvalid::PM;
  update = ui.build_update(readings, 0);
  CHECK(std::string(std::get<GlanceData>(update.values.data).level).empty());
  CHECK(update.refresh.refresh == Refresh::Partial);
  CHECK_FALSE(update.refresh.immediate);
}

namespace {
SensorData co2_sample(int ppm) {
  SensorData sample{};
  sample.type = SensorType::CO2;
  sample.co2.co2 = ppm;
  return sample;
}

void show(UIManager &ui, ui_model::View view) {
  while (ui.state().view != view) {
    ui.handle_touch({TouchPad::Right, TouchAction::Pressed});
  }
}
} // namespace

TEST_CASE("Trend snapshots hold one point per closed bucket", "[oneopenair][ui_manager]") {
  constexpr uint64_t BUCKET = UIManager::BUCKET_MS;
  UIManager ui;
  show(ui, ui_model::View::Co2Trend);

  DisplayValues values = ui.build_update({}, 0).values;
  CHECK(values.screen == Screen::Co2Trend);
  CHECK(std::get<TrendData>(values.data).plot.count == 0);
  CHECK(std::get<TrendData>(values.data).plot.span_min == 60);

  // The first sample opens a bucket; it becomes a point once BUCKET_MS has passed.
  ui.add_sample(co2_sample(600), 0);
  ui.add_sample(co2_sample(700), BUCKET / 2);
  CHECK(std::get<TrendData>(ui.build_update({}, BUCKET / 2).values.data).plot.count == 0);
  // A bucket without samples is a gap.
  ui.add_sample(co2_sample(900), 2 * BUCKET);
  ui.add_sample(co2_sample(1000), 3 * BUCKET);
  values = ui.build_update({}, 3 * BUCKET).values;
  REQUIRE(std::get<TrendData>(values.data).plot.count == 3);
  CHECK(std::get<TrendData>(values.data).plot.points[0] == 650);
  CHECK(std::get<TrendData>(values.data).plot.points[1] == Plot::GAP);
  CHECK(std::get<TrendData>(values.data).plot.points[2] == 900);
  CHECK(std::get<TrendData>(values.data).plot.axis_step == 100);

  // A pause longer than the span leaves at most one span of gaps.
  ui.add_sample(co2_sample(500), 1000 * BUCKET);
  values = ui.build_update({}, 1000 * BUCKET).values;
  CHECK(std::get<TrendData>(values.data).plot.count == Plot::POINTS);
  CHECK(std::get<TrendData>(values.data).plot.points[Plot::POINTS - 1] == Plot::GAP);
}

TEST_CASE("Temperature trends keep one decimal", "[oneopenair][ui_manager]") {
  UIManager ui;
  show(ui, ui_model::View::TempTrend);
  SensorData sample{};
  sample.type = SensorType::TempHum;
  sample.temp_hum.temperature = 23.46f;
  sample.temp_hum.humidity = 40.0f;
  ui.add_sample(sample, 0);
  ui.add_sample(sample, UIManager::BUCKET_MS);
  const DisplayValues values = ui.build_update({}, UIManager::BUCKET_MS).values;
  CHECK(values.screen == Screen::TempTrend);
  CHECK(std::get<TrendData>(values.data).plot.decimals == 1);
  REQUIRE(std::get<TrendData>(values.data).plot.count == 1);
  CHECK(std::get<TrendData>(values.data).plot.points[0] == 235);
}

TEST_CASE("The System snapshot carries the device and uptime", "[oneopenair][ui_manager]") {
  UIManager ui;
  DeviceInfo device;
  std::snprintf(device.serial, sizeof(device.serial), "%s", "abc123");
  device.model = "I-10PSL-DE";
  device.last_reset = "Power on";
  ui.set_device_info(device);
  show(ui, ui_model::View::System);
  const DisplayValues values = ui.build_update({}, 125 * 60 * 1000).values;
  CHECK(values.screen == Screen::System);
  CHECK(values.page == ui_model::VIEW_COUNT - 1);
  CHECK(std::string(std::get<SystemData>(values.data).device.serial) == "abc123");
  CHECK(std::string(std::get<SystemData>(values.data).device.model) == "I-10PSL-DE");
  CHECK(std::get<SystemData>(values.data).uptime_min == 125);
  CHECK(std::string(std::get<SystemData>(values.data).sensors) ==
        "Check CO2, PM2.5, T/RH, VOC, hPa");
}

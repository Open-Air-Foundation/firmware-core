/**
 * AirGradient OneOpenAir — UI model tests
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include <cstring>

#include "ui/ooa_ui_model.h"

using namespace ui_model;

namespace {

// Settings with `item` in the centre, in the carousel that holds it (the main
// one for Back).
State in_settings(Item item) {
  State s;
  s.screen = Screen::Settings;
  for (Group group : {Group::Display, Group::Network, Group::Maintenance, Group::Main}) {
    s.group = group;
    for (int i = 0; i < item_count(s); ++i) {
      if (item_at(s, i) == item) {
        s.item = i;
        return s;
      }
    }
  }
  return s;
}

} // namespace

TEST_CASE("Home: left and right step through the views and wrap around", "[oneopenair][ui_model]") {
  State s;
  s.settings.led_mode = LED_MODE_GO_IAQS;
  REQUIRE(handle(s, Input::Right).redraw == Redraw::Fast);
  REQUIRE(s.view == View::Score);
  handle(s, Input::Right);
  REQUIRE(s.view == View::Co2);
  handle(s, Input::Right);
  REQUIRE(s.view == View::Pm25);
  handle(s, Input::Right);
  REQUIRE(s.view == View::Co2Trend);
  handle(s, Input::Right);
  REQUIRE(s.view == View::Pm25Trend);
  handle(s, Input::Right);
  REQUIRE(s.view == View::TempTrend);
  handle(s, Input::Right);
  REQUIRE(s.view == View::RhTrend);
  handle(s, Input::Right);
  REQUIRE(s.view == View::System);
  handle(s, Input::Right);
  REQUIRE(s.view == View::Summary);
  handle(s, Input::Left);
  REQUIRE(s.view == View::System);
  REQUIRE(s.screen == Screen::Home);
}

TEST_CASE("Home: Score is only there while the LED bar shows GO IAQS", "[oneopenair][ui_model]") {
  State s; // LED bar on CO2
  handle(s, Input::Right);
  REQUIRE(s.view == View::Co2);
  handle(s, Input::Left);
  REQUIRE(s.view == View::Summary);
  REQUIRE_FALSE(view_shown(View::Score, s.settings));
  s.settings.led_mode = LED_MODE_GO_IAQS;
  REQUIRE(view_shown(View::Score, s.settings));

  // Switching the LED bar away from GO IAQS while Score is current goes back to Summary.
  s = in_settings(Item::LedBar);
  s.view = View::Score;
  s.settings.led_mode = LED_MODE_GO_IAQS;
  handle(s, Input::Middle);
  REQUIRE(s.settings.led_mode == LED_MODE_OFF);
  REQUIRE(s.view == View::Summary);
}

TEST_CASE("Home: middle opens Settings at Exit; Exit returns to the same view",
          "[oneopenair][ui_model]") {
  State s;
  s.view = View::Pm25;
  s.item = 3;
  const Result r = handle(s, Input::Middle);
  REQUIRE(r.redraw == Redraw::Fast);
  REQUIRE(s.screen == Screen::Settings);
  REQUIRE(item_at(s, s.item) == Item::Exit);

  handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::Home);
  REQUIRE(s.view == View::Pm25);
}

TEST_CASE("Settings carousel wraps around in both directions", "[oneopenair][ui_model]") {
  State s = in_settings(Item::Exit);
  REQUIRE(handle(s, Input::Left).redraw == Redraw::Partial);
  REQUIRE(s.item == MAIN_COUNT - 1);
  REQUIRE(handle(s, Input::Right).redraw == Redraw::Partial);
  REQUIRE(s.item == 0);
  for (int i = 0; i < MAIN_COUNT; ++i) {
    handle(s, Input::Right);
  }
  REQUIRE(s.item == 0);
  REQUIRE(wrap(0, -1, MAIN_COUNT) == MAIN_COUNT - 1);
  REQUIRE(wrap(MAIN_COUNT - 1, 1, MAIN_COUNT) == 0);
}

TEST_CASE("Display, Network and Maintenance open their own carousels; Back returns",
          "[oneopenair][ui_model]") {
  State l = in_settings(Item::Display);
  REQUIRE(l.group == Group::Main);
  handle(l, Input::Middle);
  REQUIRE(l.group == Group::Display);
  REQUIRE(std::strcmp(group_title(l), "Display") == 0);
  REQUIRE(item_count(l) == DISPLAY_COUNT);
  REQUIRE(item_at(l, 1) == Item::Theme);
  REQUIRE(std::strlen(item_value(Item::Display, l.settings)) == 0); // name only
  handle(l, Input::Middle);                                         // Back
  REQUIRE(l.group == Group::Main);
  REQUIRE(item_at(l, l.item) == Item::Display);

  State s = in_settings(Item::Network);
  REQUIRE(s.group == Group::Main);
  REQUIRE(handle(s, Input::Middle).redraw == Redraw::Fast);
  REQUIRE(s.group == Group::Network);
  REQUIRE(std::strcmp(group_title(s), "Network") == 0);
  REQUIRE(s.item == 0);
  REQUIRE(item_at(s, s.item) == Item::Back);
  REQUIRE(std::strcmp(item_name(Item::Back), "Settings") == 0); // drawn after a left chevron
  REQUIRE(std::strlen(item_value(Item::Back, s.settings)) == 0);
  handle(s, Input::Left);
  REQUIRE(s.item == NETWORK_COUNT - 1);
  REQUIRE(item_at(s, s.item) == Item::Cloud);
  handle(s, Input::Right);
  handle(s, Input::Middle); // Back
  REQUIRE(s.group == Group::Main);
  REQUIRE(item_at(s, s.item) == Item::Network);

  s = in_settings(Item::Maintenance);
  handle(s, Input::Middle);
  REQUIRE(s.group == Group::Maintenance);
  REQUIRE(std::strcmp(group_title(s), "Maintenance") == 0);
  handle(s, Input::Middle); // Back
  REQUIRE(item_at(s, s.item) == Item::Maintenance);

  // A page opened from a group returns to it.
  s = in_settings(Item::Cloud);
  REQUIRE(s.group == Group::Network);
  handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::Confirm);
  handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::Settings);
  REQUIRE(s.group == Group::Network);

  // Home opens the main carousel again.
  s = in_settings(Item::TouchTest);
  REQUIRE(s.group == Group::Maintenance);
  handle(s, Input::Hold);
  handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::Settings);
  REQUIRE(s.group == Group::Main);
  REQUIRE(s.item == 0);
}

TEST_CASE("Middle on Exit returns Home without changing settings", "[oneopenair][ui_model]") {
  State s = in_settings(Item::Exit);
  const Result r = handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::Home);
  REQUIRE(r.redraw == Redraw::Fast);
  REQUIRE_FALSE(r.settings_changed);
}

TEST_CASE("Middle cycles the centre value and reports a change", "[oneopenair][ui_model]") {
  State s = in_settings(Item::Frontlight);
  for (uint8_t expected : {1, 2, 3, 0}) {
    const Result r = handle(s, Input::Middle);
    REQUIRE(r.settings_changed);
    REQUIRE(r.redraw == Redraw::Partial);
    REQUIRE(s.settings.frontlight == expected);
  }

  s = in_settings(Item::TempUnit);
  handle(s, Input::Middle);
  REQUIRE(s.settings.fahrenheit);
  REQUIRE(std::strcmp(item_value(Item::TempUnit, s.settings), "\xc2\xb0"
                                                              "F") == 0);

  s = in_settings(Item::Refresh);
  const uint8_t before = s.settings.refresh_idx;
  handle(s, Input::Middle);
  REQUIRE(s.settings.refresh_idx == (before + 1) % REFRESH_COUNT);
}

TEST_CASE("Changing the theme asks for a full refresh", "[oneopenair][ui_model]") {
  State s = in_settings(Item::Theme);
  REQUIRE(std::strcmp(item_value(Item::Theme, s.settings), "Light") == 0);
  const Result r = handle(s, Input::Middle);
  REQUIRE(s.settings.dark);
  REQUIRE(r.redraw == Redraw::Full);
  REQUIRE(std::strcmp(item_value(Item::Theme, s.settings), "Dark") == 0);
}

TEST_CASE("Layout toggles Full and Simple after a Confirm page", "[oneopenair][ui_model]") {
  State s = in_settings(Item::Layout);
  REQUIRE(std::strcmp(item_name(Item::Layout), "Layout") == 0);
  REQUIRE(std::strcmp(item_value(Item::Layout, s.settings), "Full") == 0);
  handle(s, Input::Middle); // Confirm page
  REQUIRE(std::strcmp(confirm_question(Item::Layout, s.settings), "Switch to Simple layout?") == 0);
  handle(s, Input::Right);
  const Result r = handle(s, Input::Middle);
  REQUIRE(r.settings_changed);
  REQUIRE(r.redraw == Redraw::Fast);
  REQUIRE(s.settings.minimal);
  REQUIRE(std::strcmp(item_value(Item::Layout, s.settings), "Simple") == 0);
}

TEST_CASE("LED bar items cycle mode and brightness", "[oneopenair][ui_model]") {
  State s = in_settings(Item::LedBar);
  REQUIRE(std::strcmp(item_name(Item::LedBar), "LED bar") == 0);
  REQUIRE(std::strcmp(item_value(Item::LedBar, s.settings), "CO2") == 0);
  handle(s, Input::Middle);
  REQUIRE(std::strcmp(item_value(Item::LedBar, s.settings), "PM2.5") == 0);
  handle(s, Input::Middle);
  REQUIRE(std::strcmp(item_value(Item::LedBar, s.settings), "GO IAQS") == 0);
  handle(s, Input::Middle);
  REQUIRE(std::strcmp(item_value(Item::LedBar, s.settings), "Off") == 0);

  s = in_settings(Item::LedLevel);
  REQUIRE(std::strcmp(item_value(Item::LedLevel, s.settings), "High") == 0);
  handle(s, Input::Middle);
  REQUIRE(std::strcmp(item_value(Item::LedLevel, s.settings), "Max") == 0);
  handle(s, Input::Middle);
  REQUIRE(std::strcmp(item_value(Item::LedLevel, s.settings), "Low") == 0);
}

TEST_CASE("Alert item toggles On and Off, starting On", "[oneopenair][ui_model]") {
  State s = in_settings(Item::Alert);
  REQUIRE(std::strcmp(item_name(Item::Alert), "Unhealthy alert") == 0);
  REQUIRE(std::strcmp(item_value(Item::Alert, s.settings), "On") == 0);
  Result r = handle(s, Input::Middle);
  REQUIRE(r.settings_changed);
  REQUIRE_FALSE(s.settings.alert);
  REQUIRE(std::strcmp(item_value(Item::Alert, s.settings), "Off") == 0);
  handle(s, Input::Middle);
  REQUIRE(s.settings.alert);
}

TEST_CASE("Refresh item is named Display Refresh", "[oneopenair][ui_model]") {
  REQUIRE(std::strcmp(item_name(Item::Refresh), "Update every") == 0);
}

TEST_CASE("Plot span cycles 1 h, 24 h, 7 d and starts at 24 h", "[oneopenair][ui_model]") {
  State s = in_settings(Item::PlotSpan);
  REQUIRE(std::strcmp(item_name(Item::PlotSpan), "Graph range") == 0);
  REQUIRE(std::strcmp(item_value(Item::PlotSpan, s.settings), "24 h") == 0);
  for (const char *expected : {"7 d", "1 h", "24 h"}) {
    const Result r = handle(s, Input::Middle);
    REQUIRE(r.settings_changed);
    REQUIRE(r.redraw == Redraw::Partial);
    REQUIRE(std::strcmp(item_value(Item::PlotSpan, s.settings), expected) == 0);
  }
}

TEST_CASE("WiFi setup asks App or Hotspot first", "[oneopenair][ui_model]") {
  State s = in_settings(Item::WifiSetup);
  s.setup_hotspot = true; // left from an earlier visit
  Result r = handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::SetupChoice);
  REQUIRE_FALSE(s.setup_hotspot); // App is the default
  REQUIRE_FALSE(r.open_portal);
  REQUIRE(r.redraw == Redraw::Fast);

  r = handle(s, Input::Right);
  REQUIRE(s.setup_hotspot);
  REQUIRE(r.redraw == Redraw::Partial);
  r = handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::WifiSetup);
  REQUIRE(s.setup_hotspot);
  REQUIRE(r.open_portal);
}

TEST_CASE("WiFi setup opens over BLE; left / right switch, middle goes back",
          "[oneopenair][ui_model]") {
  State s = in_settings(Item::WifiSetup);
  REQUIRE(std::strcmp(item_name(Item::WifiSetup), "WiFi setup") == 0);
  REQUIRE(std::strcmp(item_value(Item::WifiSetup, s.settings), "Open") == 0);
  handle(s, Input::Middle);
  Result r = handle(s, Input::Middle); // App
  REQUIRE(s.screen == Screen::WifiSetup);
  REQUIRE_FALSE(s.setup_hotspot);
  REQUIRE(r.open_portal);
  REQUIRE_FALSE(r.close_portal);
  REQUIRE_FALSE(r.settings_changed);
  REQUIRE(r.redraw == Redraw::Fast);

  r = handle(s, Input::Right);
  REQUIRE(s.screen == Screen::WifiSetup);
  REQUIRE(s.setup_hotspot);
  REQUIRE(r.switch_portal);
  REQUIRE_FALSE(r.close_portal);
  REQUIRE(r.redraw == Redraw::Fast);

  r = handle(s, Input::Left);
  REQUIRE_FALSE(s.setup_hotspot);
  REQUIRE(r.switch_portal);

  r = handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::Settings);
  REQUIRE(item_at(s, s.item) == Item::WifiSetup);
  REQUIRE(r.close_portal);
  REQUIRE_FALSE(r.switch_portal);
  REQUIRE(r.redraw == Redraw::Fast);
}

TEST_CASE("Connection Offline turns WiFi off and asks for a restart", "[oneopenair][ui_model]") {
  State s = in_settings(Item::Wifi);
  REQUIRE(std::strcmp(item_name(Item::Wifi), "Connection") == 0);
  REQUIRE(std::strcmp(item_value(Item::Wifi, s.settings), "Online") == 0);
  handle(s, Input::Middle);
  handle(s, Input::Right);
  Result r = handle(s, Input::Middle);
  REQUIRE(s.settings.offline);
  REQUIRE(r.settings_changed);
  REQUIRE(r.restart);
  REQUIRE(std::strcmp(item_value(Item::Wifi, s.settings), "Offline") == 0);

  s = in_settings(Item::WifiSetup);
  s.settings.offline = true;
  handle(s, Input::Middle);
  r = handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::WifiSetup);
  REQUIRE_FALSE(r.open_portal);
  r = handle(s, Input::Right);
  REQUIRE_FALSE(r.switch_portal);
}

TEST_CASE("Cloud toggles without a restart and starts on", "[oneopenair][ui_model]") {
  State s = in_settings(Item::Cloud);
  REQUIRE(std::strcmp(item_name(Item::Cloud), "Cloud") == 0);
  REQUIRE(std::strcmp(item_value(Item::Cloud, s.settings), "On") == 0);
  handle(s, Input::Middle);
  handle(s, Input::Right);
  const Result r = handle(s, Input::Middle);
  REQUIRE_FALSE(s.settings.cloud);
  REQUIRE(r.settings_changed);
  REQUIRE_FALSE(r.restart);
  REQUIRE(std::strcmp(item_value(Item::Cloud, s.settings), "Off") == 0);
}

TEST_CASE("WiFi, Cloud and Layout ask on a Confirm page; No is the default",
          "[oneopenair][ui_model]") {
  for (Item item : {Item::Wifi, Item::Cloud, Item::Layout}) {
    State s = in_settings(item);
    const Settings before = s.settings;
    REQUIRE(needs_confirm(item));
    Result r = handle(s, Input::Middle);
    REQUIRE(s.screen == Screen::Confirm);
    REQUIRE(s.confirm_item == item);
    REQUIRE_FALSE(s.confirm_yes);
    REQUIRE_FALSE(r.settings_changed);
    REQUIRE(r.redraw == Redraw::Fast);
    REQUIRE(std::strlen(confirm_question(item, s.settings)) > 0);
    REQUIRE(std::strlen(confirm_detail(item, s.settings)) > 0);

    r = handle(s, Input::Right);
    REQUIRE(s.confirm_yes);
    REQUIRE(r.redraw == Redraw::Partial);
    r = handle(s, Input::Left);
    REQUIRE_FALSE(s.confirm_yes);

    r = handle(s, Input::Middle); // No
    REQUIRE(s.screen == Screen::Settings);
    REQUIRE(item_at(s, s.item) == item);
    REQUIRE_FALSE(r.settings_changed);
    REQUIRE_FALSE(r.restart);
    REQUIRE(s.settings.offline == before.offline);
    REQUIRE(s.settings.cloud == before.cloud);
    REQUIRE(s.settings.minimal == before.minimal);
  }
  for (Item item : {Item::Frontlight, Item::TempUnit, Item::Theme}) {
    REQUIRE_FALSE(needs_confirm(item));
  }
}

TEST_CASE("Confirm questions follow the current value", "[oneopenair][ui_model]") {
  Settings s;
  REQUIRE(std::strcmp(confirm_question(Item::Wifi, s), "Go offline?") == 0);
  s.offline = true;
  REQUIRE(std::strcmp(confirm_question(Item::Wifi, s), "Go online?") == 0);
  REQUIRE(std::strcmp(confirm_question(Item::Cloud, s), "Disable cloud?") == 0);
  s.minimal = true;
  REQUIRE(std::strcmp(confirm_question(Item::Layout, s), "Switch to Full layout?") == 0);
}

TEST_CASE("Hold goes back to Home from every page", "[oneopenair][ui_model]") {
  State s;
  REQUIRE(handle(s, Input::Hold).redraw == Redraw::Full); // a full refresh on Home
  s.view = View::Pm25;
  REQUIRE(handle(s, Input::Hold).redraw == Redraw::Full);
  REQUIRE(s.screen == Screen::Home);
  REQUIRE(s.view == View::Summary);

  s = in_settings(Item::Theme);
  s.view = View::Pm25;
  Result r = handle(s, Input::Hold);
  REQUIRE(s.screen == Screen::Home);
  REQUIRE(s.view == View::Pm25);
  REQUIRE(r.redraw == Redraw::Fast);
  REQUIRE_FALSE(r.close_portal);
  REQUIRE_FALSE(r.settings_changed);

  s = in_settings(Item::WifiSetup);
  handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::SetupChoice);
  r = handle(s, Input::Hold);
  REQUIRE(s.screen == Screen::Home);
  REQUIRE_FALSE(r.close_portal);

  s = in_settings(Item::WifiSetup);
  handle(s, Input::Middle);
  handle(s, Input::Middle);
  r = handle(s, Input::Hold);
  REQUIRE(s.screen == Screen::Home);
  REQUIRE(r.close_portal);

  s = in_settings(Item::Cloud);
  handle(s, Input::Middle);
  handle(s, Input::Right);
  r = handle(s, Input::Hold);
  REQUIRE(s.screen == Screen::Home);
  REQUIRE_FALSE(r.settings_changed);
  REQUIRE(s.settings.cloud);
}

TEST_CASE("CO2 calibration and Firmware update confirm, then open the Status page",
          "[oneopenair][ui_model]") {
  for (Item item : {Item::Co2Calibration, Item::FirmwareUpdate}) {
    State s = in_settings(item);
    handle(s, Input::Middle);
    REQUIRE(s.screen == Screen::Confirm);
    Result r = handle(s, Input::Middle); // No is chosen first
    REQUIRE(s.screen == Screen::Settings);
    REQUIRE_FALSE(r.start_calibration);
    REQUIRE_FALSE(r.start_update);

    handle(s, Input::Middle);
    handle(s, Input::Right);
    r = handle(s, Input::Middle);
    REQUIRE(s.screen == Screen::Status);
    REQUIRE(s.status_item == item);
    REQUIRE(r.start_calibration == (item == Item::Co2Calibration));
    REQUIRE(r.start_update == (item == Item::FirmwareUpdate));
    REQUIRE_FALSE(r.settings_changed);

    REQUIRE_FALSE(r.leave_calibration);
    r = handle(s, Input::Left); // ignored on the Status page
    REQUIRE(s.screen == Screen::Status);
    REQUIRE(r.redraw == Redraw::None);
    r = handle(s, Input::Middle);
    REQUIRE(s.screen == Screen::Settings);
    REQUIRE(r.leave_calibration == (item == Item::Co2Calibration));
  }
}

TEST_CASE("CO2 ABC cycles 1, 8, 30, 90, 180 days and Off; 8 days by default",
          "[oneopenair][ui_model]") {
  State s = in_settings(Item::Co2Abc);
  REQUIRE(s.group == Group::Maintenance);
  REQUIRE(std::strcmp(item_name(Item::Co2Abc), "CO2 ABC") == 0);
  REQUIRE(std::strcmp(item_value(Item::Co2Abc, s.settings), "8 days") == 0);
  for (const char *expected : {"30 days", "90 days", "180 days", "Off", "1 day", "8 days"}) {
    const Result r = handle(s, Input::Middle);
    REQUIRE(r.settings_changed);
    REQUIRE(std::strcmp(item_value(Item::Co2Abc, s.settings), expected) == 0);
  }
  REQUIRE(ABC_DAYS[ABC_COUNT - 1] == 0);
}

TEST_CASE("PM unit switches between ug/m3 and US AQI", "[oneopenair][ui_model]") {
  State s = in_settings(Item::PmUnit);
  REQUIRE(s.group == Group::Display);
  REQUIRE(std::strcmp(item_name(Item::PmUnit), "PM unit") == 0);
  REQUIRE(std::strcmp(item_value(Item::PmUnit, s.settings), "\xc2\xb5g/m\xc2\xb3") == 0);
  const Result r = handle(s, Input::Middle);
  REQUIRE(r.settings_changed);
  REQUIRE(s.settings.us_aqi);
  REQUIRE(std::strcmp(item_value(Item::PmUnit, s.settings), "US AQI") == 0);
}

TEST_CASE("Factory reset asks first, then resets", "[oneopenair][ui_model]") {
  State s = in_settings(Item::FactoryReset);
  REQUIRE(s.group == Group::Maintenance);
  handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::Confirm);
  REQUIRE(std::strcmp(confirm_question(Item::FactoryReset, s.settings), "Factory reset?") == 0);
  REQUIRE(std::strlen(item_value(Item::FactoryReset, s.settings)) == 0); // name only, as Exit
  REQUIRE(std::strlen(item_value(Item::Exit, s.settings)) == 0);
  handle(s, Input::Right);
  const Result r = handle(s, Input::Middle);
  REQUIRE(r.factory_reset);
}

TEST_CASE("Touch test counts each pad; Hold returns to Settings", "[oneopenair][ui_model]") {
  State s = in_settings(Item::TouchTest);
  handle(s, Input::Middle);
  REQUIRE(s.screen == Screen::TouchTest);
  handle(s, Input::Left);
  handle(s, Input::Middle);
  handle(s, Input::Middle);
  const Result r = handle(s, Input::Right);
  REQUIRE(r.redraw == Redraw::Partial);
  REQUIRE(s.touch_counts[0] == 1);
  REQUIRE(s.touch_counts[1] == 2);
  REQUIRE(s.touch_counts[2] == 1);
  handle(s, Input::Hold);
  REQUIRE(s.screen == Screen::Settings);
  handle(s, Input::Middle); // opens again with the counts cleared
  REQUIRE(s.touch_counts[1] == 0);
}

TEST_CASE("Pad LEDs cycle the timeout", "[oneopenair][ui_model]") {
  Result r;
  State s = in_settings(Item::PadLeds);
  REQUIRE(std::strcmp(item_value(Item::PadLeds, s.settings), "Always on") == 0);
  for (const char *expected : {"10 s", "30 s", "60 s", "Always on"}) {
    r = handle(s, Input::Middle);
    REQUIRE(r.settings_changed);
    REQUIRE(std::strcmp(item_value(Item::PadLeds, s.settings), expected) == 0);
  }
}

/**
 * AirGradient Go — UIManager unit tests
 *
 * Covers the host-testable surface of UIManager (pure state machine):
 *
 * Navigation      — Home → MainMenu → Settings groups / About / Confirm,
 *                   Back/Exit transitions, cursor positions after return.
 *
 * Metric cycling  — browse_metric via TouchUp/Down on Home screen, wrapping
 *                   through all eligible metrics and the no-selection dashboard.
 *
 * Settings choice — open choice screen, apply selection, verify
 *                   UIAction::SettingsChanged returned.
 *
 * Snackbar        — show, arm deadline, expire.
 *
 * sync_settings   — GoSettings → internal settings state round-trip.
 *
 * Chart extraction — populate_chart with MeasuresAGo cache.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <string>
#include <initializer_list>
#include <limits>

#include "go_ui.h"

// ============================================================================
// Helpers
// ============================================================================

static constexpr UIManager::Config DEFAULT_UI_CONFIG = {
    .firmware_version = "0.1.0",
    .serial_number = "AABBCCDDEEFF",
    .capabilities = board_capabilities(BoardVariant::V1),
};

/// Build a minimal BuildContext with default invalid sensor data.
static BuildContext make_default_ctx() {
  static Measures empty_measures{};
  return BuildContext{
      .sensor_data = empty_measures,
      .connectivity = {.gps_enabled = true},
      .locked = false,
  };
}

TEST_CASE("UI status header preserves clock validity independently of connectivity",
          "[ui][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  auto ctx = make_default_ctx();
  ctx.datetime_valid = GENERATE(false, true);
  ctx.connectivity = {};
  const auto values = ui.build_values(ctx);
  CHECK(values.header.datetime_valid == ctx.datetime_valid);
}

TEST_CASE("UI status header preserves active logging state", "[ui][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  auto ctx = make_default_ctx();
  ctx.logging_active = GENERATE(false, true);
  const auto values = ui.build_values(ctx);
  CHECK(values.header.logging_active == ctx.logging_active);
}

/// Simulate a short press from the given source.
static UIActionResult press(UIManager &ui, InputSource source) {
  return ui.handle_input(source, InputType::ShortPress);
}

/// Simulate a TouchEnter long-press (exit menu to Home).
static UIActionResult long_press(UIManager &ui) {
  return ui.handle_input(InputSource::TouchEnter, InputType::LongPress);
}

/// Simulate a TouchEnter double-press (back one level).
static UIActionResult double_press(UIManager &ui) {
  return ui.handle_input(InputSource::TouchEnter, InputType::DoublePress);
}

/// Select a visible row by label prefix without depending on its position.
static void select_row(UIManager &ui, const std::string &prefix,
                       const BuildContext &ctx = make_default_ctx()) {
  for (uint8_t step = 0; step < MAX_LIST_ROWS; ++step) {
    const auto values = ui.build_values(ctx);
    REQUIRE(values.list.selected_row < values.list.row_count);
    if (std::string(values.list.rows[values.list.selected_row].text).rfind(prefix, 0) == 0)
      return;
    press(ui, InputSource::TouchDown);
  }
  FAIL("Menu row not found: " << prefix);
}

static UIActionResult open_row(UIManager &ui, const std::string &prefix,
                               const BuildContext &ctx = make_default_ctx()) {
  select_row(ui, prefix, ctx);
  return press(ui, InputSource::TouchEnter);
}

/// Home -> MainMenu -> Settings (cursor at Operations).
static void go_to_settings(UIManager &ui) {
  REQUIRE(ui.current_screen() == Screen::Home);
  press(ui, InputSource::TouchEnter);
  open_row(ui, "Settings");
  REQUIRE(ui.current_screen() == Screen::Settings);
}

static void go_to_group(UIManager &ui, const char *group) {
  go_to_settings(ui);
  open_row(ui, group);
}

static void go_to_measure_interval(UIManager &ui) {
  go_to_group(ui, "Operations");
  select_row(ui, "Tracking int.");
}

static void open_measure_interval_choice(UIManager &ui) {
  go_to_measure_interval(ui);
  press(ui, InputSource::TouchEnter);
}

static void check_rows(UIManager &ui, std::initializer_list<const char *> expected,
                       const BuildContext &ctx = make_default_ctx()) {
  const auto values = ui.build_values(ctx);
  REQUIRE(values.list.row_count == expected.size());
  uint8_t row = 0;
  for (const char *text : expected)
    CHECK(std::string(values.list.rows[row++].text) == text);
}

TEST_CASE("UIManager: agreed menu hierarchy", "[UIManager][nav][redesign]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  press(ui, InputSource::TouchEnter);
  check_rows(ui, {"Exit Menu", "Start Tracking", "Settings"});
  open_row(ui, "Settings");
  check_rows(ui, {"Exit", "Back", "Operations", "Wi-Fi", "Display & Touch", "Setup Guide",
                  "About Device", "Hardware Test", "Clear Data"});
  CHECK(ui.build_values(make_default_ctx()).list.selected_row == 2);
  open_row(ui, "Wi-Fi");
  check_rows(ui, {"Exit", "Back", "Wi-Fi: Off", "Home Assistant: Off"});
  double_press(ui);
  REQUIRE(ui.current_screen() == Screen::Settings);
  CHECK(ui.build_values(make_default_ctx()).list.selected_row == 3);
  open_row(ui, "Operations");
  auto values = ui.build_values(make_default_ctx());
  check_rows(ui, {"Exit", "Back", "Idle int. 5m", "Tracking int. 10s", "GPS: When tracking",
                  "Auto Lock: 10s", "CO2 Calibration", "Buzzer: Off", "Log Measurement Off"});
  double_press(ui);
  open_row(ui, "Display & Touch");
  check_rows(ui, {"Exit", "Back", "Pinned Chart", "Temperature Unit: C", "Altitude Unit: m",
                  "PM Display: ug/m3", "LED Indicator: AQI", "LED Brightness", "Touch LED: Off"});
  double_press(ui);
  open_row(ui, "Hardware Test");
  check_rows(ui, {"Exit", "Back", "Peripheral Test", "GPS Test", "Accelerometer Test",
                  "Battery Calibration", "Play Melody"});
}

TEST_CASE("UIManager: V2 hides Touch LED without breaking Display & Touch navigation",
          "[UIManager][settings][v2]") {
  auto config = DEFAULT_UI_CONFIG;
  config.capabilities = board_capabilities(BoardVariant::V2);
  UIManager ui(config);
  go_to_group(ui, "Display & Touch");

  check_rows(ui, {"Exit", "Back", "Pinned Chart", "Temperature Unit: C", "Altitude Unit: m",
                  "PM Display: ug/m3", "LED Indicator: AQI", "LED Brightness"});

  select_row(ui, "LED Brightness");
  press(ui, InputSource::TouchDown);
  auto values = ui.build_values(make_default_ctx());
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Exit");
  press(ui, InputSource::TouchUp);
  values = ui.build_values(make_default_ctx());
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "LED Brightness");

  press(ui, InputSource::TouchEnter);
  REQUIRE(ui.current_screen() == Screen::SettingsChoice);
  CHECK(open_row(ui, "Dim").action == UIAction::SettingsChanged);
  REQUIRE(ui.current_screen() == Screen::DisplayTouch);
  values = ui.build_values(make_default_ctx());
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "LED Brightness");

  GoSettings settings{};
  ui.apply_to_settings(settings);
  CHECK(settings.back_led_brightness == LedBrightness::Dim);
  CHECK(settings.touch_led_intensity == TouchLedIntensity::Off);
}

TEST_CASE("UIManager: Idle interval menu edits only its own preference",
          "[UIManager][settings][interval]") {
  const int intervals[] = {300, 900, 3600};
  const char *labels[] = {"5m", "15m", "1h"};
  for (uint8_t from = 0; from < 3; ++from) {
    for (uint8_t to = 0; to < 3; ++to) {
      UIManager ui(DEFAULT_UI_CONFIG);
      GoSettings settings;
      settings.wifi_enabled = false;
      settings.tracking_interval_seconds = 17;
      settings.idle_interval_seconds = intervals[from];
      ui.sync_settings(settings);
      go_to_group(ui, "Operations");
      select_row(ui, "Idle int.");
      auto values = ui.build_values(make_default_ctx());
      CHECK(std::string(values.list.rows[values.list.selected_row].text) ==
            std::string("Idle int. ") + labels[from]);
      press(ui, InputSource::TouchEnter);
      check_rows(ui, {"Exit", "Back", "5m", "15m", "1h"});
      CHECK(ui.build_values(make_default_ctx()).list.selected_row == from + 2);
      CHECK(open_row(ui, labels[to]).action == UIAction::SettingsChanged);
      ui.apply_to_settings(settings);
      CHECK(settings.tracking_interval_seconds == 17);
      CHECK(settings.idle_interval_seconds == intervals[to]);
      CHECK(ui.build_values(make_default_ctx()).home.show_temp_hum == (intervals[to] >= 300));

      // Tracking keeps its exact custom preference.
      settings.wifi_enabled = false;
      ui.sync_settings(settings);
      ui.reset_to_home();
      open_measure_interval_choice(ui);
      values = ui.build_values(make_default_ctx());
      CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Custom (17s)");
      CHECK(open_row(ui, "30s").action == UIAction::SettingsChanged);
      ui.apply_to_settings(settings);
      CHECK(settings.tracking_interval_seconds == 30);
      CHECK(settings.idle_interval_seconds == intervals[to]);
    }
  }
}

TEST_CASE("UIManager: custom Idle interval is preserved or replaced by a valid fixed choice",
          "[UIManager][settings][interval]") {
  for (const auto *choice : {"Custom (420s)", "5m", "15m", "1h"}) {
    CAPTURE(choice);
    UIManager ui(DEFAULT_UI_CONFIG);
    GoSettings settings;
    settings.idle_interval_seconds = 420;
    settings.tracking_interval_seconds = 17;
    ui.sync_settings(settings);
    go_to_group(ui, "Operations");
    open_row(ui, "Idle int.");
    check_rows(ui, {"Exit", "Back", "Custom (420s)", "5m", "15m", "1h"});
    CHECK(ui.build_values(make_default_ctx()).list.selected_row == 2);
    CHECK(open_row(ui, choice).action == UIAction::SettingsChanged);
    ui.apply_to_settings(settings);
    const std::string selected = choice;
    CHECK(settings.idle_interval_seconds == (selected == "5m"    ? 300
                                             : selected == "15m" ? 900
                                             : selected == "1h"  ? 3600
                                                                 : 420));
    CHECK(settings.tracking_interval_seconds == 17);
    open_row(ui, "Idle int.");
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == choice);
  }
}

TEST_CASE("UIManager: group choice returns and exit gestures", "[UIManager][nav][redesign]") {
  struct ChoiceCase {
    const char *group;
    const char *setting;
    const char *option;
    Screen parent;
  };
  const ChoiceCase choices[] = {
      {"Operations", "Tracking int.", "10s", Screen::Operations},
      {"Operations", "GPS:", "Always Off", Screen::Operations},
      {"Operations", "Buzzer:", "On", Screen::Operations},
      {"Operations", "Log Measurement", "On", Screen::Operations},
      {"Display & Touch", "PM Display:", "USAQI", Screen::DisplayTouch},
      {"Operations", "Auto Lock:", "60 Seconds", Screen::Operations},

  };
  for (const auto &choice : choices) {
    DYNAMIC_SECTION(choice.setting) {
      UIManager ui(DEFAULT_UI_CONFIG);
      GoSettings settings{};
      settings.wifi_enabled = true;
      ui.sync_settings(settings);
      go_to_group(ui, choice.group);
      open_row(ui, choice.setting);
      const auto result = open_row(ui, choice.option);
      CHECK(result.action == UIAction::SettingsChanged);
      CHECK(ui.current_screen() == choice.parent);
      const auto values = ui.build_values(make_default_ctx());
      CHECK(std::string(values.list.rows[values.list.selected_row].text).rfind(choice.setting, 0) ==
            0);
      press(ui, InputSource::TouchEnter);
      const auto selected = ui.build_values(make_default_ctx());
      CHECK(std::string(selected.list.rows[selected.list.selected_row].text) == choice.option);
      CHECK(open_row(ui, "Back").action == UIAction::None);
      CHECK(ui.current_screen() == choice.parent);
      CHECK(long_press(ui).action == UIAction::None);
      CHECK(ui.current_screen() == Screen::Home);
    }
  }
}

TEST_CASE("UIManager: Play Melody belongs to Hardware Test", "[UIManager][hwtest][melody]") {
  for (const char *melody : {"Chime", "Tetris"}) {
    UIManager ui(DEFAULT_UI_CONFIG);
    go_to_group(ui, "Hardware Test");
    open_row(ui, "Play Melody");
    check_rows(ui, {"Exit", "Back", "Chime", "Tetris"});
    CHECK_FALSE(ui.is_hardware_test_screen()); // retain ordinary choice auto-lock policy
    const auto result = open_row(ui, melody);
    CHECK(result.action == UIAction::PlayMelody);
    CHECK(result.melody ==
          (std::string(melody) == "Chime" ? MelodySelect::Chime : MelodySelect::Tetris));
    REQUIRE(ui.current_screen() == Screen::HardwareTest);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Play Melody");
    press(ui, InputSource::TouchEnter);
    CHECK(double_press(ui).action == UIAction::None);
    CHECK(ui.current_screen() == Screen::HardwareTest);
  }
}

TEST_CASE("UIManager: group summaries fit the current list font",
          "[UIManager][settings][display]") {
  // 128 px canvas, 10 px text inset, and 6 px per character.
  static constexpr size_t MAX_VISIBLE_LABEL_CHARS = 19;
  for (const char *group : {"Operations", "Display & Touch", "Hardware Test"}) {
    UIManager ui(DEFAULT_UI_CONFIG);
    GoSettings settings{};
    settings.tracking_interval_seconds = 3599;
    settings.use_fahrenheit = true;
    settings.use_feet = true;
    settings.gps_mode = GpsMode::OnWhenTracking;
    settings.auto_lock_seconds = 60;
    settings.back_led_brightness = LedBrightness::Bright;
    settings.touch_led_intensity = TouchLedIntensity::Bright;
    ui.sync_settings(settings);
    go_to_group(ui, group);
    const auto values = ui.build_values(make_default_ctx());
    for (uint8_t row = 0; row < values.list.row_count; ++row)
      CHECK(std::string(values.list.rows[row].text).size() <= MAX_VISIBLE_LABEL_CHARS);
  }
}

// ============================================================================
// Navigation
// ============================================================================

TEST_CASE("UIManager: basic navigation", "[UIManager][nav]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  SECTION("starts on Home screen") { CHECK(ui.current_screen() == Screen::Home); }

  SECTION("TouchEnter on Home opens MainMenu") {
    press(ui, InputSource::TouchEnter);

    CHECK(ui.current_screen() == Screen::MainMenu);
  }

  SECTION("Exit from MainMenu goes to Home") {
    press(ui, InputSource::TouchEnter); // Home → MainMenu (cursor at 0 = Exit)
    press(ui, InputSource::TouchEnter); // Exit → Home

    CHECK(ui.current_screen() == Screen::Home);
  }

  SECTION("Settings from MainMenu") {
    go_to_settings(ui);
    CHECK(ui.current_screen() == Screen::Settings);
  }

  SECTION("About Device from Settings reuses the existing page") {
    go_to_group(ui, "About Device");
    CHECK(ui.current_screen() == Screen::About);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.about.title) == "AirGradient Go");
    CHECK(std::string(values.about.firmware) == "Firmware 0.1.0");
    CHECK(std::string(values.about.serial) == "Serial AABBCCDDEEFF");
    CHECK(std::string(values.about.hardware) == "Open Source Hardware");
  }

  SECTION("Back from Settings goes to MainMenu") {
    go_to_settings(ui);
    open_row(ui, "Back");
    CHECK(ui.current_screen() == Screen::MainMenu);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Settings");
  }

  SECTION("Exit from Settings goes to Home") {
    go_to_settings(ui);
    open_row(ui, "Exit");
    CHECK(ui.current_screen() == Screen::Home);
  }

  SECTION("Back from About goes to Settings") {
    go_to_group(ui, "About Device");
    press(ui, InputSource::TouchEnter);
    CHECK(ui.current_screen() == Screen::Settings);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "About Device");
  }
}

// ============================================================================
// First-boot Getting Started guide
// ============================================================================

TEST_CASE("UIManager: Getting Started via Settings -> Setup Guide", "[UIManager][onboarding]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  SECTION("Setup Guide row opens Getting Started; Back returns to Settings") {
    go_to_settings(ui);
    open_row(ui, "Setup Guide");

    CHECK(ui.current_screen() == Screen::GettingStarted);

    // Settings entry: action row reads "Back" and the setup QR is published.
    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    REQUIRE(v.list.row_count == 1);
    CHECK(std::string(v.list.rows[0].text) == "Back");
    CHECK_FALSE(v.getting_started_from_boot);
    REQUIRE(v.qr != nullptr);
    CHECK(v.qr->size() > 0);

    // Back → Settings (cursor on Setup Guide row); no application action.
    UIActionResult result = press(ui, InputSource::TouchEnter);
    CHECK(result.action == UIAction::None);
    CHECK(ui.current_screen() == Screen::Settings);
    v = ui.build_values(ctx);
    REQUIRE(v.list.selected_row < v.list.row_count);
    CHECK(std::string(v.list.rows[v.list.selected_row].text) == "Setup Guide");
  }
}

TEST_CASE("UIManager: Getting Started boot entry emits AckOnboarding", "[UIManager][onboarding]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.show_getting_started(/*from_boot=*/true);
  CHECK(ui.current_screen() == Screen::GettingStarted);

  // Boot entry: action row names the hold gesture.
  auto ctx = make_default_ctx();
  DisplayValues v = ui.build_values(ctx);
  REQUIRE(v.list.row_count == 1);
  CHECK(std::string(v.list.rows[0].text) == "Hold menu to start");
  CHECK(v.getting_started_from_boot);
  REQUIRE(v.qr != nullptr);

  CHECK(press(ui, InputSource::TouchEnter).action == UIAction::None);
  CHECK(double_press(ui).action == UIAction::None);
  CHECK(press(ui, InputSource::TouchUp).action == UIAction::None);
  CHECK(press(ui, InputSource::TouchDown).action == UIAction::None);
  CHECK(ui.current_screen() == Screen::GettingStarted);

  // Menu hold returns AckOnboarding; the orchestrator owns the
  // subsequent screen transition, so the screen stays put here.
  UIActionResult result = long_press(ui);
  CHECK(result.action == UIAction::AckOnboarding);
  CHECK(ui.current_screen() == Screen::GettingStarted);
}

// ============================================================================
// Wrap-around navigation
// ============================================================================

TEST_CASE("UIManager: grouped menus wrap and return to their parent",
          "[UIManager][nav][settings]") {
  struct MenuCase {
    const char *group;
    Screen screen;
    const char *first;
    const char *last;
    uint8_t count;
  };
  const MenuCase cases[] = {
      {nullptr, Screen::Settings, "Operations", "Clear Data", 9},
      {"Operations", Screen::Operations, "Idle int.", "Log Measurement Off", 9},
      {"Wi-Fi", Screen::WifiSettings, "Wi-Fi: Off", "Home Assistant: Off", 4},
      {"Display & Touch", Screen::DisplayTouch, "Pinned Chart", "Touch LED: Off", 9},
      {"Hardware Test", Screen::HardwareTest, "Peripheral Test", "Play Melody", 7},
  };
  for (const auto &item : cases) {
    DYNAMIC_SECTION(item.last) {
      UIManager ui(DEFAULT_UI_CONFIG);
      go_to_settings(ui);
      if (item.group != nullptr)
        open_row(ui, item.group);
      REQUIRE(ui.current_screen() == item.screen);
      auto values = ui.build_values(make_default_ctx());
      REQUIRE(values.list.row_count == item.count);
      CHECK(values.list.selected_row == 2);
      CHECK(std::string(values.list.rows[values.list.selected_row].text).rfind(item.first, 0) == 0);
      CHECK(ui.is_on_menu_screen());
      press(ui, InputSource::TouchUp); // First content row -> Back
      press(ui, InputSource::TouchUp); // Back -> Exit
      press(ui, InputSource::TouchUp); // Exit -> last item
      values = ui.build_values(make_default_ctx());
      CHECK(std::string(values.list.rows[values.list.selected_row].text) == item.last);
      press(ui, InputSource::TouchDown); // last -> Exit
      CHECK(ui.build_values(make_default_ctx()).list.selected_row == 0);
      press(ui, InputSource::TouchDown); // Exit -> Back
      CHECK(press(ui, InputSource::TouchEnter).action == UIAction::None);
      CHECK(ui.current_screen() == (item.group ? Screen::Settings : Screen::MainMenu));
      values = ui.build_values(make_default_ctx());
      CHECK(std::string(values.list.rows[values.list.selected_row].text) ==
            (item.group ? item.group : "Settings"));
      press(ui, InputSource::TouchEnter); // Reopening resets to the first content row.
      CHECK(ui.current_screen() == item.screen);
      CHECK(ui.build_values(make_default_ctx()).list.selected_row == 2);
    }
  }
}

TEST_CASE("UIManager: TagList wrap-around navigation", "[UIManager][nav][taglist]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  // TagList has 12 indices: Exit(0), Back(1), tags(2..11).
  // set_screen places cursor at default index (1 = Back).
  ui.set_screen(Screen::TagList);
  REQUIRE(ui.current_screen() == Screen::TagList);

  SECTION("Down past last tag wraps to Exit") {
    // Cursor starts at 1 (Back). Navigate down 10 times to reach index 11.
    for (int i = 0; i < 10; ++i) {
      press(ui, InputSource::TouchDown);
    }

    // One more Down wraps to 0 (Exit).
    press(ui, InputSource::TouchDown);

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(v.list.selected_row == 0); // Exit row
  }

  SECTION("Up past Exit wraps to last tag") {
    press(ui, InputSource::TouchUp); // 1→0 (Exit)
    press(ui, InputSource::TouchUp); // 0→11 (wrap to last tag)

    // Verify we wrapped — pressing Down should go back to 0.
    press(ui, InputSource::TouchDown); // 11→0
    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(v.list.selected_row == 0); // Exit row
  }
}

// ============================================================================
// Metric cycling
// ============================================================================

TEST_CASE("UIManager: metric cycling on Home", "[UIManager][metric]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  GoSettings settings{};
  settings.tracking_interval_seconds = 300;
  ui.sync_settings(settings);

  SECTION("starts with Metric::None") {
    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);

    CHECK(v.home.active_metric == Metric::None);
  }

  SECTION("TouchDown cycles forward through metrics") {
    press(ui, InputSource::TouchDown); // None → Pm25

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(v.home.active_metric == Metric::Pm25);
  }

  SECTION("TouchUp from None wraps to Altitude") {
    press(ui, InputSource::TouchUp); // None → Altitude (wraps backward)

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(v.home.active_metric == Metric::Altitude);
  }

  SECTION("full forward cycle includes all eight measurements") {
    auto check_metric = [&](Metric expected) {
      auto ctx = make_default_ctx();
      DisplayValues v = ui.build_values(ctx);
      CHECK(v.home.active_metric == expected);
    };

    check_metric(Metric::None);
    press(ui, InputSource::TouchDown);
    check_metric(Metric::Pm25);
    press(ui, InputSource::TouchDown);
    check_metric(Metric::Co2);
    press(ui, InputSource::TouchDown);
    check_metric(Metric::Temp);
    press(ui, InputSource::TouchDown);
    check_metric(Metric::Humidity);
    for (auto metric : {Metric::Tvoc, Metric::Nox, Metric::Pressure, Metric::Altitude}) {
      press(ui, InputSource::TouchDown);
      check_metric(metric);
    }
    press(ui, InputSource::TouchDown);
    check_metric(Metric::None); // wraps
  }
}

// ============================================================================
// Tracking actions
// ============================================================================

TEST_CASE("UIManager: tracking start/stop", "[UIManager][tracking]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  SECTION("Start Tracking opens duration choices before returning UIAction::StartTracking") {
    press(ui, InputSource::TouchEnter); // Home → MainMenu (cursor at 0)
    press(ui, InputSource::TouchDown);  // 0 → 1 (Start Tracking)
    auto result = press(ui, InputSource::TouchEnter);

    CHECK(result.action == UIAction::None);
    REQUIRE(ui.current_screen() == Screen::SettingsChoice);
    result = open_row(ui, "Off");
    CHECK(result.action == UIAction::StartTracking);
    CHECK(result.duration_minutes == 0);
    CHECK(ui.current_screen() == Screen::Home);
  }

  SECTION("Stop Tracking returns UIAction::StopTracking") {
    // Synchronize Recording before opening the menu; rendering is read-only.
    auto ctx = make_default_ctx();
    ctx.tracking_state = TrackingState::Recording;
    ui.sync_tracking_state(ctx.tracking_state);

    press(ui, InputSource::TouchEnter); // Home → MainMenu
    press(ui, InputSource::TouchDown);  // 0 → 1 (Tracking)
    press(ui, InputSource::TouchEnter); // Tracking submenu, Status selected
    press(ui, InputSource::TouchDown);  // Pause
    press(ui, InputSource::TouchDown);  // Stop
    auto result = press(ui, InputSource::TouchEnter);

    CHECK(result.action == UIAction::StopTracking);
    CHECK(ui.current_screen() == Screen::Home);
  }
}

TEST_CASE("UIManager: tracking submenu preserves three main rows and pause navigation",
          "[UIManager][tracking][pause]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  auto ctx = make_default_ctx();
  ctx.tracking_state = TrackingState::Recording;
  ui.sync_tracking_state(ctx.tracking_state);
  press(ui, InputSource::TouchEnter);
  press(ui, InputSource::TouchDown);
  auto main = ui.build_values(ctx);
  CHECK(main.list.row_count == 3);
  CHECK(std::string(main.list.rows[1].text) == "Tracking");
  press(ui, InputSource::TouchEnter);
  REQUIRE(ui.current_screen() == Screen::TrackingMenu);
  CHECK(ui.is_on_menu_screen());
  auto menu = ui.build_values(ctx);
  CHECK(menu.list.row_count == 6);
  CHECK(menu.list.selected_row == 2);
  CHECK(std::string(menu.list.rows[menu.list.selected_row].text) == "Status");
  check_rows(ui, {"Exit", "Back", "Status", "Pause Tracking", "Stop Tracking", "Stop after: Off"},
             ctx);
  CHECK(open_row(ui, "Back", ctx).action == UIAction::None);
  CHECK(ui.current_screen() == Screen::MainMenu);
  CHECK(ui.build_values(ctx).list.selected_row == 1);
  press(ui, InputSource::TouchEnter); // Reopen with Status selected.
  CHECK(ui.build_values(ctx).list.selected_row == 2);
  CHECK(std::string(menu.list.rows[3].text) == "Pause Tracking");
  press(ui, InputSource::TouchDown);
  CHECK(press(ui, InputSource::TouchEnter).action == UIAction::PauseTracking);
  CHECK(ui.current_screen() == Screen::Home);

  ctx.tracking_state = TrackingState::Paused;
  ui.sync_tracking_state(ctx.tracking_state);
  press(ui, InputSource::TouchEnter);
  press(ui, InputSource::TouchDown);
  press(ui, InputSource::TouchEnter);
  menu = ui.build_values(ctx);
  CHECK(menu.list.selected_row == 2);
  CHECK(std::string(menu.list.rows[3].text) == "Resume Tracking");
  CHECK(menu.header.tracking_state == TrackingState::Paused);

  SECTION("Resume returns to Home") {
    press(ui, InputSource::TouchDown);
    CHECK(press(ui, InputSource::TouchEnter).action == UIAction::ResumeTracking);
    CHECK(ui.current_screen() == Screen::Home);
  }
  SECTION("Back restores Tracking selection") {
    CHECK(open_row(ui, "Back", ctx).action == UIAction::None);
    CHECK(ui.current_screen() == Screen::MainMenu);
    CHECK(ui.build_values(ctx).list.selected_row == 1);
  }
  SECTION("remote Stop closes the obsolete submenu") {
    ui.sync_tracking_state(TrackingState::Idle);
    CHECK(ui.current_screen() == Screen::MainMenu);
  }
}

static void go_to_tracking_status(UIManager &ui, const BuildContext &ctx) {
  REQUIRE(ui.current_screen() == Screen::Home);
  ui.sync_tracking_state(ctx.tracking_state);
  press(ui, InputSource::TouchEnter);
  CHECK(open_row(ui, "Tracking", ctx).action == UIAction::None);
  REQUIRE(ui.current_screen() == Screen::TrackingMenu);
  CHECK(ui.build_values(ctx).list.selected_row == 2);
  CHECK(press(ui, InputSource::TouchEnter).action == UIAction::None);
  REQUIRE(ui.current_screen() == Screen::TrackingStatus);
}

static void check_tracking_status_layout(const DisplayValues &values) {
  REQUIRE(values.list.row_count == 9);
  CHECK(values.list.selected_row < 3);
  CHECK(values.list.show_separator_after_back);
  for (uint8_t row = 0; row < values.list.row_count; ++row) {
    const std::string text(values.list.rows[row].text);
    INFO("row " << static_cast<int>(row) << ": " << text);
    CHECK(text.size() <= 19);
    CHECK(values.list.rows[row].disabled == (row >= 3));
    for (unsigned char ch : text)
      CHECK((ch >= 32 && ch <= 126));
  }
}

TEST_CASE("UIManager: Tracking Status navigation and entry reset",
          "[UIManager][tracking][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  auto ctx = make_default_ctx();
  ctx.tracking_state = TrackingState::Recording;
  go_to_tracking_status(ui, ctx);
  CHECK(ui.is_on_menu_screen());
  CHECK_FALSE(ui.is_focus_screen());
  CHECK_FALSE(ui.is_hardware_test_screen());
  CHECK(ui.build_values(ctx).list.selected_row == 1);
  check_rows(ui,
             {"Exit", "Back", "GPS details > (1/2)", "State: Recording", "UTC: --", "Active --",
              "Elapsed --", "Points: --", "Last --"},
             ctx);

  SECTION("both views wrap only three selectable rows and switch in place") {
    for (int view = 0; view < 2; ++view) {
      for (uint8_t expected : {0, 2, 1, 0}) {
        CHECK(press(ui, InputSource::TouchUp).action == UIAction::None);
        CHECK(ui.build_values(ctx).list.selected_row == expected);
      }
      for (uint8_t expected : {1, 2, 0, 1, 2}) {
        CHECK(press(ui, InputSource::TouchDown).action == UIAction::None);
        CHECK(ui.build_values(ctx).list.selected_row == expected);
      }
      CHECK(press(ui, InputSource::TouchEnter).action == UIAction::None);
      auto values = ui.build_values(ctx);
      CHECK(values.list.selected_row == 2);
      CHECK(std::string(values.list.rows[2].text) ==
            (view == 0 ? "Session > (2/2)" : "GPS details > (1/2)"));
      check_tracking_status_layout(values);
      press(ui, InputSource::TouchUp); // Back for next cycle.
    }
  }
  SECTION("Back and double Menu restore Status and reset on reopening") {
    for (bool gesture : {false, true}) {
      open_row(ui, "GPS details", ctx);
      if (gesture)
        CHECK(double_press(ui).action == UIAction::None);
      else
        CHECK(open_row(ui, "Back", ctx).action == UIAction::None);
      REQUIRE(ui.current_screen() == Screen::TrackingMenu);
      CHECK(ui.build_values(ctx).list.selected_row == 2);
      press(ui, InputSource::TouchEnter);
      const auto values = ui.build_values(ctx);
      CHECK(values.list.selected_row == 1);
      CHECK(std::string(values.list.rows[2].text) == "GPS details > (1/2)");
    }
  }
  SECTION("Exit and long Menu return Home from either view") {
    for (bool gps_view : {false, true}) {
      for (bool gesture : {false, true}) {
        if (ui.current_screen() == Screen::Home)
          go_to_tracking_status(ui, ctx);
        if (gps_view)
          open_row(ui, "GPS details", ctx);
        if (gesture)
          CHECK(long_press(ui).action == UIAction::None);
        else
          CHECK(open_row(ui, "Exit", ctx).action == UIAction::None);
        CHECK(ui.current_screen() == Screen::Home);
      }
    }
  }
  SECTION("Home reset and explicit reentry select Session Back") {
    open_row(ui, "GPS details", ctx);
    ui.reset_to_home();
    CHECK(ui.current_screen() == Screen::Home);
    CHECK(ui.build_values(ctx).home.active_metric == Metric::None);
    ui.open_tracking_status();
    CHECK(ui.build_values(ctx).list.selected_row == 1);
    CHECK(std::string(ui.build_values(ctx).list.rows[2].text) == "GPS details > (1/2)");
  }
  SECTION("plain screen assignment preserves view and cursor until explicit entry") {
    open_row(ui, "GPS details", ctx);
    ui.set_screen(Screen::Home);
    ui.set_screen(Screen::TrackingStatus);
    const auto preserved = ui.build_values(ctx);
    CHECK(preserved.list.selected_row == 2);
    CHECK(std::string(preserved.list.rows[2].text) == "Session > (2/2)");

    // Explicit entry resets even if the screen is already Tracking Status.
    ui.open_tracking_status();
    const auto reset = ui.build_values(ctx);
    CHECK(reset.list.selected_row == 1);
    CHECK(std::string(reset.list.rows[2].text) == "GPS details > (1/2)");
  }
  SECTION("non-navigation inputs preserve the screen") {
    for (InputSource source : {InputSource::TouchUp, InputSource::TouchDown}) {
      for (InputType type : {InputType::DoublePress, InputType::LongPress}) {
        CHECK(ui.handle_input(source, type).action == UIAction::None);
        CHECK(ui.current_screen() == Screen::TrackingStatus);
        CHECK(ui.build_values(ctx).list.selected_row == 1);
      }
    }
    ui.show_snackbar("Status message");
    const auto values = ui.build_values(ctx);
    REQUIRE(values.snackbar_text != nullptr);
    CHECK(std::string(values.snackbar_text) == "Status message");
    check_tracking_status_layout(values);
  }
  SECTION("Idle synchronization immediately returns directly to MainMenu") {
    open_row(ui, "GPS details", ctx);
    ctx.tracking_state = TrackingState::Idle;
    ui.sync_tracking_state(ctx.tracking_state);
    CHECK(ui.current_screen() == Screen::MainMenu);
    CHECK(ui.build_values(ctx).list.selected_row == 1);
  }
}

TEST_CASE("UIManager: rendering does not synchronize tracking navigation",
          "[UIManager][tracking][status]") {
  for (const auto state : {TrackingState::Idle, TrackingState::Recording, TrackingState::Paused}) {
    CAPTURE(state);
    UIManager ui(DEFAULT_UI_CONFIG);
    ui.sync_tracking_state(state);
    press(ui, InputSource::TouchEnter);
    press(ui, InputSource::TouchDown);
    REQUIRE(ui.current_screen() == Screen::MainMenu);

    // A mismatched render context must not silently replace the synchronized state.
    auto ctx = make_default_ctx();
    ctx.tracking_state =
        state == TrackingState::Idle ? TrackingState::Recording : TrackingState::Idle;
    const UIManager &view = ui;
    (void)view.build_values(ctx);
    CHECK(ui.current_screen() == Screen::MainMenu);
    const auto result = press(ui, InputSource::TouchEnter);
    if (state == TrackingState::Idle) {
      CHECK(result.action == UIAction::None);
      CHECK(ui.current_screen() == Screen::SettingsChoice);
    } else {
      CHECK(result.action == UIAction::None);
      CHECK(ui.current_screen() == Screen::TrackingMenu);
      ctx.tracking_state = state;
      const auto action = open_row(ui, state == TrackingState::Recording ? "Pause" : "Resume", ctx);
      CHECK(action.action == (state == TrackingState::Recording ? UIAction::PauseTracking
                                                                : UIAction::ResumeTracking));
    }
  }
}

TEST_CASE("UIManager: Idle sync alone dismisses either tracking screen",
          "[UIManager][tracking][status]") {
  for (const auto screen : {Screen::TrackingMenu, Screen::TrackingStatus}) {
    UIManager ui(DEFAULT_UI_CONFIG);
    ui.sync_tracking_state(TrackingState::Recording);
    ui.set_screen(screen);
    ui.sync_tracking_state(TrackingState::Idle);
    REQUIRE(ui.current_screen() == Screen::MainMenu);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(values.list.selected_row == 1);
    CHECK(std::string(values.list.rows[1].text) == "Start Tracking");
  }
}

TEST_CASE("UIManager: Tracking Status preserves view and cursor across snapshots and state events",
          "[UIManager][tracking][status]") {
  for (bool gps_view : {false, true}) {
    for (uint8_t row : {0, 1, 2}) {
      UIManager ui(DEFAULT_UI_CONFIG);
      auto ctx = make_default_ctx();
      ctx.tracking_state = TrackingState::Recording;
      go_to_tracking_status(ui, ctx);
      if (gps_view)
        open_row(ui, "GPS details", ctx);
      while (ui.build_values(ctx).list.selected_row != row)
        press(ui, InputSource::TouchDown);
      for (TrackingState state : {TrackingState::Paused, TrackingState::Recording}) {
        ctx.tracking_state = state;
        ui.sync_tracking_state(state);
        ctx.tracking_status = {12, 23, 4, 8, true};
        ui.set_screen(Screen::TrackingStatus); // Reasserting the same screen is not entry.
        const auto values = ui.build_values(ctx);
        CHECK(ui.current_screen() == Screen::TrackingStatus);
        CHECK(values.list.selected_row == row);
        CHECK(std::string(values.list.rows[2].text) ==
              (gps_view ? "Session > (2/2)" : "GPS details > (1/2)"));
        if (!gps_view) {
          CHECK(std::string(values.list.rows[3].text) ==
                (state == TrackingState::Paused ? "State: Paused" : "State: Recording"));
          CHECK(std::string(values.list.rows[5].text) == "Active 00:00:12");
        }
      }
      ui.sync_tracking_state(TrackingState::Idle);
      ctx.tracking_state = TrackingState::Idle;
      REQUIRE(ui.current_screen() == Screen::MainMenu);
      const auto values = ui.build_values(ctx);
      CHECK(values.list.selected_row == 1);
      CHECK(std::string(values.list.rows[1].text) == "Start Tracking");
    }
  }
}

TEST_CASE("UIManager: Tracking Status duration and point extremes",
          "[UIManager][tracking][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  auto ctx = make_default_ctx();
  ctx.tracking_state = TrackingState::Paused;
  go_to_tracking_status(ui, ctx);
  struct DurationCase {
    uint32_t seconds;
    const char *text;
  };
  const DurationCase cases[] = {{0, "00:00:00"},
                                {59, "00:00:59"},
                                {60, "00:01:00"},
                                {3599, "00:59:59"},
                                {3600, "01:00:00"},
                                {86399, "23:59:59"},
                                {86400, "1d00:00"},
                                {90061, "1d01:01"},
                                {UINT32_MAX - 1, "49710d06:28"},
                                {TRACKING_TIME_INVALID_S, "--"}};
  ctx.tracking_status.point_count_known = true;
  ctx.tracking_status.point_count = UINT32_MAX;
  for (const auto &item : cases) {
    ctx.tracking_status.recording_s = item.seconds;
    ctx.tracking_status.elapsed_s = item.seconds;
    ctx.tracking_status.last_record_age_s = item.seconds;
    auto values = ui.build_values(ctx);
    CHECK(std::string(values.list.rows[5].text) == std::string("Active ") + item.text);
    CHECK(std::string(values.list.rows[6].text) == std::string("Elapsed ") + item.text);
    CHECK(std::string(values.list.rows[7].text) == "Points: 4294967295");
    CHECK(std::string(values.list.rows[8].text) == std::string("Last ") + item.text);
    check_tracking_status_layout(values);
  }
  ctx.tracking_status.point_count = 0;
  ctx.tracking_status.last_record_age_s = 42; // Known zero wins over any cached age.
  CHECK(std::string(ui.build_values(ctx).list.rows[7].text) == "Points: 0");
  CHECK(std::string(ui.build_values(ctx).list.rows[8].text) == "Last: No points yet");
  check_tracking_status_layout(ui.build_values(ctx));
  ctx.tracking_status.point_count_known = false;
  ctx.tracking_status.last_record_age_s = TRACKING_TIME_INVALID_S;
  CHECK(std::string(ui.build_values(ctx).list.rows[7].text) == "Points: --");
  CHECK(std::string(ui.build_values(ctx).list.rows[8].text) == "Last --");
  ctx.tracking_status.last_record_age_s = 1;
  CHECK(std::string(ui.build_values(ctx).list.rows[8].text) == "Last 00:00:01");
  ctx.tracking_status.point_count = UINT32_MAX;
  CHECK(std::string(ui.build_values(ctx).list.rows[7].text) == "Points: --");
}

TEST_CASE("UIManager: Tracking Status GPS gates cached data and validates each field",
          "[UIManager][tracking][status][gps]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  auto ctx = make_default_ctx();
  ctx.tracking_state = TrackingState::Recording;
  GpsData gps{};
  gps.position = {-90.0, -180.0};
  gps.fix = {GpsFixType::Fix3D, 0, 1.25f};
  gps.timestamp = {2026, 10, 6, 23, 59, 59, true};
  ctx.gps_data = &gps;
  ctx.connectivity.gps_fix = false; // Status uses the actual data, not the status-bar flag.
  go_to_tracking_status(ui, ctx);
  CHECK(std::string(ui.build_values(ctx).list.rows[4].text) == "UTC: 23:59:59");
  open_row(ui, "GPS details", ctx);
  check_rows(ui,
             {"Exit", "Back", "Session > (2/2)", "GPS: On", "Fix: 3D", "Sats: 0", "HDOP: 1.2",
              "Lat: -90.00000", "Lon: -180.00000"},
             ctx);

  SECTION("recognized fix predicate rejects NoFix and unknown enum") {
    for (GpsFixType fix : {GpsFixType::NoFix, static_cast<GpsFixType>(1),
                           static_cast<GpsFixType>(255), GpsFixType::Fix2D, GpsFixType::Fix3D}) {
      gps.fix.fix_type = fix;
      ctx.connectivity.gps_fix = true; // Cannot bypass the recognized-fix predicate.
      const bool recognized = fix == GpsFixType::Fix2D || fix == GpsFixType::Fix3D;
      const auto values = ui.build_values(ctx);
      CHECK(std::string(values.list.rows[7].text) == (recognized ? "Lat: -90.00000" : "Lat: --"));
      CHECK(std::string(values.list.rows[8].text) == (recognized ? "Lon: -180.00000" : "Lon: --"));
      const char *fix_text = fix == GpsFixType::NoFix   ? "Fix: NoFix"
                             : fix == GpsFixType::Fix2D ? "Fix: 2D"
                             : fix == GpsFixType::Fix3D ? "Fix: 3D"
                                                        : "Fix: --";
      CHECK(std::string(values.list.rows[4].text) == fix_text);
      open_row(ui, "Session", ctx);
      CHECK(std::string(ui.build_values(ctx).list.rows[4].text) ==
            (recognized ? "UTC: 23:59:59" : "UTC: --"));
      open_row(ui, "GPS details", ctx);
    }
  }
  SECTION("GPS off hides all cached data; null data has placeholders") {
    for (bool enabled : {false, true}) {
      ctx.connectivity.gps_enabled = enabled;
      ctx.gps_data = enabled ? nullptr : &gps;
      const auto values = ui.build_values(ctx);
      CHECK(std::string(values.list.rows[3].text) == (enabled ? "GPS: On" : "GPS: Off"));
      CHECK(std::string(values.list.rows[4].text) == "Fix: --");
      CHECK(std::string(values.list.rows[5].text) == "Sats: --");
      CHECK(std::string(values.list.rows[6].text) == "HDOP: --");
      CHECK(std::string(values.list.rows[7].text) == "Lat: --");
      CHECK(std::string(values.list.rows[8].text) == "Lon: --");
      open_row(ui, "Session", ctx);
      CHECK(std::string(ui.build_values(ctx).list.rows[4].text) == "UTC: --");
      open_row(ui, "GPS details", ctx);
    }
  }
  SECTION("coordinates validate independently including nonfinite and range extremes") {
    for (double invalid :
         {91.0, -91.0, std::numeric_limits<double>::quiet_NaN(),
          std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}) {
      gps.position = {invalid, 180.0};
      auto values = ui.build_values(ctx);
      CHECK(std::string(values.list.rows[7].text) == "Lat: --");
      CHECK(std::string(values.list.rows[8].text) == "Lon: 180.00000");
      gps.position = {90.0, invalid * 2};
      values = ui.build_values(ctx);
      CHECK(std::string(values.list.rows[7].text) == "Lat: 90.00000");
      CHECK(std::string(values.list.rows[8].text) == "Lon: --");
      check_tracking_status_layout(values);
    }
  }
  SECTION("satellites and HDOP validate independently without requiring a fix") {
    gps.fix.fix_type = GpsFixType::NoFix;
    for (int count : {-1, std::numeric_limits<int>::min(), 0, std::numeric_limits<int>::max()}) {
      gps.fix.satellite_count = count;
      const auto values = ui.build_values(ctx);
      CHECK(std::string(values.list.rows[5].text) ==
            (count < 0 ? "Sats: --" : "Sats: " + std::to_string(count)));
      check_tracking_status_layout(values);
    }
    for (float hdop :
         {-1.0f, 0.0f, std::numeric_limits<float>::quiet_NaN(),
          std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()}) {
      gps.fix.hdop = hdop;
      CHECK(std::string(ui.build_values(ctx).list.rows[6].text) == "HDOP: --");
    }
    struct HdopCase {
      float value;
      const char *text;
    };
    const HdopCase cases[] = {{std::numeric_limits<float>::min(), "HDOP: 0.0"},
                              {9999.0f, "HDOP: 9999.0"},
                              {10000.0f, "HDOP: 1.0e+04"},
                              {std::numeric_limits<float>::max(), "HDOP: 3.4e+38"}};
    for (const auto &item : cases) {
      gps.fix.hdop = item.value;
      CHECK(std::string(ui.build_values(ctx).list.rows[6].text) == item.text);
      check_tracking_status_layout(ui.build_values(ctx));
    }
  }
  SECTION("UTC validates the flag and every time field without date or clock fallback") {
    open_row(ui, "Session", ctx);
    gps.timestamp.valid = false;
    CHECK(std::string(ui.build_values(ctx).list.rows[4].text) == "UTC: --");
    gps.timestamp = {0, 0, 0, 0, 0, 0, true};
    CHECK(std::string(ui.build_values(ctx).list.rows[4].text) == "UTC: 00:00:00");
    for (int GpsTimestamp::*field :
         {&GpsTimestamp::hour, &GpsTimestamp::minute, &GpsTimestamp::second}) {
      for (int invalid : {-1, field == &GpsTimestamp::hour ? 24 : 60,
                          std::numeric_limits<int>::max(), std::numeric_limits<int>::min()}) {
        gps.timestamp.*field = invalid;
        CHECK(std::string(ui.build_values(ctx).list.rows[4].text) == "UTC: --");
        check_tracking_status_layout(ui.build_values(ctx));
      }
      gps.timestamp.*field = 0;
    }
  }
  check_tracking_status_layout(ui.build_values(ctx));
}

// ============================================================================
// Settings choice
// ============================================================================

TEST_CASE("UIManager: settings choice apply", "[UIManager][settings]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  SECTION("changing temperature unit returns SettingsChanged") {
    go_to_group(ui, "Display & Touch");
    open_row(ui, "Temperature Unit");

    CHECK(ui.current_screen() == Screen::SettingsChoice);

    // Current selection is pre-selected to current value.
    // Default _setting_units=0 (C), so cursor is at index 2 (first option).
    // Navigate down to F (index 3).
    press(ui, InputSource::TouchDown);
    auto result = press(ui, InputSource::TouchEnter); // Apply "F"

    CHECK(result.action == UIAction::SettingsChanged);
    CHECK(ui.current_screen() == Screen::DisplayTouch);

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[v.list.selected_row].text) == "Temperature Unit: F");
    CHECK(v.preferences.use_fahrenheit);
  }

  SECTION("changing altitude unit returns SettingsChanged") {
    go_to_group(ui, "Display & Touch");
    open_row(ui, "Altitude Unit");

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    REQUIRE(v.list.row_count == 4);
    CHECK(v.list.selected_row == 2);
    CHECK(std::string(v.list.rows[2].text) == "m");
    CHECK(std::string(v.list.rows[3].text) == "ft");

    press(ui, InputSource::TouchDown); // m→ft
    const auto result = press(ui, InputSource::TouchEnter);

    CHECK(result.action == UIAction::SettingsChanged);
    CHECK(ui.current_screen() == Screen::DisplayTouch);

    GoSettings settings;
    ui.apply_to_settings(settings);
    CHECK(settings.use_feet);

    v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[v.list.selected_row].text) == "Altitude Unit: ft");
    CHECK(v.preferences.use_feet);
  }

  SECTION("Wi-Fi submenu choices preserve independent saved preferences") {
    const bool enable_wifi = GENERATE(false, true);
    go_to_group(ui, "Wi-Fi");
    open_row(ui, enable_wifi ? "Wi-Fi:" : "Home Assistant:");
    const auto result = open_row(ui, "On");
    CHECK(result.action == UIAction::SettingsChanged);
    REQUIRE(ui.current_screen() == Screen::WifiSettings);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) ==
          (enable_wifi ? "Wi-Fi: On" : "Home Assistant: On"));
    GoSettings settings;
    ui.apply_to_settings(settings);
    CHECK(settings.wifi_enabled == enable_wifi);
    CHECK(settings.local_server_enabled == !enable_wifi);
  }
}

TEST_CASE("UIManager: cancelling an unconfirmed choice preserves its value and selection",
          "[UIManager][settings][nav]") {
  for (bool enabled : {false, true}) {
    CAPTURE(enabled);
    UIManager ui(DEFAULT_UI_CONFIG);
    GoSettings original{};
    original.buzzer_enabled = enabled;
    ui.sync_settings(original);
    go_to_group(ui, "Operations");
    open_row(ui, "Buzzer");

    const auto selected_text = [&] {
      const auto values = ui.build_values(make_default_ctx());
      REQUIRE(values.list.selected_row < values.list.row_count);
      return std::string(values.list.rows[values.list.selected_row].text);
    };
    REQUIRE(selected_text() == (enabled ? "On" : "Off"));
    const auto direction = enabled ? InputSource::TouchUp : InputSource::TouchDown;
    CHECK(press(ui, direction).action == UIAction::None);
    REQUIRE(ui.current_screen() == Screen::SettingsChoice);
    REQUIRE(selected_text() == (enabled ? "Off" : "On"));
    GoSettings actual = original;
    ui.apply_to_settings(actual);
    CHECK(actual.buzzer_enabled == enabled);

    CHECK(double_press(ui).action == UIAction::None);
    REQUIRE(ui.current_screen() == Screen::Operations);
    CHECK(selected_text() == (enabled ? "Buzzer: On" : "Buzzer: Off"));
    ui.apply_to_settings(actual);
    CHECK(actual.buzzer_enabled == enabled);

    CHECK(press(ui, InputSource::TouchEnter).action == UIAction::None);
    REQUIRE(ui.current_screen() == Screen::SettingsChoice);
    CHECK(selected_text() == (enabled ? "On" : "Off"));

    press(ui, direction);
    CHECK(press(ui, InputSource::TouchEnter).action == UIAction::SettingsChanged);
    ui.apply_to_settings(actual);
    CHECK(actual.buzzer_enabled == !enabled);
  }
}

TEST_CASE("UIManager: custom measurement interval presentation",
          "[UIManager][settings][interval]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  GoSettings settings{};
  settings.tracking_interval_seconds = 17;
  ui.sync_settings(settings);

  go_to_measure_interval(ui);
  auto ctx = make_default_ctx();
  DisplayValues values = ui.build_values(ctx);
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Tracking int. 17s");

  press(ui, InputSource::TouchEnter);
  values = ui.build_values(ctx);

  REQUIRE(values.list.row_count == 10);
  CHECK(values.list.selected_row == 2);
  CHECK(std::string(values.list.rows[2].text) == "Custom (17s)");
  CHECK(std::string(values.list.rows[3].text) == "3s");
  CHECK(std::string(values.list.rows[4].text) == "10s");
  CHECK(std::string(values.list.rows[5].text) == "30s");
  CHECK(std::string(values.list.rows[6].text) == "60s");
  CHECK(std::string(values.list.rows[7].text) == "5m");
  CHECK(std::string(values.list.rows[8].text) == "15m");
  CHECK(std::string(values.list.rows[9].text) == "1h");

  const auto result = press(ui, InputSource::TouchEnter);
  REQUIRE(result.action == UIAction::SettingsChanged);
  GoSettings output{};
  ui.apply_to_settings(output);
  CHECK(output.tracking_interval_seconds == 17);
}

TEST_CASE("UIManager: unrelated setting preserves custom measurement interval",
          "[UIManager][settings][interval]") {
  for (auto mode : {false, true, false}) {
    CAPTURE(static_cast<int>(mode));
    UIManager ui(DEFAULT_UI_CONFIG);
    GoSettings settings{};
    settings.wifi_enabled = mode;
    settings.tracking_interval_seconds = 17;
    settings.idle_interval_seconds = 900;
    ui.sync_settings(settings);

    go_to_group(ui, "Display & Touch");
    open_row(ui, "Temperature Unit");
    press(ui, InputSource::TouchDown); // C → F
    const auto result = press(ui, InputSource::TouchEnter);

    REQUIRE(result.action == UIAction::SettingsChanged);
    GoSettings output{};
    ui.apply_to_settings(output);
    CHECK(output.use_fahrenheit);
    CHECK(output.tracking_interval_seconds == 17);
    CHECK(output.idle_interval_seconds == 900);
  }
}

TEST_CASE("UIManager: fixed choice replaces custom measurement interval",
          "[UIManager][settings][interval]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  GoSettings settings{};
  settings.tracking_interval_seconds = 17;
  ui.sync_settings(settings);
  open_measure_interval_choice(ui);

  press(ui, InputSource::TouchDown); // Custom → 3s
  press(ui, InputSource::TouchDown); // 3s → 10s
  press(ui, InputSource::TouchDown); // 10s → 30s
  const auto result = press(ui, InputSource::TouchEnter);

  REQUIRE(result.action == UIAction::SettingsChanged);
  GoSettings output{};
  ui.apply_to_settings(output);
  CHECK(output.tracking_interval_seconds == 30);

  auto ctx = make_default_ctx();
  DisplayValues values = ui.build_values(ctx);
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Tracking int. 30s");

  press(ui, InputSource::TouchEnter);
  values = ui.build_values(ctx);
  REQUIRE(values.list.row_count == 9);
  CHECK(values.list.selected_row == 4);
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "30s");
}

TEST_CASE("UIManager: fixed measurement intervals keep existing choices",
          "[UIManager][settings][interval]") {
  struct FixedIntervalCase {
    int seconds;
    const char *label;
    uint8_t selected_row;
  };

  static constexpr FixedIntervalCase CASES[] = {
      {3, "3s", 2},   {10, "10s", 3},  {30, "30s", 4},  {60, "60s", 5},
      {300, "5m", 6}, {900, "15m", 7}, {3600, "1h", 8},
  };

  for (const auto &test_case : CASES) {
    UIManager ui(DEFAULT_UI_CONFIG);
    GoSettings settings{};
    settings.tracking_interval_seconds = test_case.seconds;
    ui.sync_settings(settings);
    open_measure_interval_choice(ui);

    const DisplayValues values = ui.build_values(make_default_ctx());
    REQUIRE(values.list.row_count == 9);
    CHECK(values.list.selected_row == test_case.selected_row);
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == test_case.label);

    GoSettings output{};
    ui.apply_to_settings(output);
    CHECK(output.tracking_interval_seconds == test_case.seconds);
  }
}

TEST_CASE("UIManager: open interval choice resynchronizes fixed and custom values",
          "[UIManager][settings][interval]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  GoSettings settings{};
  settings.tracking_interval_seconds = 17;
  ui.sync_settings(settings);
  open_measure_interval_choice(ui);

  settings.tracking_interval_seconds = 30;
  ui.sync_settings(settings);
  DisplayValues values = ui.build_values(make_default_ctx());
  REQUIRE(values.list.row_count == 9);
  CHECK(values.list.selected_row == 4);
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "30s");

  settings.tracking_interval_seconds = 19;
  ui.sync_settings(settings);
  values = ui.build_values(make_default_ctx());
  REQUIRE(values.list.row_count == 10);
  CHECK(values.list.selected_row == 2);
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Custom (19s)");
}

// ============================================================================
// LED settings choice
// ============================================================================

TEST_CASE("UIManager: LED settings choice", "[UIManager][settings][led]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  SECTION("LED Brightness opens SettingsChoice and applies Bright") {
    go_to_group(ui, "Display & Touch");
    open_row(ui, "LED Brightness");

    CHECK(ui.current_screen() == Screen::SettingsChoice);

    check_rows(ui, {"Exit", "Back", "Off", "Dim", "Mid", "Bright"});
    CHECK(ui.build_values(make_default_ctx()).list.selected_row == 2);

    // Default brightness is Off, cursor at option 0 → logical 2.
    // Navigate down to Bright (option 3, logical 5).
    press(ui, InputSource::TouchDown); // Dim
    press(ui, InputSource::TouchDown); // Mid
    press(ui, InputSource::TouchDown); // Bright
    auto result = press(ui, InputSource::TouchEnter);

    CHECK(result.action == UIAction::SettingsChanged);

    GoSettings s{};
    ui.apply_to_settings(s);
    CHECK(s.back_led_brightness == LedBrightness::Bright);

    REQUIRE(ui.current_screen() == Screen::DisplayTouch);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "LED Brightness");
    open_row(ui, "LED Brightness");
    CHECK(ui.build_values(make_default_ctx()).list.selected_row == 5);
  }

  SECTION("Touch LED opens SettingsChoice and applies Dim") {
    go_to_group(ui, "Display & Touch");
    open_row(ui, "Touch LED");

    CHECK(ui.current_screen() == Screen::SettingsChoice);

    // Default _setting_touch_led=0 (Off), cursor at option 0 → logical 2.
    // Navigate down to Dim (option 1, logical 3).
    press(ui, InputSource::TouchDown); // Dim
    auto result = press(ui, InputSource::TouchEnter);

    CHECK(result.action == UIAction::SettingsChanged);

    GoSettings s{};
    ui.apply_to_settings(s);
    CHECK(s.touch_led_intensity == TouchLedIntensity::Dim);
  }

  SECTION("sync_settings round-trips LED values") {
    GoSettings input{};
    input.back_led_brightness = LedBrightness::Off;
    input.touch_led_intensity = TouchLedIntensity::Dim;
    ui.sync_settings(input);

    GoSettings output{};
    ui.apply_to_settings(output);
    CHECK(output.back_led_brightness == LedBrightness::Off);
    CHECK(output.touch_led_intensity == TouchLedIntensity::Dim);
  }
}

// ============================================================================
// Snackbar
// ============================================================================

TEST_CASE("UIManager: snackbar lifecycle", "[UIManager][snackbar]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  SECTION("no snackbar by default") {
    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);

    CHECK(v.snackbar_text == nullptr);
  }

  SECTION("show_snackbar sets text, cleared after duration") {
    ui.show_snackbar("Hello");

    // Only successful submission arms the deadline.
    ui.mark_snackbar_submitted(1000);

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    REQUIRE(v.snackbar_text != nullptr);
    CHECK(std::string(v.snackbar_text) == "Hello");

    // After 3000ms (SNACKBAR_DURATION_MS), should expire.
    ui.clear_expired_snackbar(1000 + 3001);

    v = ui.build_values(ctx);
    CHECK(v.snackbar_text == nullptr);
  }

  SECTION("show_snackbar(nullptr) clears immediately") {
    ui.show_snackbar("Temp");
    ui.show_snackbar(nullptr);

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(v.snackbar_text == nullptr);
  }

  SECTION("pending messages survive time passing until first successful submission") {
    ui.show_snackbar("Unlocked");
    CHECK(ui.snackbar_pending());
    CHECK_FALSE(ui.clear_expired_snackbar(10000));
    REQUIRE(ui.build_values(make_default_ctx()).snackbar_text != nullptr);
    CHECK(ui.mark_snackbar_submitted(10000));
    CHECK_FALSE(ui.snackbar_pending());
    CHECK_FALSE(ui.mark_snackbar_submitted(11000)); // Redraw does not extend visibility.
    CHECK_FALSE(ui.clear_expired_snackbar(10000 + SNACKBAR_DURATION_MS - 1));
    CHECK(ui.clear_expired_snackbar(10000 + SNACKBAR_DURATION_MS));
    CHECK(ui.build_values(make_default_ctx()).snackbar_text == nullptr);
  }

  SECTION("expiry supports deadlines at zero and UINT32_MAX") {
    for (const uint32_t deadline : {0u, UINT32_MAX}) {
      CAPTURE(deadline);
      ui.show_snackbar("Unlocked");
      REQUIRE(ui.mark_snackbar_submitted(deadline - SNACKBAR_DURATION_MS));
      CHECK_FALSE(ui.snackbar_pending());
      CHECK_FALSE(ui.snackbar_persistent());
      CHECK_FALSE(ui.clear_expired_snackbar(deadline - 1));
      CHECK(ui.clear_expired_snackbar(deadline));
      CHECK(ui.build_values(make_default_ctx()).snackbar_text == nullptr);
    }
  }

  SECTION("opening Main Menu dismisses Unlocked before expiry") {
    const auto ctx = make_default_ctx();
    ui.show_snackbar("Unlocked");
    ui.mark_snackbar_submitted(0);
    REQUIRE(ui.build_values(ctx).snackbar_text != nullptr);

    press(ui, InputSource::TouchEnter);
    REQUIRE(ui.current_screen() == Screen::MainMenu);
    CHECK(ui.build_values(ctx).snackbar_text == nullptr);
    press(ui, InputSource::TouchEnter); // Exit Menu before expiry.
    REQUIRE(ui.current_screen() == Screen::Home);
    CHECK(ui.build_values(ctx).snackbar_text == nullptr);
  }

  SECTION("opening Main Menu preserves a message that replaced Unlocked") {
    const auto ctx = make_default_ctx();
    ui.show_snackbar("Unlocked");
    ui.show_snackbar("Tag saved");
    ui.mark_snackbar_submitted(0);

    press(ui, InputSource::TouchEnter);
    REQUIRE(ui.current_screen() == Screen::MainMenu);
    REQUIRE(ui.build_values(ctx).snackbar_text != nullptr);
    CHECK(std::string(ui.build_values(ctx).snackbar_text) == "Tag saved");
    ui.clear_expired_snackbar(SNACKBAR_DURATION_MS);
    CHECK(ui.build_values(ctx).snackbar_text == nullptr);
  }

  SECTION("persistent progress stays on Home and menus until explicitly cleared") {
    ui.show_snackbar("Preparing...", true);
    ui.clear_expired_snackbar(1000);
    ui.clear_expired_snackbar(60000);
    auto ctx = make_default_ctx();
    REQUIRE(ui.build_values(ctx).snackbar_text != nullptr);
    CHECK(std::string(ui.build_values(ctx).snackbar_text) == "Preparing...");
    CHECK(ui.snackbar_persistent());

    ctx.display_off = true;
    CHECK(ui.build_values(ctx).snackbar_text == nullptr);
    ctx.display_off = false;
    press(ui, InputSource::TouchEnter);
    CHECK(ui.current_screen() == Screen::MainMenu);
    REQUIRE(ui.build_values(ctx).snackbar_text != nullptr);
    CHECK(std::string(ui.build_values(ctx).snackbar_text) == "Preparing...");
    ui.reset_to_home();
    CHECK(ui.build_values(ctx).snackbar_text != nullptr);

    ui.show_snackbar(nullptr, true);
    CHECK_FALSE(ui.snackbar_persistent());
    CHECK(ui.build_values(ctx).snackbar_text == nullptr);
  }

  SECTION("persistent progress ignores ordinary messages and clear requests") {
    auto ctx = make_default_ctx();
    ui.show_snackbar("Preparing...", true);
    ui.show_snackbar("Unlocked");
    ui.show_snackbar(nullptr);
    ui.clear_expired_snackbar(60000);
    REQUIRE(ui.build_values(ctx).snackbar_text != nullptr);
    CHECK(std::string(ui.build_values(ctx).snackbar_text) == "Preparing...");
    CHECK(ui.snackbar_persistent());

    ui.show_snackbar("Measuring...", true);
    REQUIRE(ui.build_values(ctx).snackbar_text != nullptr);
    CHECK(std::string(ui.build_values(ctx).snackbar_text) == "Measuring...");
    ui.show_snackbar(nullptr, true);
    ui.show_snackbar("Locked");
    REQUIRE(ui.build_values(ctx).snackbar_text != nullptr);
    CHECK(std::string(ui.build_values(ctx).snackbar_text) == "Locked");
    CHECK_FALSE(ui.snackbar_persistent());
  }
}

// ============================================================================
// sync_settings
// ============================================================================

TEST_CASE("UIManager: sync_settings from GoSettings", "[UIManager][sync]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  SECTION("syncs display settings to internal state") {
    GoSettings s{};
    s.use_fahrenheit = true;
    s.use_feet = true;
    s.pm_use_usaqi = true;
    s.tracking_interval_seconds = 60;
    s.gps_mode = GpsMode::OnWhenTracking;
    s.wifi_enabled = true;
    s.auto_lock_seconds = 30;

    ui.sync_settings(s);

    go_to_settings(ui);

    CHECK(ui.current_screen() == Screen::Settings);
  }

  SECTION("sync_settings maps measure_interval 10s to index 1") {
    GoSettings s{};
    s.tracking_interval_seconds = 10;
    ui.sync_settings(s);

    // Verify via apply_to_settings round-trip
    GoSettings out{};
    ui.apply_to_settings(out);
    CHECK(out.tracking_interval_seconds == 10);
  }

  SECTION("sync_settings round-trips altitude unit") {
    GoSettings input{};
    input.use_feet = true;
    ui.sync_settings(input);

    GoSettings output{};
    ui.apply_to_settings(output);
    CHECK(output.use_feet);
  }

  SECTION("sync_settings maps measure_interval 300s to index 4") {
    GoSettings s{};
    s.tracking_interval_seconds = 300;
    ui.sync_settings(s);

    GoSettings out{};
    ui.apply_to_settings(out);
    CHECK(out.tracking_interval_seconds == 300);
  }

  SECTION("sync_settings maps measure_interval minimum 3s to index 0") {
    GoSettings s{};
    s.tracking_interval_seconds = 3;
    ui.sync_settings(s);

    GoSettings out{};
    ui.apply_to_settings(out);
    CHECK(out.tracking_interval_seconds == 3);
  }

  SECTION("sync_settings preserves valid custom intervals") {
    static constexpr int CUSTOM_INTERVALS[] = {1, 2, 17, 120, 3599};

    for (const int interval : CUSTOM_INTERVALS) {
      GoSettings input{};
      input.tracking_interval_seconds = interval;
      ui.sync_settings(input);

      GoSettings output{};
      ui.apply_to_settings(output);
      CHECK(output.tracking_interval_seconds == interval);
    }
  }

  SECTION("GPS mode mapping") {
    GoSettings s{};

    s.gps_mode = GpsMode::AlwaysOff;
    ui.sync_settings(s);
    // Internal state is _setting_gps_mode = 0. Verified indirectly.

    s.gps_mode = GpsMode::OnWhenTracking;
    ui.sync_settings(s);
    // Internal state is _setting_gps_mode = 1.
  }
}

TEST_CASE("UIManager: every Auto Lock choice maps to its duration",
          "[UIManager][settings][auto-lock]") {
  struct AutoLockChoice {
    int seconds;
    const char *label;
    const char *summary;
  };
  const AutoLockChoice choices[] = {
      {0, "Off", "Auto Lock: Off"},
      {10, "10 Seconds", "Auto Lock: 10s"},
      {30, "30 Seconds", "Auto Lock: 30s"},
      {60, "60 Seconds", "Auto Lock: 60s"},
  };

  for (const auto &initial : choices) {
    for (const auto &selected : choices) {
      DYNAMIC_SECTION(initial.label << " -> " << selected.label) {
        UIManager ui(DEFAULT_UI_CONFIG);
        GoSettings settings{};
        settings.auto_lock_seconds = initial.seconds;
        ui.sync_settings(settings);

        GoSettings output{};
        output.auto_lock_seconds = -1;
        ui.apply_to_settings(output);
        CHECK(output.auto_lock_seconds == initial.seconds);

        go_to_group(ui, "Operations");
        select_row(ui, "Auto Lock:");
        auto values = ui.build_values(make_default_ctx());
        CHECK(std::string(values.list.rows[values.list.selected_row].text) == initial.summary);
        press(ui, InputSource::TouchEnter);
        check_rows(ui, {"Exit", "Back", "Off", "10 Seconds", "30 Seconds", "60 Seconds"});
        values = ui.build_values(make_default_ctx());
        CHECK(std::string(values.list.rows[values.list.selected_row].text) == initial.label);

        const auto result = open_row(ui, selected.label);
        CHECK(result.action == UIAction::SettingsChanged);
        REQUIRE(ui.current_screen() == Screen::Operations);
        ui.apply_to_settings(output);
        CHECK(output.auto_lock_seconds == selected.seconds);
        values = ui.build_values(make_default_ctx());
        CHECK(std::string(values.list.rows[values.list.selected_row].text) == selected.summary);

        press(ui, InputSource::TouchEnter);
        REQUIRE(ui.current_screen() == Screen::SettingsChoice);
        values = ui.build_values(make_default_ctx());
        CHECK(std::string(values.list.rows[values.list.selected_row].text) == selected.label);
      }
    }
  }
}

TEST_CASE("UIManager: build_values uses synchronized display preferences",
          "[UIManager][settings]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  const auto ctx = make_default_ctx();
  GoSettings settings{};
  settings.use_fahrenheit = GENERATE(false, true);
  settings.use_feet = GENERATE(false, true);
  settings.pm_use_usaqi = GENERATE(false, true);

  // Reuse the same context across setting changes in both directions.
  for (int iteration = 0; iteration < 2; ++iteration) {
    ui.sync_settings(settings);
    const auto values = ui.build_values(ctx);
    CHECK(values.preferences.use_fahrenheit == settings.use_fahrenheit);
    CHECK(values.preferences.use_feet == settings.use_feet);
    CHECK(values.preferences.pm_use_usaqi == settings.pm_use_usaqi);
    settings.use_fahrenheit = !settings.use_fahrenheit;
    settings.use_feet = !settings.use_feet;
    settings.pm_use_usaqi = !settings.pm_use_usaqi;
  }
}

TEST_CASE("UIManager: minimal build context renders unavailable inputs safely",
          "[UIManager][build]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  Measures sensors{};
  const BuildContext ctx{.sensor_data = sensors};
  const auto home = ui.build_values(ctx);
  CHECK(home.home.readings.co2_ppm == MeasuresInvalid::CO2);
  CHECK(home.header.battery.pct == 0xFF);
  CHECK_FALSE(home.header.battery.is_charging);
  CHECK_FALSE(home.header.battery.is_plugged_in);
  CHECK(home.header.locked);
  CHECK_FALSE(home.home.display_off);
  CHECK_FALSE(home.header.connectivity.ble_enabled);
  CHECK_FALSE(home.header.connectivity.ble_connected);
  CHECK_FALSE(home.header.connectivity.wifi_enabled);
  CHECK_FALSE(home.header.connectivity.wifi_connected);
  CHECK_FALSE(home.header.connectivity.gps_enabled);
  CHECK_FALSE(home.header.connectivity.gps_fix);
  CHECK(home.header.tracking_state == TrackingState::Idle);
  CHECK(home.home.chart.count == 0);

  ui.set_screen(Screen::GpsTest);
  const auto gps = ui.build_values(ctx);
  CHECK(std::string(gps.list.rows[1].text) == "TTFF: 00:00 ...");
  CHECK(std::string(gps.list.rows[2].text) == "Fix: NoFix");
  CHECK(std::string(gps.list.rows[5].text) == "Lat: --");
  CHECK(std::string(gps.list.rows[7].text) == "UTC: No time");

  ui.set_screen(Screen::AccelTest);
  const auto accel = ui.build_values(ctx);
  CHECK(std::string(accel.list.rows[1].text) == "WHO_AM_I: 0x00 (BAD)");
  CHECK(std::string(accel.list.rows[2].text) == "X: --");
  CHECK(std::string(accel.list.rows[6].text) == "Result: FAIL");
}

// ============================================================================
// Chart extraction
// ============================================================================

TEST_CASE("UIManager: chart extraction from MeasuresAGo cache", "[UIManager][chart]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  GoSettings settings{};
  settings.tracking_interval_seconds = 300;
  settings.pinned_chart = Metric::None;
  ui.sync_settings(settings);

  SECTION("no metric selected — no chart data") {
    MeasuresAGo cache[2]{};
    cache[0].pm_a.pm_25 = 10.0f;
    cache[1].pm_a.pm_25 = 20.0f;

    auto ctx = make_default_ctx();
    ctx.history.samples = cache;
    ctx.history.count = 2;

    DisplayValues v = ui.build_values(ctx);

    CHECK(v.home.chart.samples == nullptr);
    CHECK(v.home.chart.count == 0);
  }

  SECTION("PM2.5 metric selected — chart populated") {
    // Select PM2.5 metric
    press(ui, InputSource::TouchDown); // None → Pm25

    MeasuresAGo cache[3]{};
    cache[0].pm_a.pm_25 = 10.0f;
    cache[1].pm_a.pm_25 = 30.0f;
    cache[2].pm_a.pm_25 = 20.0f;

    auto ctx = make_default_ctx();
    ctx.history.samples = cache;
    ctx.history.count = 3;

    DisplayValues v = ui.build_values(ctx);

    CHECK(v.home.chart.count == 3);
    REQUIRE(v.home.chart.samples != nullptr);
    CHECK(v.home.chart.min == Catch::Approx(10.0f));
    CHECK(v.home.chart.max == Catch::Approx(30.0f));
  }

  SECTION("invalid cache entries are skipped") {
    press(ui, InputSource::TouchDown); // None → Pm25

    MeasuresAGo cache[3]{};
    cache[0].pm_a.pm_25 = 10.0f;
    cache[1].pm_a.pm_25 = MeasuresInvalid::PM; // invalid
    cache[2].pm_a.pm_25 = 20.0f;

    auto ctx = make_default_ctx();
    ctx.history.samples = cache;
    ctx.history.count = 3;

    DisplayValues v = ui.build_values(ctx);

    CHECK(v.home.chart.count == 2); // only 2 valid
    CHECK(v.home.chart.min == Catch::Approx(10.0f));
    CHECK(v.home.chart.max == Catch::Approx(20.0f));
  }
}

// ============================================================================
// Confirm (clear data)
// ============================================================================

TEST_CASE("UIManager: clear data confirm dialog", "[UIManager][confirm]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  // Helper: navigate to Settings → Clear Data → Confirm
  auto navigate_to_clear_data_confirm = [&]() { go_to_group(ui, "Clear Data"); };

  SECTION("Yes in confirm returns ClearData") {
    navigate_to_clear_data_confirm();
    CHECK(ui.current_screen() == Screen::Confirm);

    // Navigate to Yes (index 4)
    press(ui, InputSource::TouchDown); // 1→2
    press(ui, InputSource::TouchDown); // 2→3
    press(ui, InputSource::TouchDown); // 3→4 (Yes)
    auto result = press(ui, InputSource::TouchEnter);

    CHECK(result.action == UIAction::ClearData);
    CHECK(ui.current_screen() == Screen::Home);
  }

  SECTION("confirm shows Clear Data? question") {
    navigate_to_clear_data_confirm();

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[2].text) == "Clear Data?");
    CHECK(v.list.rows[2].disabled == true);
  }

  SECTION("cancel returns to Clear Data without emitting an action") {
    for (const char *cancel : {"Back", "No"}) {
      ui.reset_to_home();
      navigate_to_clear_data_confirm();
      CHECK(open_row(ui, cancel).action == UIAction::None);
      CHECK(ui.current_screen() == Screen::Settings);
      const auto values = ui.build_values(make_default_ctx());
      CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Clear Data");
    }
  }
}

// ============================================================================
// Confirm (CO2 calibration)
// ============================================================================

TEST_CASE("UIManager: CO2 calibration confirm dialog", "[UIManager][confirm][co2]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  // Helper: navigate to Settings → Operations → CO2 Calibration → Confirm
  auto navigate_to_co2_confirm = [&]() {
    go_to_group(ui, "Operations");
    open_row(ui, "CO2 Calibration");
  };

  SECTION("Yes in confirm returns CalibrateCo2") {
    navigate_to_co2_confirm();
    CHECK(ui.current_screen() == Screen::Confirm);

    // Navigate to Yes (index 4)
    press(ui, InputSource::TouchDown); // 1→2
    press(ui, InputSource::TouchDown); // 2→3
    press(ui, InputSource::TouchDown); // 3→4 (Yes)
    auto result = press(ui, InputSource::TouchEnter);

    CHECK(result.action == UIAction::CalibrateCo2);
    CHECK(ui.current_screen() == Screen::Home);
  }

  SECTION("No in confirm returns to Operations on CO2 row") {
    navigate_to_co2_confirm();
    CHECK(ui.current_screen() == Screen::Confirm);

    // Navigate to No (index 3)
    press(ui, InputSource::TouchDown); // 1→2
    press(ui, InputSource::TouchDown); // 2→3 (No)
    CHECK(press(ui, InputSource::TouchEnter).action == UIAction::None);

    CHECK(ui.current_screen() == Screen::Operations);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "CO2 Calibration");
  }

  SECTION("Back in confirm returns to Operations on CO2 row") {
    navigate_to_co2_confirm();
    CHECK(ui.current_screen() == Screen::Confirm);

    // Cursor starts on Back (index 1)
    CHECK(press(ui, InputSource::TouchEnter).action == UIAction::None);

    CHECK(ui.current_screen() == Screen::Operations);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "CO2 Calibration");
  }

  SECTION("confirm shows Calibrate CO2? question") {
    navigate_to_co2_confirm();

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[2].text) == "Calibrate CO2?");
    CHECK(v.list.rows[2].disabled == true);
  }
}

// ============================================================================
// Hardware Test submenu (Settings → Hardware Test → FG Learning)
// ============================================================================

TEST_CASE("UIManager: Hardware Test submenu navigation", "[UIManager][hwtest]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  auto navigate_to_hardware_test = [&]() { go_to_group(ui, "Hardware Test"); };

  SECTION("Settings row opens the Hardware Test submenu") {
    navigate_to_hardware_test();
    CHECK(ui.current_screen() == Screen::HardwareTest);

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[0].text) == "Exit");
    CHECK(std::string(v.list.rows[1].text) == "Back");
    CHECK(std::string(v.list.rows[2].text) == "Peripheral Test");
    CHECK(std::string(v.list.rows[3].text) == "GPS Test");
    CHECK(std::string(v.list.rows[4].text) == "Accelerometer Test");
    CHECK(std::string(v.list.rows[5].text) == "Battery Calibration");
    CHECK(std::string(v.list.rows[6].text) == "Play Melody");
    CHECK(v.list.row_count == 7);
  }

  SECTION("Back returns to Settings on the Hardware Test row") {
    navigate_to_hardware_test();
    open_row(ui, "Back");
    CHECK(ui.current_screen() == Screen::Settings);

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[v.list.selected_row].text) == "Hardware Test");
  }

  SECTION("double-press backs out of the submenu to Settings") {
    navigate_to_hardware_test();
    double_press(ui);
    CHECK(ui.current_screen() == Screen::Settings);
  }
}

TEST_CASE("UIManager: V2 hides Battery Calibration without breaking Hardware Test navigation",
          "[UIManager][hwtest][v2]") {
  auto config = DEFAULT_UI_CONFIG;
  config.capabilities = board_capabilities(BoardVariant::V2);
  UIManager ui(config);
  go_to_group(ui, "Hardware Test");

  check_rows(ui,
             {"Exit", "Back", "Peripheral Test", "GPS Test", "Accelerometer Test", "Play Melody"});

  SECTION("navigation wraps between Play Melody and Exit") {
    select_row(ui, "Play Melody");
    press(ui, InputSource::TouchDown);
    auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Exit");
    press(ui, InputSource::TouchUp);
    values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Play Melody");
  }

  SECTION("the former calibration row opens Play Melody and returns to its selection") {
    select_row(ui, "Accelerometer Test");
    press(ui, InputSource::TouchDown);
    CHECK(press(ui, InputSource::TouchEnter).action == UIAction::None);
    REQUIRE(ui.current_screen() == Screen::SettingsChoice);
    check_rows(ui, {"Exit", "Back", "Chime", "Tetris"});
    CHECK(open_row(ui, "Chime").action == UIAction::PlayMelody);
    REQUIRE(ui.current_screen() == Screen::HardwareTest);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Play Melody");
  }
}

TEST_CASE("UIManager: hardware menu items follow independent board capabilities",
          "[UIManager][capabilities]") {
  struct Case {
    BoardCapabilities capabilities;
    bool touch_led;
    bool battery_calibration;
  };
  const Case cases[] = {
      {{}, false, false},
      {{BoardFeature::TouchLed}, true, false},
      {{BoardFeature::BatteryCalibration}, false, true},
      {{BoardFeature::TouchLed, BoardFeature::BatteryCalibration}, true, true},
  };
  for (const auto &test : cases) {
    CAPTURE(test.touch_led, test.battery_calibration);
    auto config = DEFAULT_UI_CONFIG;
    config.capabilities = test.capabilities;
    for (const auto *group : {"Display & Touch", "Hardware Test"}) {
      UIManager ui(config);
      go_to_group(ui, group);
      const auto values = ui.build_values(make_default_ctx());
      bool touch_led_found = false;
      bool battery_calibration_found = false;
      for (uint8_t row = 0; row < values.list.row_count; ++row) {
        const std::string text = values.list.rows[row].text;
        touch_led_found |= text.rfind("Touch LED:", 0) == 0;
        battery_calibration_found |= text == "Battery Calibration";
      }
      if (ui.current_screen() == Screen::DisplayTouch) {
        CHECK(touch_led_found == test.touch_led);
      } else {
        CHECK(battery_calibration_found == test.battery_calibration);
      }
    }
  }
}

TEST_CASE("UIManager: FG Learning arm confirm dialog", "[UIManager][hwtest][fg]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  auto navigate_to_fg_confirm = [&]() {
    go_to_group(ui, "Hardware Test");
    open_row(ui, "Battery Calibration");
  };

  SECTION("FG Learning row opens the confirm dialog with a strong question") {
    navigate_to_fg_confirm();
    CHECK(ui.current_screen() == Screen::Confirm);

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[2].text) == "Start Battery Calibration?");
    CHECK(v.list.rows[2].disabled == true);
  }

  SECTION("Yes emits ArmFgLearning") {
    navigate_to_fg_confirm();
    press(ui, InputSource::TouchDown); // 1→2 (question, non-selectable)
    press(ui, InputSource::TouchDown); // 2→3 (No)
    press(ui, InputSource::TouchDown); // 3→4 (Yes)
    auto result = press(ui, InputSource::TouchEnter);

    CHECK(result.action == UIAction::ArmFgLearning);
  }

  SECTION("No returns to the Hardware Test submenu on the FG Learning row") {
    navigate_to_fg_confirm();
    press(ui, InputSource::TouchDown); // 1→2
    press(ui, InputSource::TouchDown); // 2→3 (No)
    press(ui, InputSource::TouchEnter);

    CHECK(ui.current_screen() == Screen::HardwareTest);
    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[v.list.selected_row].text) == "Battery Calibration");
  }

  SECTION("Back returns to the Hardware Test submenu") {
    navigate_to_fg_confirm();
    // Cursor starts on Back (index 1).
    press(ui, InputSource::TouchEnter);
    CHECK(ui.current_screen() == Screen::HardwareTest);
  }
}

TEST_CASE("UIManager: Peripheral Test flow", "[UIManager][hwtest][peripheral]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  auto open_peripheral = [&]() {
    go_to_group(ui, "Hardware Test");
    return open_row(ui, "Peripheral Test");
  };

  SECTION("selecting the row starts the flow") {
    auto result = open_peripheral();
    CHECK(result.action == UIAction::RunPeripheralTest);
    CHECK(ui.current_screen() == Screen::PeripheralTest);
    CHECK(std::string(ui.build_values(make_default_ctx()).list.rows[0].text) ==
          "Back LED cycling?");
  }

  SECTION("actuator step emits Pass then Fail") {
    open_peripheral();
    // Default view is an actuator step with the cursor on Pass.
    auto pass = press(ui, InputSource::TouchEnter);
    CHECK(pass.action == UIAction::PeripheralStepPass);

    // Toggle to Fail then confirm.
    press(ui, InputSource::TouchDown);
    auto fail = press(ui, InputSource::TouchEnter);
    CHECK(fail.action == UIAction::PeripheralStepFail);
  }

  SECTION("testing view ignores input") {
    open_peripheral();
    PeripheralTestView v{};
    v.kind = PeripheralTestView::Kind::Testing;
    ui.set_peripheral_test_view(v);

    auto r = press(ui, InputSource::TouchEnter);
    CHECK(r.action == UIAction::None);
    CHECK(ui.current_screen() == Screen::PeripheralTest);
  }

  SECTION("summary renders result and tap exits to submenu") {
    open_peripheral();
    PeripheralTestView v{};
    v.kind = PeripheralTestView::Kind::Summary;
    v.overall = true;
    v.co2 = true;
    v.pm = false;
    ui.set_peripheral_test_view(v);

    auto ctx = make_default_ctx();
    DisplayValues dv = ui.build_values(ctx);
    REQUIRE(dv.list.row_count == 9);
    CHECK(std::string(dv.list.rows[1].text) == "Back LED: FAIL");
    CHECK(std::string(dv.list.rows[0].text) == "PASS - tap to exit");
    CHECK(std::string(dv.list.rows[5].text) == "CO2: PASS");
    CHECK(std::string(dv.list.rows[6].text) == "PM: FAIL");

    auto r = press(ui, InputSource::TouchEnter);
    CHECK(r.action == UIAction::PeripheralTestExit);
    CHECK(ui.current_screen() == Screen::HardwareTest);
  }
}

TEST_CASE("UIManager: GPS Test screen", "[UIManager][hwtest][gps]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  auto open_gps = [&]() {
    go_to_group(ui, "Hardware Test");
    return open_row(ui, "GPS Test");
  };

  SECTION("GPS Test is available with Wi-Fi Off") {
    GoSettings settings{};
    settings.wifi_enabled = false;
    ui.sync_settings(settings);
    auto result = open_gps();
    CHECK(result.action == UIAction::OpenGpsTest);
    CHECK(ui.current_screen() == Screen::GpsTest);
  }

  SECTION("selecting the row opens the live screen and emits OpenGpsTest") {
    auto result = open_gps();
    CHECK(result.action == UIAction::OpenGpsTest);
    CHECK(ui.current_screen() == Screen::GpsTest);
  }

  SECTION("renders parsed fields; running TTFF has a trailing marker") {
    open_gps();
    GpsData gps{};
    gps.fix.fix_type = GpsFixType::Fix3D;
    gps.fix.satellite_count = 9;
    gps.fix.hdop = 1.2f;
    gps.position.latitude = 12.34567;
    gps.position.longitude = 98.76543;
    gps.timestamp = GpsTimestamp{2026, 7, 6, 8, 5, 3, true};

    auto ctx = make_default_ctx();
    ctx.gps_data = &gps;
    ctx.gps_test.ttff_secs = 83; // 01:23
    ctx.gps_test.ttff_fixed = false;

    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[0].text) == "GPS Test - tap to exit");
    CHECK(std::string(v.list.rows[1].text) == "TTFF: 01:23 ...");
    CHECK(std::string(v.list.rows[2].text) == "Fix: 3D");
    CHECK(std::string(v.list.rows[3].text) == "Sats: 9");
    CHECK(std::string(v.list.rows[4].text) == "HDOP: 1.2");
    CHECK(std::string(v.list.rows[7].text) == "UTC: 08:05:03");
  }

  SECTION("frozen TTFF drops the trailing marker; no-fix fields show dashes") {
    open_gps();
    GpsData gps{}; // NoFix, invalid position/timestamp

    auto ctx = make_default_ctx();
    ctx.gps_data = &gps;
    ctx.gps_test.ttff_secs = 5;
    ctx.gps_test.ttff_fixed = true;

    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[1].text) == "TTFF: 00:05");
    CHECK(std::string(v.list.rows[2].text) == "Fix: NoFix");
    CHECK(std::string(v.list.rows[3].text) == "Sats: --");
    CHECK(std::string(v.list.rows[5].text) == "Lat: --");
    CHECK(std::string(v.list.rows[7].text) == "UTC: No time");
  }

  SECTION("any tap exits to the Hardware Test submenu on the GPS row") {
    open_gps();
    press(ui, InputSource::TouchDown); // any touch exits
    CHECK(ui.current_screen() == Screen::HardwareTest);

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[v.list.selected_row].text) == "GPS Test");
  }
}

TEST_CASE("UIManager: Accel Test screen", "[UIManager][hwtest][accel]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  auto open_accel = [&]() {
    go_to_group(ui, "Hardware Test");
    return open_row(ui, "Accelerometer Test");
  };

  SECTION("selecting the row opens the live screen and emits OpenAccelTest") {
    auto result = open_accel();
    CHECK(result.action == UIAction::OpenAccelTest);
    CHECK(ui.current_screen() == Screen::AccelTest);
  }

  SECTION("renders WHO_AM_I, X/Y/Z, magnitude, and a PASS result") {
    open_accel();
    auto ctx = make_default_ctx();
    ctx.accel_test.who_am_i = 0x33;
    ctx.accel_test.id_ok = true;
    ctx.accel_test.read_ok = true;
    ctx.accel_test.x_mg = 10;
    ctx.accel_test.y_mg = -20;
    ctx.accel_test.z_mg = 1000;
    ctx.accel_test.magnitude_mg = 1000;
    ctx.accel_test.pass = true;

    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[0].text) == "Accel Test - tap to exit");
    CHECK(std::string(v.list.rows[1].text) == "WHO_AM_I: 0x33 (OK)");
    CHECK(std::string(v.list.rows[2].text) == "X: 10 mg");
    CHECK(std::string(v.list.rows[3].text) == "Y: -20 mg");
    CHECK(std::string(v.list.rows[4].text) == "Z: 1000 mg");
    CHECK(std::string(v.list.rows[5].text) == "|a|: 1000 mg");
    CHECK(std::string(v.list.rows[6].text) == "Result: PASS");
  }

  SECTION("bad identity / unreadable sensor shows BAD, dashes, and FAIL") {
    open_accel();
    auto ctx = make_default_ctx();
    ctx.accel_test.who_am_i = 0x00;
    ctx.accel_test.id_ok = false;
    ctx.accel_test.read_ok = false;
    ctx.accel_test.pass = false;

    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[1].text) == "WHO_AM_I: 0x00 (BAD)");
    CHECK(std::string(v.list.rows[2].text) == "X: --");
    CHECK(std::string(v.list.rows[5].text) == "|a|: --");
    CHECK(std::string(v.list.rows[6].text) == "Result: FAIL");
  }

  SECTION("any tap exits to the Hardware Test submenu on the Accel row") {
    open_accel();
    press(ui, InputSource::TouchDown); // any touch exits
    CHECK(ui.current_screen() == Screen::HardwareTest);

    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(std::string(v.list.rows[v.list.selected_row].text) == "Accelerometer Test");
  }
}

// ============================================================================
// Tag list
// ============================================================================

TEST_CASE("UIManager: tag list", "[UIManager][tag]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  // Tag list is no longer reachable from the main menu (Add Tag removed),
  // but the tag list screen plumbing is preserved for future use.
  // Test it by forcing the screen directly.

  SECTION("selecting a tag returns SaveTag with index") {
    ui.set_screen(Screen::TagList);
    CHECK(ui.current_screen() == Screen::TagList);

    // Default cursor is at index 1 (Back). One down reaches first tag.
    press(ui, InputSource::TouchDown); // 1→2 (first tag: "Traffic Emissions")
    auto result = press(ui, InputSource::TouchEnter);

    CHECK(result.action == UIAction::SaveTag);
    CHECK(result.tag_index == 0);
    REQUIRE(result.tag_label != nullptr);
    CHECK(std::string(result.tag_label) == "Traffic Emissions");
    CHECK(ui.current_screen() == Screen::Home);
  }
}

// ============================================================================
// reset_to_home
// ============================================================================

TEST_CASE("UIManager: reset_to_home", "[UIManager][reset]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  press(ui, InputSource::TouchDown);  // Select a metric
  press(ui, InputSource::TouchEnter); // Go to MainMenu

  CHECK(ui.current_screen() == Screen::MainMenu);

  ui.reset_to_home();

  CHECK(ui.current_screen() == Screen::Home);

  auto ctx = make_default_ctx();
  DisplayValues v = ui.build_values(ctx);
  CHECK(v.home.active_metric == Metric::None);
}

// ============================================================================
// set_screen
// ============================================================================

TEST_CASE("UIManager: set_screen", "[UIManager][screen]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.set_screen(Screen::ShutdownUser);
  CHECK(ui.current_screen() == Screen::ShutdownUser);

  ui.set_screen(Screen::ShutdownCharging);
  CHECK(ui.current_screen() == Screen::ShutdownCharging);

  ui.set_screen(Screen::ShutdownCharged);
  CHECK(ui.current_screen() == Screen::ShutdownCharged);

  ui.set_screen(Screen::ShutdownDischarge);
  CHECK(ui.current_screen() == Screen::ShutdownDischarge);

  ui.set_screen(Screen::ShutdownTemperature);
  CHECK(ui.current_screen() == Screen::ShutdownTemperature);

  ui.set_screen(Screen::ShutdownTemperatureLow);
  CHECK(ui.current_screen() == Screen::ShutdownTemperatureLow);

  ui.set_screen(Screen::Home);
  CHECK(ui.current_screen() == Screen::Home);
}

// ============================================================================
// Long press ignored
// ============================================================================

TEST_CASE("UIManager: TouchEnter gestures (back / exit to home)", "[UIManager][input]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  SECTION("Long-press on Home is a no-op") {
    auto result = long_press(ui);
    CHECK(result.action == UIAction::None);
    CHECK(ui.current_screen() == Screen::Home);
  }

  SECTION("Double-press on Home is a no-op") {
    auto result = double_press(ui);
    CHECK(result.action == UIAction::None);
    CHECK(ui.current_screen() == Screen::Home);
  }

  SECTION("Double-press from MainMenu goes back to Home") {
    press(ui, InputSource::TouchEnter); // Home → MainMenu
    double_press(ui);
    CHECK(ui.current_screen() == Screen::Home);
  }

  SECTION("Double-press from Settings goes back to MainMenu (cursor on Settings)") {
    go_to_settings(ui);
    double_press(ui);

    CHECK(ui.current_screen() == Screen::MainMenu);
    auto ctx = make_default_ctx();
    DisplayValues v = ui.build_values(ctx);
    CHECK(v.list.selected_row == 2); // cursor restored to "Settings"
  }

  SECTION("Double-press from SettingsChoice goes back to its group") {
    go_to_group(ui, "Display & Touch");
    open_row(ui, "Temperature Unit");
    double_press(ui);
    CHECK(ui.current_screen() == Screen::DisplayTouch);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Temperature Unit: C");
  }

  SECTION("Double-press from About goes back to Settings on About") {
    go_to_group(ui, "About Device");
    double_press(ui);
    CHECK(ui.current_screen() == Screen::Settings);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "About Device");
  }

  SECTION("Long-press from a deep screen exits straight to Home") {
    go_to_settings(ui);
    CHECK(ui.current_screen() == Screen::Settings);
    long_press(ui);
    CHECK(ui.current_screen() == Screen::Home);
  }

  SECTION("Long-press from MainMenu exits to Home") {
    press(ui, InputSource::TouchEnter); // Home → MainMenu
    long_press(ui);
    CHECK(ui.current_screen() == Screen::Home);
  }
}

// ============================================================================
// Info screen
// ============================================================================

TEST_CASE("UIManager: show_info sets Screen::Info and stores the text", "[UIManager][info]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.show_info("Connecting to saved Wi-Fi...");
  CHECK(ui.current_screen() == Screen::Info);

  DisplayValues v = ui.build_values(make_default_ctx());
  REQUIRE(v.info_text != nullptr);
  CHECK(std::string(v.info_text) == "Connecting to saved Wi-Fi...");
}

TEST_CASE("wifi_failure_text maps reasons to UI phrases", "[UIManager][info][wifi]") {
  using R = WifiDisconnectReason;
  CHECK(std::string(wifi_failure_text(R::auth_failed)) == "Wrong password");
  CHECK(std::string(wifi_failure_text(R::no_ap_found)) == "Network not found");
  CHECK(std::string(wifi_failure_text(R::assoc_failed)) == "Connection refused");
  CHECK(std::string(wifi_failure_text(R::dhcp_failed)) == "No IP address");
  CHECK(std::string(wifi_failure_text(R::connection_lost)) == "No response");
  // Reasons outside the bring-up policy fall back to a generic phrase.
  CHECK(std::string(wifi_failure_text(R::unknown)) == "Connection failed");
  CHECK(std::string(wifi_failure_text(R::requested_by_user)) == "Connection failed");
}

TEST_CASE("UIManager: build_values passes Wi-Fi enabled/connected through", "[UIManager][wifi]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  BuildContext ctx = make_default_ctx();

  ctx.connectivity.wifi_enabled = true;
  ctx.connectivity.wifi_connected = true;
  DisplayValues v = ui.build_values(ctx);
  CHECK(v.header.connectivity.wifi_enabled);
  CHECK(v.header.connectivity.wifi_connected);

  // Disconnected: icon still shown, but distinct glyph state.
  ctx.connectivity.wifi_connected = false;
  v = ui.build_values(ctx);
  CHECK(v.header.connectivity.wifi_enabled);
  CHECK_FALSE(v.header.connectivity.wifi_connected);
}

TEST_CASE("UIManager: Screen::Info ignores all touch input", "[UIManager][info]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  ui.show_info("Trying default Wi-Fi...");

  CHECK(press(ui, InputSource::TouchUp).action == UIAction::None);
  CHECK(press(ui, InputSource::TouchDown).action == UIAction::None);
  CHECK(press(ui, InputSource::TouchEnter).action == UIAction::None);
  CHECK(ui.current_screen() == Screen::Info);
}

TEST_CASE("UIManager: snackbar is suppressed on all session screens",
          "[UIManager][session][snackbar]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  bool persistent = false;
  SECTION("ordinary message") {}
  SECTION("persistent progress") { persistent = true; }
  ui.show_snackbar("Message", persistent);

  // Home — snackbar visible.
  auto ctx = make_default_ctx();
  ui.mark_snackbar_submitted(100);
  REQUIRE(ui.build_values(ctx).snackbar_text != nullptr);

  ui.show_info("Preparing stationary mode...");
  CHECK(ui.build_values(ctx).snackbar_text == nullptr);

  ui.open_provisioning(ProvisioningTransport::BleOnly);
  CHECK(ui.build_values(ctx).snackbar_text == nullptr);

  ui.open_provisioning_confirm(0);
  CHECK(ui.build_values(ctx).snackbar_text == nullptr);
}

// ============================================================================
// Provisioning page (two-row layout + confirm overlay)
// ============================================================================

TEST_CASE("UIManager: open_provisioning resets per-session state", "[UIManager][provisioning]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  // Dirty state from a "previous session" — should not leak after open.
  ui.open_provisioning(ProvisioningTransport::BleOnly);
  ui.open_provisioning_confirm(1);           // Cancel setup.
  press(ui, InputSource::TouchDown);         // Yes.
  ui.set_provisioning_connected(0x0104a8c0); // 192.168.4.1
  ui.set_provisioning_ui_state(ProvisioningUiState::Connecting);

  ui.open_provisioning(ProvisioningTransport::WifiOnly);

  DisplayValues v = ui.build_values(make_default_ctx());
  CHECK(ui.current_screen() == Screen::Provisioning);
  CHECK(v.provisioning.transport == static_cast<uint8_t>(ProvisioningTransport::WifiOnly));
  REQUIRE(v.provisioning.status != nullptr);
  CHECK(std::string(v.provisioning.status) == "Waiting for setup...");
  CHECK(v.list.selected_row == 0);
  CHECK(v.list.row_count == 2);

  press(ui, InputSource::TouchEnter); // Reopened session starts on switch transport.
  v = ui.build_values(make_default_ctx());
  REQUIRE(v.screen == Screen::ProvisioningConfirm);
  REQUIRE(v.list.row_count == 1);
  CHECK(std::string(v.list.rows[0].text) == "Switch to app setup?");
  CHECK(v.list.selected_row == 0); // No, even though the previous session selected Yes.
}

TEST_CASE("UIManager: provisioning rows are two action rows with transport-aware labels",
          "[UIManager][provisioning]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.open_provisioning(ProvisioningTransport::BleOnly);
  DisplayValues v = ui.build_values(make_default_ctx());
  REQUIRE(v.list.row_count == 2);
  CHECK(std::string(v.list.rows[0].text) == "Use portal");
  CHECK(std::string(v.list.rows[1].text) == "Cancel setup");

  ui.open_provisioning(ProvisioningTransport::WifiOnly);
  v = ui.build_values(make_default_ctx());
  CHECK(std::string(v.list.rows[0].text) == "Use app");
  CHECK(std::string(v.list.rows[1].text) == "Cancel setup");
}

TEST_CASE("UIManager: provisioning TouchUp/Down toggles between two rows",
          "[UIManager][provisioning]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  ui.open_provisioning(ProvisioningTransport::BleOnly);

  CHECK(ui.build_values(make_default_ctx()).list.selected_row == 0);
  press(ui, InputSource::TouchDown);
  CHECK(ui.build_values(make_default_ctx()).list.selected_row == 1);
  press(ui, InputSource::TouchDown);
  CHECK(ui.build_values(make_default_ctx()).list.selected_row == 0);
  press(ui, InputSource::TouchUp);
  CHECK(ui.build_values(make_default_ctx()).list.selected_row == 1);
}

TEST_CASE("UIManager: provisioning TouchEnter opens ProvisioningConfirm with the row kind",
          "[UIManager][provisioning][confirm]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  ui.open_provisioning(ProvisioningTransport::BleOnly);

  // Row 0 (switch transport) — kind=0
  auto result = press(ui, InputSource::TouchEnter);
  CHECK(result.action == UIAction::None);
  CHECK(ui.current_screen() == Screen::ProvisioningConfirm);
  DisplayValues v = ui.build_values(make_default_ctx());
  CHECK(std::string(v.list.rows[0].text) == "Switch to Wi-Fi setup?");
  CHECK(v.list.selected_row == 0); // No default

  // Back to Provisioning via No.
  press(ui, InputSource::TouchEnter);
  CHECK(ui.current_screen() == Screen::Provisioning);

  // Row 1 (cancel) — kind=1
  press(ui, InputSource::TouchDown); // cursor 0 -> 1
  press(ui, InputSource::TouchEnter);
  CHECK(ui.current_screen() == Screen::ProvisioningConfirm);
  CHECK(std::string(ui.build_values(make_default_ctx()).list.rows[0].text) == "Cancel setup?");
}

TEST_CASE("UIManager: ProvisioningConfirm question is transport- and kind-aware",
          "[UIManager][provisioning][confirm]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.open_provisioning(ProvisioningTransport::BleOnly);
  ui.open_provisioning_confirm(0); // switch transport
  DisplayValues v = ui.build_values(make_default_ctx());
  REQUIRE(v.list.row_count >= 1);
  CHECK(std::string(v.list.rows[0].text) == "Switch to Wi-Fi setup?");

  ui.open_provisioning(ProvisioningTransport::WifiOnly);
  ui.open_provisioning_confirm(0);
  v = ui.build_values(make_default_ctx());
  CHECK(std::string(v.list.rows[0].text) == "Switch to app setup?");

  ui.open_provisioning_confirm(1); // cancel
  v = ui.build_values(make_default_ctx());
  CHECK(std::string(v.list.rows[0].text) == "Cancel setup?");
}

TEST_CASE("UIManager: ProvisioningConfirm No returns to Provisioning with no action",
          "[UIManager][provisioning][confirm]") {
  for (const auto transport : {ProvisioningTransport::BleOnly, ProvisioningTransport::WifiOnly}) {
    for (const uint8_t kind : {0, 1}) {
      CAPTURE(transport, kind);
      UIManager ui(DEFAULT_UI_CONFIG);
      ui.open_provisioning(transport);
      ui.open_provisioning_confirm(kind);
      REQUIRE(ui.build_values(make_default_ctx()).list.selected_row == 0);

      auto result = press(ui, InputSource::TouchEnter); // No is index 0 (default)
      CHECK(result.action == UIAction::None);
      CHECK(ui.current_screen() == Screen::Provisioning);
      CHECK(ui.provisioning_transport() == transport);
    }
  }
}

TEST_CASE("UIManager: ProvisioningConfirm Yes on switch emits ConfirmSwitch",
          "[UIManager][provisioning][confirm]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  ui.open_provisioning(ProvisioningTransport::BleOnly);
  ui.open_provisioning_confirm(0);

  press(ui, InputSource::TouchDown); // No -> Yes
  auto result = press(ui, InputSource::TouchEnter);
  CHECK(result.action == UIAction::ConfirmSwitchProvisioningTransport);
  CHECK(ui.current_screen() == Screen::Provisioning);
}

TEST_CASE("UIManager: ProvisioningConfirm Yes on cancel emits ConfirmCancel",
          "[UIManager][provisioning][confirm]") {
  for (const auto transport : {ProvisioningTransport::BleOnly, ProvisioningTransport::WifiOnly}) {
    CAPTURE(transport);
    UIManager ui(DEFAULT_UI_CONFIG);
    ui.open_provisioning(transport);
    press(ui, InputSource::TouchDown); // Switch transport -> Cancel setup
    press(ui, InputSource::TouchEnter);
    REQUIRE(ui.current_screen() == Screen::ProvisioningConfirm);
    REQUIRE(ui.build_values(make_default_ctx()).list.selected_row == 0);

    press(ui, InputSource::TouchDown); // No -> Yes
    auto result = press(ui, InputSource::TouchEnter);
    CHECK(result.action == UIAction::ConfirmCancelProvisioning);
    // Stay on ProvisioningConfirm until orchestrator tears the session down.
    CHECK(ui.current_screen() == Screen::ProvisioningConfirm);
  }
}

TEST_CASE("UIManager: open_provisioning_confirm resets cursor to No",
          "[UIManager][provisioning][confirm]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  ui.open_provisioning(ProvisioningTransport::BleOnly);

  // First confirm session — toggle to Yes.
  ui.open_provisioning_confirm(0);
  press(ui, InputSource::TouchDown);
  CHECK(ui.build_values(make_default_ctx()).list.selected_row == 1);

  // Re-open via TouchEnter on Provisioning — cursor should reset to No.
  ui.set_screen(Screen::Provisioning);
  press(ui, InputSource::TouchEnter);
  CHECK(ui.build_values(make_default_ctx()).list.selected_row == 0);
}

// ============================================================================
// Provisioning status text
// ============================================================================

TEST_CASE("UIManager: WaitingForCredentials text varies with transport",
          "[UIManager][provisioning][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.set_provisioning_transport(ProvisioningTransport::BleOnly);
  ui.set_provisioning_ui_state(ProvisioningUiState::WaitingForCredentials);
  CHECK(std::string(ui.build_values(make_default_ctx()).provisioning.status) ==
        "Waiting for app...");

  ui.set_provisioning_transport(ProvisioningTransport::WifiOnly);
  CHECK(std::string(ui.build_values(make_default_ctx()).provisioning.status) ==
        "Waiting for setup...");
}

TEST_CASE("UIManager: SwitchingTransport names the target transport",
          "[UIManager][provisioning][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.set_provisioning_transport(ProvisioningTransport::BleOnly);
  ui.set_provisioning_ui_state(ProvisioningUiState::SwitchingTransport);
  CHECK(std::string(ui.build_values(make_default_ctx()).provisioning.status) ==
        "Switching to Wi-Fi...");

  ui.set_provisioning_transport(ProvisioningTransport::WifiOnly);
  CHECK(std::string(ui.build_values(make_default_ctx()).provisioning.status) ==
        "Switching to BLE...");
}

TEST_CASE("UIManager: Connecting/ConnectFailed map to fixed ASCII text",
          "[UIManager][provisioning][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.set_provisioning_ui_state(ProvisioningUiState::Connecting);
  CHECK(std::string(ui.build_values(make_default_ctx()).provisioning.status) == "Connecting...");

  ui.set_provisioning_ui_state(ProvisioningUiState::ConnectFailed);
  CHECK(std::string(ui.build_values(make_default_ctx()).provisioning.status) ==
        "Connect failed - try again");
}

TEST_CASE("UIManager: set_provisioning_connected formats Connected! a.b.c.d",
          "[UIManager][provisioning][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.set_provisioning_connected(0x0104a8c0); // network byte order: 192.168.4.1
  DisplayValues v = ui.build_values(make_default_ctx());
  REQUIRE(v.provisioning.status != nullptr);
  CHECK(std::string(v.provisioning.status) == "Connected! 192.168.4.1");
}

TEST_CASE("UIManager: set_provisioning_connected(0) restores transport-derived status",
          "[UIManager][provisioning][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);

  ui.set_provisioning_transport(ProvisioningTransport::BleOnly);
  ui.set_provisioning_ui_state(ProvisioningUiState::WaitingForCredentials);
  ui.set_provisioning_connected(0xffffffff);
  REQUIRE(std::string(ui.build_values(make_default_ctx()).provisioning.status) ==
          "Connected! 255.255.255.255");

  ui.set_provisioning_connected(0);
  // After clear, the underlying UI state may still be Connected — restore
  // to WaitingForCredentials to verify the IP override is gone.
  ui.set_provisioning_ui_state(ProvisioningUiState::WaitingForCredentials);
  CHECK(std::string(ui.build_values(make_default_ctx()).provisioning.status) ==
        "Waiting for app...");
}

TEST_CASE("UIManager: Idle clears provisioning status", "[UIManager][provisioning][status]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  ui.set_provisioning_ui_state(ProvisioningUiState::WaitingForCredentials);
  ui.set_provisioning_ui_state(ProvisioningUiState::Idle);
  CHECK(ui.build_values(make_default_ctx()).provisioning.status == nullptr);
}

TEST_CASE("UIManager: provisioning_ap_ssid is built from serial number",
          "[UIManager][provisioning]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  ui.open_provisioning(ProvisioningTransport::WifiOnly);
  DisplayValues v = ui.build_values(make_default_ctx());
  REQUIRE(v.provisioning.ap_ssid != nullptr);
  CHECK(std::string(v.provisioning.ap_ssid) == "airgradient-AABBCCDDEEFF");
}

TEST_CASE("UIManager: interval boundary controls the compact home layout", "[UIManager][chart]") {
  Measures sensors{};
  sensors.temp_hum_a.temperature = 26.0f;
  sensors.temp_hum_a.humidity = 45.0f;
  MeasuresAGo cache[2]{};
  cache[0].pm_a.pm_25 = 10.0f;
  cache[1].pm_a.pm_25 = 20.0f;
  BuildContext ctx{.sensor_data = sensors};
  ctx.history.samples = cache;
  ctx.history.count = 2;
  ctx.locked = true;

  for (int interval : {1, 60, 299, 300, 301}) {
    CAPTURE(interval);
    UIManager ui(DEFAULT_UI_CONFIG);
    ui.sync_tracking_state(TrackingState::Recording);
    GoSettings settings{};
    settings.tracking_interval_seconds = interval;
    ui.sync_settings(settings);
    const auto v = ui.build_values(ctx);
    CHECK(v.home.show_temp_hum == (interval >= 300));
    CHECK(v.home.active_metric == Metric::None);
    CHECK(v.chart_metric() == Metric::Pm25);
    CHECK(v.home.chart.count == 2);
    // Visibility never invalidates readings or mutates the source data.
    CHECK(v.home.readings.temperature_c == 26.0f);
    CHECK(v.home.readings.humidity_pct == 45.0f);
    CHECK(sensors.temp_hum_a.temperature == 26.0f);
    CHECK(sensors.temp_hum_a.humidity == 45.0f);
  }
}

TEST_CASE("UIManager: compact browsing and locking reset to the default PM chart",
          "[UIManager][metric]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  ui.sync_tracking_state(TrackingState::Recording);
  GoSettings settings{};
  settings.tracking_interval_seconds = 60;
  ui.sync_settings(settings);
  MeasuresAGo cache[2]{};
  cache[0].pm_a.pm_25 = 10.0f;
  cache[1].pm_a.pm_25 = 30.0f;
  cache[0].co2.co2 = 500;
  cache[1].co2.co2 = 800;
  auto ctx = make_default_ctx();
  ctx.history.samples = cache;
  ctx.history.count = 2;

  auto v = ui.build_values(ctx);
  CHECK(v.home.active_metric == Metric::None);
  CHECK(v.chart_metric() == Metric::Pm25);
  CHECK(v.home.chart.min == 10.0f);
  CHECK(v.home.chart.max == 30.0f);
  press(ui, InputSource::TouchDown);
  CHECK(ui.build_values(ctx).home.active_metric == Metric::Pm25);
  press(ui, InputSource::TouchDown);
  v = ui.build_values(ctx);
  CHECK(v.home.active_metric == Metric::Co2);
  CHECK(v.chart_metric() == Metric::Co2);
  CHECK(v.home.chart.min == 500.0f);
  CHECK(v.home.chart.max == 800.0f);
  for (auto metric : {Metric::Tvoc, Metric::Nox, Metric::Pressure, Metric::Altitude}) {
    press(ui, InputSource::TouchDown);
    CHECK(ui.build_values(ctx).home.active_metric == metric);
  }
  press(ui, InputSource::TouchDown);
  CHECK(ui.build_values(ctx).home.active_metric == Metric::None);
  press(ui, InputSource::TouchUp);
  CHECK(ui.build_values(ctx).home.active_metric == Metric::Altitude);

  // Even before navigation reset, a locked view cannot retain another metric chart.
  ctx.locked = true;
  v = ui.build_values(ctx);
  CHECK(v.home.active_metric == Metric::None);
  CHECK(v.chart_metric() == Metric::Pm25);
  CHECK(v.home.chart.min == 10.0f);
  CHECK(v.home.chart.max == 30.0f);
  ui.reset_to_home(); // Existing orchestrator lock behavior.
  ctx.locked = false;
  CHECK(ui.build_values(ctx).home.active_metric == Metric::None);
  CHECK(ui.build_values(ctx).chart_metric() == Metric::Pm25);
}

TEST_CASE("UIManager: interval changes remove hidden metric focus", "[UIManager][metric]") {
  for (int selected_steps : {3, 4}) {
    UIManager ui(DEFAULT_UI_CONFIG);
    ui.sync_tracking_state(TrackingState::Recording);
    GoSettings settings{};
    settings.tracking_interval_seconds = 300;
    ui.sync_settings(settings);
    auto ctx = make_default_ctx();
    for (int i = 0; i < selected_steps; ++i)
      press(ui, InputSource::TouchDown);
    REQUIRE(ui.build_values(ctx).home.active_metric ==
            (selected_steps == 3 ? Metric::Temp : Metric::Humidity));
    settings.tracking_interval_seconds = 299;
    ui.sync_settings(settings);
    CHECK_FALSE(ui.build_values(ctx).home.show_temp_hum);
    CHECK(ui.build_values(ctx).home.active_metric == Metric::None);
    CHECK(ui.build_values(ctx).chart_metric() == Metric::Pm25);
    settings.tracking_interval_seconds = 300;
    ui.sync_settings(settings);
    CHECK(ui.build_values(ctx).home.show_temp_hum);
    CHECK(ui.build_values(ctx).chart_metric() == Metric::Pm25);
    press(ui, InputSource::TouchUp);
    CHECK(ui.build_values(ctx).home.active_metric == Metric::Altitude);
  }
}

TEST_CASE("UIManager: default PM chart handles empty and invalid history", "[UIManager][chart]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  GoSettings settings{};
  settings.tracking_interval_seconds = 60;
  ui.sync_settings(settings);
  auto ctx = make_default_ctx();
  auto v = ui.build_values(ctx);
  CHECK(v.home.chart.samples == nullptr);
  CHECK(v.home.chart.count == 0);

  MeasuresAGo cache[4]{};
  cache[1].pm_a.pm_25 = std::numeric_limits<float>::quiet_NaN();
  cache[2].pm_a.pm_25 = std::numeric_limits<float>::infinity();
  ctx.history.samples = cache;
  ctx.history.count = 4;
  v = ui.build_values(ctx);
  CHECK(v.home.chart.samples == nullptr);
  CHECK(v.home.chart.count == 0);
  cache[3].pm_a.pm_25 = 12.0f;
  v = ui.build_values(ctx);
  REQUIRE(v.home.chart.samples != nullptr);
  CHECK(v.home.chart.count == 1);
  CHECK(v.home.chart.samples[0] == 12.0f);
  CHECK(v.home.chart.min == 12.0f);
  CHECK(v.home.chart.max == 12.0f);
}

TEST_CASE("UIManager: pinned chart is independent of browsing and lock state",
          "[UIManager][chart]") {
  for (int interval : {60, 300}) {
    UIManager ui(DEFAULT_UI_CONFIG);
    GoSettings settings{};
    settings.tracking_interval_seconds = interval;
    settings.pinned_chart = Metric::Co2;
    ui.sync_settings(settings);
    auto ctx = make_default_ctx();
    auto v = ui.build_values(ctx);
    CHECK(v.chart_metric() == Metric::Co2);
    CHECK_FALSE(v.browsing_chart());
    press(ui, InputSource::TouchDown);
    v = ui.build_values(ctx);
    CHECK(v.chart_metric() == Metric::Pm25);
    CHECK(v.browsing_chart());
    GoSettings saved{};
    ui.apply_to_settings(saved);
    CHECK(saved.pinned_chart == Metric::Co2);
    ctx.locked = true;
    v = ui.build_values(ctx);
    CHECK(v.chart_metric() == Metric::Co2);
    CHECK_FALSE(v.browsing_chart());
    ui.reset_to_home();
    ctx.locked = false;
    CHECK(ui.build_values(ctx).chart_metric() == Metric::Co2);
    CHECK_FALSE(ui.build_values(ctx).browsing_chart());

    settings.pinned_chart = Metric::None;
    ui.sync_settings(settings);
    CHECK(ui.build_values(ctx).chart_metric() == Metric::None);
    ctx.locked = true;
    CHECK(ui.build_values(ctx).chart_metric() == Metric::None);
    ctx.locked = false;
    press(ui, InputSource::TouchDown);
    CHECK(ui.build_values(ctx).chart_metric() == Metric::Pm25);
  }
}

TEST_CASE("UIManager: pinned chart hint uses only the empty overview row", "[UIManager][chart]") {
  for (int interval : {30, 299, 300, 600}) {
    CAPTURE(interval);
    UIManager ui(DEFAULT_UI_CONFIG);
    ui.sync_tracking_state(TrackingState::Recording);
    GoSettings settings{};
    settings.tracking_interval_seconds = interval;
    settings.pinned_chart = Metric::None;
    ui.sync_settings(settings);
    auto ctx = make_default_ctx();

    for (bool locked : {false, true}) {
      ctx.locked = locked;
      CHECK(ui.build_values(ctx).show_pinned_chart_hint() == (interval < 300));
    }

    ctx.locked = false;
    press(ui, InputSource::TouchDown);
    REQUIRE(ui.build_values(ctx).browsing_chart());
    CHECK_FALSE(ui.build_values(ctx).show_pinned_chart_hint());

    ctx.locked = true;
    CHECK(ui.build_values(ctx).show_pinned_chart_hint() == (interval < 300));
    ui.reset_to_home();
    ctx.locked = false;
    CHECK(ui.build_values(ctx).show_pinned_chart_hint() == (interval < 300));
  }
}

TEST_CASE("UIManager: selected charts never show the pin hint even without history",
          "[UIManager][chart]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  GoSettings settings{};
  settings.tracking_interval_seconds = 30;
  auto ctx = make_default_ctx();
  for (auto metric : {Metric::Pm25, Metric::Co2, Metric::Temp, Metric::Humidity, Metric::Tvoc,
                      Metric::Nox, Metric::Pressure, Metric::Altitude}) {
    CAPTURE(static_cast<int>(metric));
    settings.pinned_chart = metric;
    ui.sync_settings(settings);
    for (bool locked : {false, true}) {
      ctx.locked = locked;
      const auto v = ui.build_values(ctx);
      CHECK(v.home.chart.count == 0);
      CHECK_FALSE(v.show_pinned_chart_hint());
    }
  }
}

TEST_CASE("UIManager: hidden pinned chart returns when the interval permits it",
          "[UIManager][chart]") {
  for (auto metric : {Metric::Temp, Metric::Humidity}) {
    UIManager ui(DEFAULT_UI_CONFIG);
    ui.sync_tracking_state(TrackingState::Recording);
    GoSettings settings{};
    settings.pinned_chart = metric;
    for (int interval : {300, 299, 301}) {
      settings.tracking_interval_seconds = interval;
      ui.sync_settings(settings);
      for (bool locked : {true, false}) {
        auto ctx = make_default_ctx();
        ctx.locked = locked;
        const auto v = ui.build_values(ctx);
        CHECK(v.chart_metric() == (interval < 300 ? Metric::None : metric));
        CHECK_FALSE(v.browsing_chart());
      }
      GoSettings saved{};
      ui.apply_to_settings(saved);
      CHECK(saved.pinned_chart == metric);
    }
  }
}

TEST_CASE("UIManager: Pinned Chart menu scrolls to every choice and applies None",
          "[UIManager][settings]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  GoSettings settings{};
  settings.pinned_chart = Metric::Altitude;
  ui.sync_settings(settings);
  go_to_group(ui, "Display & Touch");
  open_row(ui, "Pinned Chart");
  auto ctx = make_default_ctx();
  auto v = ui.build_values(ctx);
  REQUIRE(v.list.selected_row < v.list.row_count);
  CHECK(std::string(v.list.rows[v.list.selected_row].text) == "Altitude");
  CHECK(v.list.row_count <= MAX_LIST_ROWS);
  // The last option is beyond the first page, and must still be selectable.
  CHECK(press(ui, InputSource::TouchEnter).action == UIAction::SettingsChanged);
  open_row(ui, "Pinned Chart");
  select_row(ui, "None");
  CHECK(press(ui, InputSource::TouchEnter).action == UIAction::SettingsChanged);
  GoSettings saved{};
  ui.apply_to_settings(saved);
  CHECK(saved.pinned_chart == Metric::None);
  CHECK(ui.current_screen() == Screen::DisplayTouch);
}

TEST_CASE("UIManager: every chart extracts its own valid history", "[UIManager][chart]") {
  MeasuresAGo cache[3]{};
  cache[0].pm_a.pm_25 = 12.0f;
  cache[0].co2.co2 = 650;
  cache[0].temp_hum_a = {21.0f, 45.0f};
  cache[0].tvoc_nox.tvoc_index = 110;
  cache[0].tvoc_nox.nox_index = 8;
  cache[0].pressure = {1013.0f, -42.0f};
  cache[2] = cache[0];
  cache[2].pressure.altitude = 100.0f;
  const float expected[] = {12.0f, 650.0f, 21.0f, 45.0f, 110.0f, 8.0f, 1013.0f, -42.0f};
  UIManager ui(DEFAULT_UI_CONFIG);
  GoSettings settings{};
  settings.tracking_interval_seconds = 300;
  ui.sync_settings(settings);
  auto ctx = make_default_ctx();
  ctx.history.samples = cache;
  ctx.history.count = 3;
  for (int i = 0; i < 8; ++i) {
    press(ui, InputSource::TouchDown);
    auto v = ui.build_values(ctx);
    CAPTURE(i);
    CHECK(v.chart_metric() == static_cast<Metric>(i + 1));
    REQUIRE(v.home.chart.samples != nullptr);
    REQUIRE(v.home.chart.count == 2);
    CHECK(v.home.chart.samples[0] == expected[i]);
    CHECK(v.home.chart.min == expected[i]);
    CHECK(v.home.chart.max == (i == 7 ? 100.0f : expected[i]));
  }
  // Pressure remains chartable when altitude alone fails validation.
  cache[0].pressure.altitude = MeasuresInvalid::ALTITUDE;
  cache[2].pressure.altitude = std::numeric_limits<float>::quiet_NaN();
  auto v = ui.build_values(ctx);
  CHECK(v.home.chart.count == 0);
  CHECK(v.home.chart.samples == nullptr);
  press(ui, InputSource::TouchUp);
  v = ui.build_values(ctx);
  CHECK(v.chart_metric() == Metric::Pressure);
  CHECK(v.home.chart.count == 2);
  CHECK(v.home.chart.min == 1013.0f);
}

TEST_CASE("UIManager: LED Indicator shows its value and retains the selected option",
          "[UIManager][settings][led]") {
  for (const auto initial : {BackLedIndicator::Aqi, BackLedIndicator::Co2}) {
    UIManager ui(DEFAULT_UI_CONFIG);
    GoSettings settings{};
    settings.back_led_indicator = initial;
    settings.back_led_brightness = LedBrightness::Off;
    ui.sync_settings(settings);
    go_to_group(ui, "Display & Touch");
    auto values = ui.build_values(make_default_ctx());
    REQUIRE(values.list.row_count == MAX_LIST_ROWS - 1);
    select_row(ui, "LED Indicator");
    values = ui.build_values(make_default_ctx());
    const char *initial_label =
        initial == BackLedIndicator::Aqi ? "LED Indicator: AQI" : "LED Indicator: CO2";
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == initial_label);
    open_row(ui, "LED Indicator");
    check_rows(ui, {"Exit", "Back", "AQI", "CO2"});
    CHECK(ui.build_values(make_default_ctx()).list.selected_row ==
          2 + static_cast<uint8_t>(initial));
    const auto next =
        initial == BackLedIndicator::Aqi ? BackLedIndicator::Co2 : BackLedIndicator::Aqi;
    select_row(ui, next == BackLedIndicator::Aqi ? "AQI" : "CO2");
    CHECK(press(ui, InputSource::TouchEnter).action == UIAction::SettingsChanged);
    REQUIRE(ui.current_screen() == Screen::DisplayTouch);
    ui.apply_to_settings(settings);
    CHECK(settings.back_led_indicator == next);
    CHECK(settings.back_led_brightness == LedBrightness::Off);
    values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) ==
          (next == BackLedIndicator::Aqi ? "LED Indicator: AQI" : "LED Indicator: CO2"));
    open_row(ui, "LED Indicator");
    CHECK(ui.build_values(make_default_ctx()).list.selected_row == 2 + static_cast<uint8_t>(next));
  }
}

TEST_CASE("UIManager: Start Tracking waits for a duration choice while Idle",
          "[UIManager][tracking][duration]") {
  const uint16_t minutes[] = {0, 15, 30, 60, 120, 240, 480};
  const char *labels[] = {"Off", "15 min", "30 min", "60 min", "120 min", "240 min", "480 min"};
  for (int i = 0; i < 7; ++i) {
    CAPTURE(i);
    UIManager ui(DEFAULT_UI_CONFIG);
    press(ui, InputSource::TouchEnter);
    CHECK(open_row(ui, "Start Tracking").action == UIAction::None);
    REQUIRE(ui.current_screen() == Screen::SettingsChoice);
    ui.sync_tracking_state(TrackingState::Idle);
    REQUIRE(ui.current_screen() == Screen::SettingsChoice);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Off");

    const auto result = open_row(ui, labels[i]);
    CHECK(result.action == UIAction::StartTracking);
    CHECK(result.duration_minutes == minutes[i]);
    CHECK(ui.current_screen() == Screen::Home);
  }
}

TEST_CASE("UIManager: leaving the initial duration picker does not start tracking",
          "[UIManager][tracking][duration]") {
  UIManager ui(DEFAULT_UI_CONFIG);
  press(ui, InputSource::TouchEnter);
  open_row(ui, "Start Tracking");
  REQUIRE(ui.current_screen() == Screen::SettingsChoice);
  SECTION("Back returns to Start Tracking") {
    CHECK(open_row(ui, "Back").action == UIAction::None);
    REQUIRE(ui.current_screen() == Screen::MainMenu);
    const auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Start Tracking");
  }
  SECTION("Exit returns Home") {
    CHECK(open_row(ui, "Exit").action == UIAction::None);
    CHECK(ui.current_screen() == Screen::Home);
  }
  SECTION("Double press returns to the menu") {
    CHECK(double_press(ui).action == UIAction::None);
    CHECK(ui.current_screen() == Screen::MainMenu);
  }
  SECTION("Long press returns Home") {
    CHECK(long_press(ui).action == UIAction::None);
    CHECK(ui.current_screen() == Screen::Home);
  }
}

TEST_CASE("UIManager: duration choices return minutes and expiry leaves the picker",
          "[UIManager][duration]") {
  const uint16_t minutes[] = {0, 15, 30, 60, 120, 240, 480};
  const char *labels[] = {"Off", "15 min", "30 min", "60 min", "120 min", "240 min", "480 min"};
  for (bool paused : {false, true}) {
    for (int i = 0; i < 7; ++i) {
      UIManager ui(DEFAULT_UI_CONFIG);
      auto ctx = make_default_ctx();
      ctx.tracking_state = paused ? TrackingState::Paused : TrackingState::Recording;
      ui.sync_tracking_state(ctx.tracking_state);
      ui.set_screen(Screen::TrackingMenu);
      CHECK(open_row(ui, "Stop after: Off", ctx).action == UIAction::None);
      REQUIRE(ui.current_screen() == Screen::SettingsChoice);
      const auto result = open_row(ui, labels[i], ctx);
      CHECK(result.action == UIAction::SetTrackingDuration);
      CHECK(result.duration_minutes == minutes[i]);
      REQUIRE(ui.current_screen() == Screen::TrackingMenu);
      ctx.tracking_remaining_minutes = 1440;
      CHECK(std::string(ui.build_values(ctx).list.rows[5].text) == "Stop in: 1440m");
      open_row(ui, "Stop in: 1440m", ctx);
      ui.sync_tracking_state(TrackingState::Idle);
      CHECK(ui.current_screen() == Screen::MainMenu);
      CHECK(double_press(ui).action == UIAction::None);
      CHECK(ui.current_screen() == Screen::Home);
    }
  }
}

TEST_CASE("UIManager: GPS choices contain only Off and On When Tracking", "[UIManager][gps]") {
  for (const auto initial : {GpsMode::AlwaysOff, GpsMode::OnWhenTracking}) {
    UIManager ui(DEFAULT_UI_CONFIG);
    GoSettings settings{};
    settings.gps_mode = initial;
    ui.sync_settings(settings);
    go_to_group(ui, "Operations");
    open_row(ui, "GPS:");
    check_rows(ui, {"Exit", "Back", "Always Off", "On When Tracking"});
    auto values = ui.build_values(make_default_ctx());
    CHECK(std::string(values.list.rows[values.list.selected_row].text) ==
          (initial == GpsMode::AlwaysOff ? "Always Off" : "On When Tracking"));
    const auto next = initial == GpsMode::AlwaysOff ? GpsMode::OnWhenTracking : GpsMode::AlwaysOff;
    CHECK(open_row(ui, next == GpsMode::AlwaysOff ? "Always Off" : "On When Tracking").action ==
          UIAction::SettingsChanged);
    ui.apply_to_settings(settings);
    CHECK(settings.gps_mode == next);
  }
}

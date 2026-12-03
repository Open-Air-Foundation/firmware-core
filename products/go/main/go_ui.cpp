#include "go_ui.h"
#include "go_display_chart.h"

#include <cstdio>
#include <cstring>

#include "common.h"
#include "go_type_helpers.hpp"
#include "services/provisioning_qr.h"

// First-boot setup QR target. Short redirect -> low QR version, scannable
// on the 128x250 panel.
static constexpr const char *SETUP_GUIDE_URL = "https://l.airgradient.net/GO";

// ---------------------------------------------------------------------------
// Setting option labels
// ---------------------------------------------------------------------------

static const char *const UNITS_OPTIONS[] = {"C", "F"};
static constexpr uint8_t UNITS_COUNT = 2;

static const char *const ALTITUDE_UNIT_OPTIONS[] = {"m", "ft"};
static constexpr uint8_t ALTITUDE_UNIT_COUNT = 2;

static const char *const PM_DISPLAY_OPTIONS[] = {"ug/m3", "USAQI"};
static constexpr uint8_t PM_DISPLAY_COUNT = 2;

struct MeasureIntervalOption {
  int seconds;
  const char *label;
};

static constexpr MeasureIntervalOption MEASURE_INTERVAL_OPTIONS[] = {
    {3, "3s"}, {10, "10s"}, {30, "30s"}, {60, "60s"}, {300, "5m"}, {900, "15m"}, {3600, "1h"},
};
static constexpr uint8_t MEASURE_INTERVAL_COUNT =
    sizeof(MEASURE_INTERVAL_OPTIONS) / sizeof(MEASURE_INTERVAL_OPTIONS[0]);
static const char *const GPS_MODE_OPTIONS[] = {"Always Off", "On When Tracking", "Always On"};
static constexpr uint8_t GPS_MODE_COUNT = 3;

static const char *const AUTO_LOCK_OPTIONS[] = {"Off", "10 Seconds", "30 Seconds", "60 Seconds"};
static constexpr uint8_t AUTO_LOCK_COUNT = 4;

static const char *const LED_BRIGHTNESS_OPTIONS[] = {"Off", "Dim", "Mid", "Bright"};
static constexpr uint8_t LED_BRIGHTNESS_COUNT = 4;
static const char *const LED_INDICATOR_OPTIONS[] = {"AQI", "CO2"};
static constexpr uint8_t LED_INDICATOR_COUNT = 2;

static const char *const TOUCH_LED_OPTIONS[] = {"Off", "Dim", "Bright"};
static constexpr uint8_t TOUCH_LED_COUNT = 3;

static const char *const BUZZER_OPTIONS[] = {"Off", "On"};
static constexpr uint8_t BUZZER_COUNT = 2;

static const char *const LOCAL_SERVER_OPTIONS[] = {"Off", "On"};
static constexpr uint8_t LOCAL_SERVER_COUNT = 2;

static const char *const MELODY_OPTIONS[] = {"Chime", "Tetris"};
static constexpr uint8_t MELODY_COUNT = 2;

// Tag labels (indices 2..11 in the tag list screen)
static const char *const TAG_LABELS[] = {
    "Traffic Emissions", "Road Dust",         "Construction Work", "Biomass Burning",
    "Garbage Burning",   "Factory Emissions", "Smoking/Vaping",    "Cooking",
    "Paint/Solvents",    "Other Pollution",
};
static constexpr uint8_t TAG_COUNT = 10;

// ---------------------------------------------------------------------------
// Menu row index constants (separate from SettingId)
// ---------------------------------------------------------------------------

static constexpr uint8_t MENU_TRACKING = 1;
static constexpr uint8_t TRACKING_MENU_TOTAL = 6;
static constexpr uint8_t TRACKING_DURATION = 5;
static constexpr uint16_t TRACKING_DURATION_MINUTES[] = {0, 15, 30, 60, 120, 240, 480};
static const char *const TRACKING_DURATION_OPTIONS[] = {"Off",     "15 min",  "30 min", "60 min",
                                                        "120 min", "240 min", "480 min"};
static constexpr uint8_t TRACKING_DURATION_COUNT = 7;
static constexpr uint8_t TRACKING_BACK = 1;
static constexpr uint8_t TRACKING_STATUS = 2;
static constexpr uint8_t TRACKING_PAUSE_RESUME = 3;
static constexpr uint8_t TRACKING_STOP = 4;
static constexpr uint8_t TRACKING_STATUS_SWITCH = 2;
static constexpr uint8_t TRACKING_STATUS_SELECTABLE_ROWS = 3;
static constexpr uint8_t TRACKING_STATUS_TOTAL = 9;
// 19 characters fit the list font; nine rows leave the snackbar area clear.
static constexpr size_t TRACKING_STATUS_LABEL_CAPACITY = 20;
static constexpr uint32_t SECONDS_PER_MINUTE = 60;
static constexpr uint32_t SECONDS_PER_HOUR = 60 * SECONDS_PER_MINUTE;
static constexpr uint32_t SECONDS_PER_DAY = 24 * SECONDS_PER_HOUR;
static constexpr float HDOP_SCIENTIFIC_THRESHOLD = 10000.0f;
static constexpr uint8_t MENU_SETTINGS = 2;
static constexpr uint8_t SETTINGS_OPERATIONS = 2;
static constexpr uint8_t SETTINGS_WIFI = 3;
static constexpr uint8_t SETTINGS_DISPLAY_TOUCH = 4;
static constexpr uint8_t SETTINGS_SETUP_GUIDE = 5;
static constexpr uint8_t SETTINGS_ABOUT = 6;
static constexpr uint8_t SETTINGS_HARDWARE_TEST = 7;
static constexpr uint8_t SETTINGS_CLEAR_DATA = 8;
static constexpr uint8_t SETTINGS_TOTAL = 9;        // indices 0..8
static constexpr uint8_t TAG_LIST_TOTAL = 12;       // indices 0..11
static constexpr uint8_t MAIN_MENU_TOTAL = 3;       // indices 0..2
static constexpr uint8_t CONFIRM_TOTAL = 5;         // indices 0..4
static constexpr uint8_t ABOUT_SELECTABLE_ROWS = 2; // indices 0..1

// ---------------------------------------------------------------------------
// Hardware Test submenu
// ---------------------------------------------------------------------------
// Rows: Exit, Back, Peripheral, GPS, Accel, FG Learning, Play Melody.
static constexpr uint8_t HW_TEST_PERIPHERAL = 2;
static constexpr uint8_t HW_TEST_GPS = 3;
static constexpr uint8_t HW_TEST_ACCEL = 4;
static constexpr uint8_t HW_TEST_FG_LEARNING = 5;
static constexpr uint8_t HW_TEST_TOTAL = 7;

/// Visible content items per page (excluding Exit/Back header rows).
static constexpr uint8_t PAGE_SIZE = 8;

// Indexed by the persisted Metric enum, including the no-selection dashboard.
static const char *const CHART_OPTIONS[] = {"None", "PM2.5", "CO2",      "Temperature", "Humidity",
                                            "TVOC", "NOx",   "Pressure", "Altitude"};
static constexpr uint8_t CHART_OPTION_COUNT = sizeof(CHART_OPTIONS) / sizeof(CHART_OPTIONS[0]);
static_assert(CHART_OPTION_COUNT == static_cast<int>(Metric::Altitude) + 1);

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

/// Copy text into a DisplayValues row slot.
static void copy_row(DisplayValues &v, uint8_t index, const char *text, bool disabled) {
  if (index >= MAX_LIST_ROWS)
    return;
  if (text != nullptr) {
    (void)snprintf(v.list.rows[index].text, sizeof(v.list.rows[index].text), "%s", text);
  } else {
    v.list.rows[index].text[0] = '\0';
  }
  v.list.rows[index].disabled = disabled;
}

/// Circular modulo that handles negative values.
static int wrap(int value, int count) { return ((value % count) + count) % count; }

/// Compute page-based scroll start for a given logical index.
/// Indices 0-1 (Exit/Back) always map to scroll 0.
static uint8_t page_scroll(uint8_t index) {
  if (index <= 1)
    return 0;
  return (uint8_t)(((index - 2) / PAGE_SIZE) * PAGE_SIZE);
}

/// Convert a logical list index to its display row, given the scroll offset.
/// Indices 0-1 map directly; content indices are offset by scroll.
static uint8_t display_row(uint8_t index, uint8_t scroll) {
  if (index <= 1)
    return index;
  return (uint8_t)(2 + (index - 2 - scroll));
}

/// Return the fixed option index for an exact interval match, or -1 for custom.
static int measure_interval_option_index(int seconds) {
  for (uint8_t i = 0; i < MEASURE_INTERVAL_COUNT; ++i) {
    if (MEASURE_INTERVAL_OPTIONS[i].seconds == seconds)
      return i;
  }
  return -1;
}

static bool is_custom_measure_interval(int seconds) {
  return measure_interval_option_index(seconds) < 0;
}

static uint8_t measure_interval_option_start(bool idle) {
  const int minimum = idle ? IDLE_INTERVAL_SECONDS_MIN : TRACKING_INTERVAL_SECONDS_MIN;
  uint8_t start = 0;
  while (start < MEASURE_INTERVAL_COUNT && MEASURE_INTERVAL_OPTIONS[start].seconds < minimum)
    ++start;
  return start;
}

static void copy_tracking_duration(DisplayValues &v, uint8_t row, const char *label,
                                   uint32_t seconds) {
  char text[TRACKING_STATUS_LABEL_CAPACITY];
  if (seconds == TRACKING_TIME_INVALID_S) {
    (void)snprintf(text, sizeof(text), "%s --", label);
  } else if (seconds < SECONDS_PER_DAY) {
    (void)snprintf(text, sizeof(text), "%s %02lu:%02lu:%02lu", label,
                   static_cast<unsigned long>(seconds / SECONDS_PER_HOUR),
                   static_cast<unsigned long>((seconds % SECONDS_PER_HOUR) / SECONDS_PER_MINUTE),
                   static_cast<unsigned long>(seconds % SECONDS_PER_MINUTE));
  } else {
    (void)snprintf(text, sizeof(text), "%s %lud%02lu:%02lu", label,
                   static_cast<unsigned long>(seconds / SECONDS_PER_DAY),
                   static_cast<unsigned long>((seconds % SECONDS_PER_DAY) / SECONDS_PER_HOUR),
                   static_cast<unsigned long>((seconds % SECONDS_PER_HOUR) / SECONDS_PER_MINUTE));
  }
  copy_row(v, row, text, true);
}

// ---------------------------------------------------------------------------
// UIManager — construction
// ---------------------------------------------------------------------------

UIManager::UIManager(const Config &config) : _config(config) {
  (void)snprintf(_about_firmware, sizeof(_about_firmware), "Firmware %s",
                 _config.firmware_version ? _config.firmware_version : "?");
  (void)snprintf(_about_serial, sizeof(_about_serial), "Serial %s",
                 _config.serial_number ? _config.serial_number : "?");

  // Captive-portal SSID; matches ProvisioningManager's "airgradient-<serial>"
  // convention.  Reused by the instruction line and the Wi-Fi QR encoder.
  if (_config.serial_number != nullptr && _config.serial_number[0] != '\0') {
    (void)snprintf(_ap_ssid_buf, sizeof(_ap_ssid_buf), "airgradient-%s", _config.serial_number);
  } else {
    _ap_ssid_buf[0] = '\0';
  }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

UIActionResult UIManager::handle_input(InputSource source, InputType type) {
  if (_screen == Screen::GettingStarted && _getting_started_from_boot) {
    return dispatch_getting_started(source, type);
  }
  // TouchEnter (CH1) gestures: long-press exits the menu to Home, double-press
  // navigates back one level.  Both are no-ops outside the regular menu tree
  // (Home, setup sessions, non-interactive screens).
  if (source == InputSource::TouchEnter) {
    if (type == InputType::LongPress) {
      if (is_on_menu_screen()) {
        go_home();
      }
      return {};
    }
    if (type == InputType::DoublePress) {
      navigate_back();
      return {};
    }
  }

  // Everything below is per-screen short-press navigation.
  if (type != InputType::ShortPress)
    return {};

  switch (_screen) {
  case Screen::Home:
    return dispatch_home(source, type);
  case Screen::MainMenu:
    return dispatch_menu(source, type);
  case Screen::TrackingMenu:
    return dispatch_tracking_menu(source, type);
  case Screen::TrackingStatus:
    return dispatch_tracking_status(source, type);
  case Screen::Settings:
    return dispatch_settings(source, type);
  case Screen::WifiSettings:
  case Screen::Operations:
  case Screen::DisplayTouch:
    return dispatch_settings_group(source, type);
  case Screen::SettingsChoice:
    return dispatch_settings_choice(source, type);
  case Screen::TagList:
    return dispatch_tag_list(source, type);
  case Screen::About:
    return dispatch_about(source, type);
  case Screen::Confirm:
    return dispatch_confirm(source, type);
  case Screen::Provisioning:
    return dispatch_provisioning(source, type);
  case Screen::ProvisioningConfirm:
    return dispatch_provisioning_confirm(source, type);
  case Screen::GettingStarted:
    return dispatch_getting_started(source, type);
  case Screen::HardwareTest:
    return dispatch_hardware_test(source, type);
  case Screen::PeripheralTest:
    return dispatch_peripheral_test(source, type);
  case Screen::GpsTest:
    return dispatch_gps_test(source, type);
  case Screen::AccelTest:
    return dispatch_accel_test(source, type);
  case Screen::ShutdownUser:
  case Screen::ShutdownCharging:
  case Screen::ShutdownCharged:
  case Screen::ShutdownDischarge:
  case Screen::ShutdownTemperature:
  case Screen::ShutdownTemperatureLow:
  case Screen::PairingPasskey:
  case Screen::Info:
  // FG learning screens are owned by FgLearningRunner, not UIManager.
  case Screen::FgLearnCharging:
  case Screen::FgLearnResting:
  case Screen::FgLearnUnplug:
  case Screen::DischargeComplete:
  case Screen::FgLearnVerifying:
  case Screen::FgLearnComplete:
  case Screen::FgLearnFailed:
    // Info has no interactive elements.  Shutdown* / PairingPasskey have
    // no row-cursor either.  Drop all input.
    return {};
  }
  return {};
}

DisplayValues UIManager::build_values(const BuildContext &ctx) const {
  DisplayValues v{};

  // --- Sensor readings (channel A) ---
  v.home.readings.co2_ppm = ctx.sensor_data.co2.co2;
  v.home.readings.pm25_ugm3 = ctx.sensor_data.pm_a.pm_25;
  v.home.readings.temperature_c = ctx.sensor_data.temp_hum_a.temperature;
  v.home.readings.humidity_pct = ctx.sensor_data.temp_hum_a.humidity;
  v.home.readings.tvoc_index = ctx.sensor_data.tvoc_nox.tvoc_index;
  v.home.readings.nox_index = ctx.sensor_data.tvoc_nox.nox_index;
  v.home.readings.pressure_hpa = ctx.sensor_data.pressure.pressure;
  v.home.readings.altitude_m = ctx.sensor_data.pressure.altitude;

  // --- Header ---
  v.header.battery = ctx.battery;
  v.header.connectivity = ctx.connectivity;
  v.header.locked = ctx.locked;
  v.header.tracking_state = ctx.tracking_state;
  v.header.datetime_valid = ctx.datetime_valid;
  v.header.logging_active = ctx.logging_active;
  v.home.display_off = ctx.display_off;
  v.preferences.use_fahrenheit = (_setting_units == 1);
  v.preferences.use_feet = (_setting_altitude_unit == 1);
  v.preferences.pm_use_usaqi = (_setting_pm_display == 1);

  // --- Screen navigation ---
  v.screen = _screen;
  v.home.active_metric = _active_metric;
  v.home.show_temp_hum = display_temp_hum_for_interval(setting_measure_interval_seconds());
  v.home.pinned_chart = _setting_pinned_chart;
  if (ctx.locked)
    v.home.active_metric = Metric::None;

  // --- Populate rows based on current screen ---
  switch (_screen) {
  case Screen::Home:
    populate_chart(v, ctx.history);
    break;
  case Screen::MainMenu:
    populate_menu_rows(v);
    populate_chart(v, ctx.history);
    break;
  case Screen::TrackingMenu:
    populate_tracking_rows(v, ctx.tracking_remaining_minutes);
    break;
  case Screen::TrackingStatus:
    populate_tracking_status_rows(v, ctx.tracking_status, ctx.tracking_state,
                                  ctx.connectivity.gps_enabled, ctx.gps_data);
    break;
  case Screen::Settings:
    populate_settings_rows(v);
    break;
  case Screen::WifiSettings:
  case Screen::Operations:
  case Screen::DisplayTouch:
    populate_settings_group_rows(v);
    break;
  case Screen::SettingsChoice:
    populate_settings_choice_rows(v);
    break;
  case Screen::TagList:
    populate_tag_list_rows(v);
    break;
  case Screen::About:
    populate_about_rows(v);
    break;
  case Screen::Confirm:
    populate_confirm_rows(v);
    break;
  case Screen::ShutdownUser:
  case Screen::ShutdownCharging:
  case Screen::ShutdownCharged:
  case Screen::ShutdownDischarge:
  case Screen::ShutdownTemperature:
  case Screen::ShutdownTemperatureLow:
    break;
  case Screen::PairingPasskey:
    v.ble_passkey = _ble_passkey;
    break;
  case Screen::Provisioning:
    populate_provisioning_rows(v);
    break;
  case Screen::ProvisioningConfirm:
    populate_provisioning_confirm_rows(v);
    break;
  case Screen::Info:
    // Info renders v.info_text directly; no row population needed.
    break;
  case Screen::GettingStarted:
    populate_getting_started_rows(v);
    break;
  case Screen::HardwareTest:
    populate_hardware_test_rows(v);
    break;
  case Screen::PeripheralTest:
    populate_peripheral_test_rows(v);
    break;
  case Screen::GpsTest:
    populate_gps_test_rows(v, ctx.gps_data, ctx.gps_test);
    break;
  case Screen::AccelTest:
    populate_accel_test_rows(v, ctx.accel_test);
    break;
  // FG learning screens are built by FgLearningRunner, not UIManager.
  case Screen::FgLearnCharging:
  case Screen::FgLearnResting:
  case Screen::FgLearnUnplug:
  case Screen::DischargeComplete:
  case Screen::FgLearnVerifying:
  case Screen::FgLearnComplete:
  case Screen::FgLearnFailed:
    break;
  }

  // Provisioning-screen status surfaces here so the renderer can show
  // it on Screen::Provisioning. Home conveys network state purely via
  // the status-bar Wi-Fi icon (spec: no persistent Home status line).
  v.provisioning.transport = static_cast<uint8_t>(_provisioning_transport);
  v.provisioning.status = provisioning_status_text();

  // Captive-portal SSID/password for Provisioning instruction lines.
  // SSID is null when no serial was configured -> renderer placeholder.
  v.provisioning.ap_ssid = (_ap_ssid_buf[0] != '\0') ? _ap_ssid_buf : nullptr;
  v.provisioning.ap_password = _config.ap_password;

  // Only publish the QR pointer on the Provisioning screen to avoid
  // pinning stale state in frames built for other screens.
  // Only publish the QR on screens that render it; avoids pinning stale state.
  if (_screen == Screen::Provisioning || _screen == Screen::GettingStarted) {
    v.qr = &_qr;
  }

  // --- Info screen text ---
  v.info_text = (_screen == Screen::Info && _info_text[0] != '\0') ? _info_text : nullptr;

  // --- Snackbar ---
  // Snackbars are suppressed on every session screen so a stale "Mode
  // changed" / "Locked" / "Wi-Fi connected" cannot leak onto the bring-up
  // narration or the Provisioning page.  The orchestrator clears the
  // snackbar buffer on session entry; this is a belt-and-braces guard.
  const bool session_screen =
      (_screen == Screen::Info || _screen == Screen::Provisioning ||
       _screen == Screen::ProvisioningConfirm || _screen == Screen::GettingStarted);
  const bool snackbar_visible =
      !session_screen && (!snackbar_persistent() ||
                          ((_screen == Screen::Home || is_on_menu_screen()) && !ctx.display_off));
  v.snackbar_text = (snackbar_visible && snackbar_active()) ? _snackbar_text : nullptr;

  return v;
}

void UIManager::set_screen(Screen screen) { _screen = screen; }

void UIManager::open_tracking_status() {
  _tracking_status_view = TrackingStatusView::Session;
  _tracking_status_index = TRACKING_BACK;
  _screen = Screen::TrackingStatus;
}

Screen UIManager::current_screen() const { return _screen; }

bool UIManager::is_on_menu_screen() const {
  switch (_screen) {
  case Screen::MainMenu:
  case Screen::TrackingMenu:
  case Screen::TrackingStatus:
  case Screen::Settings:
  case Screen::WifiSettings:
  case Screen::Operations:
  case Screen::DisplayTouch:
  case Screen::SettingsChoice:
  case Screen::TagList:
  case Screen::Confirm:
  case Screen::About:
  case Screen::HardwareTest:
  case Screen::PeripheralTest:
  // Live test screens; the orchestrator drives their refresh, so suppress
  // background re-renders (and enable long-press-to-Home / double-press-back).
  case Screen::GpsTest:
  case Screen::AccelTest:
  // Suppress background re-renders over the static QR page.
  case Screen::GettingStarted:
    return true;
  default:
    return false;
  }
}

bool UIManager::is_focus_screen() const { return _screen == Screen::PairingPasskey; }

bool UIManager::is_hardware_test_screen() const {
  return _screen == Screen::HardwareTest || _screen == Screen::PeripheralTest ||
         _screen == Screen::GpsTest || _screen == Screen::AccelTest;
}

void UIManager::show_snackbar(const char *text, bool persistent) {
  if (snackbar_persistent() && !persistent) {
    return;
  }
  if (text == nullptr) {
    _snackbar_text[0] = '\0';
  } else {
    (void)snprintf(_snackbar_text, sizeof(_snackbar_text), "%s", text);
  }
  _snackbar_deadline_ms = 0;
  _snackbar_pending = snackbar_active() && !persistent;
  _snackbar_persistent = snackbar_active() && persistent;
}

bool UIManager::snackbar_persistent() const { return _snackbar_persistent; }

bool UIManager::snackbar_pending() const { return _snackbar_pending; }

bool UIManager::mark_snackbar_submitted(uint32_t now_ms) {
  if (!_snackbar_pending) {
    return false;
  }
  _snackbar_pending = false;
  _snackbar_deadline_ms = now_ms + SNACKBAR_DURATION_MS;
  return true;
}

bool UIManager::clear_expired_snackbar(uint32_t now_ms) {
  if (snackbar_active() && !_snackbar_pending && !_snackbar_persistent &&
      static_cast<int32_t>(_snackbar_deadline_ms - now_ms) <= 0) {
    show_snackbar(nullptr);
    return true;
  }
  return false;
}

void UIManager::sync_settings(const GoSettings &s) {
  _setting_units = s.use_fahrenheit ? 1 : 0;
  _setting_altitude_unit = s.use_feet ? 1 : 0;
  _setting_pm_display = s.pm_use_usaqi ? 1 : 0;
  _setting_pinned_chart = s.pinned_chart;

  _setting_tracking_interval_seconds = s.tracking_interval_seconds;
  _setting_idle_interval_seconds = s.idle_interval_seconds;
  _setting_log_measurements = s.log_measurements;
  _setting_wifi = s.wifi_enabled;
  if (!display_temp_hum_for_interval(setting_measure_interval_seconds()) &&
      (_active_metric == Metric::Temp || _active_metric == Metric::Humidity)) {
    _active_metric = Metric::None;
  }

  if (_screen == Screen::SettingsChoice && (_editing_setting_id == SettingId::IdleInterval ||
                                            _editing_setting_id == SettingId::TrackingInterval)) {
    _settings_choice_index = (uint8_t)(2 + setting_current_option(_editing_setting_id));
    sync_choice_scroll();
  }

  // GPS mode
  switch (s.gps_mode) {
  case GpsMode::AlwaysOff:
    _setting_gps_mode = 0;
    break;
  case GpsMode::OnWhenTracking:
    _setting_gps_mode = 1;
    break;
  case GpsMode::AlwaysOn:
    _setting_gps_mode = 2;
    break;
  }

  // Auto-lock: 0=Off, 10=1, 30=2, 60=3
  if (s.auto_lock_seconds <= 0)
    _setting_auto_lock = 0;
  else if (s.auto_lock_seconds <= 10)
    _setting_auto_lock = 1;
  else if (s.auto_lock_seconds <= 30)
    _setting_auto_lock = 2;
  else
    _setting_auto_lock = 3;

  // LED settings — enum values map directly to option indices
  _setting_back_led_brightness = static_cast<uint8_t>(s.back_led_brightness);
  _setting_back_led_indicator = static_cast<uint8_t>(s.back_led_indicator);
  _setting_touch_led = static_cast<uint8_t>(s.touch_led_intensity);
  _setting_buzzer_volume = s.buzzer_enabled ? 1 : 0;
  _setting_local_server = s.local_server_enabled ? 1 : 0;
}

void UIManager::apply_to_settings(GoSettings &settings) const {
  // Boolean flags
  settings.use_fahrenheit = (_setting_units == 1);
  settings.use_feet = (_setting_altitude_unit == 1);
  settings.pm_use_usaqi = (_setting_pm_display == 1);
  settings.pinned_chart = _setting_pinned_chart;

  settings.tracking_interval_seconds = _setting_tracking_interval_seconds;
  settings.idle_interval_seconds = _setting_idle_interval_seconds;

  // GPS mode
  switch (_setting_gps_mode) {
  case 0:
    settings.gps_mode = GpsMode::AlwaysOff;
    break;
  case 1:
    settings.gps_mode = GpsMode::OnWhenTracking;
    break;
  case 2:
    settings.gps_mode = GpsMode::AlwaysOn;
    break;
  default:
    settings.gps_mode = GpsMode::OnWhenTracking;
    break;
  }

  settings.log_measurements = _setting_log_measurements;
  settings.wifi_enabled = _setting_wifi;

  // Auto-lock: index 0=Off(0s), 1=10s, 2=30s, 3=60s
  static constexpr int AUTO_LOCK_SECONDS[] = {0, 10, 30, 60};
  settings.auto_lock_seconds = (_setting_auto_lock < 4) ? AUTO_LOCK_SECONDS[_setting_auto_lock] : 0;

  // LED settings — option indices map directly to enum values
  settings.back_led_brightness = static_cast<LedBrightness>(_setting_back_led_brightness);
  settings.back_led_indicator = static_cast<BackLedIndicator>(_setting_back_led_indicator);
  settings.touch_led_intensity = static_cast<TouchLedIntensity>(_setting_touch_led);
  settings.buzzer_enabled = (_setting_buzzer_volume == 1);
  settings.local_server_enabled = (_setting_local_server == 1);
}

void UIManager::reset_to_home() {
  _screen = Screen::Home;
  _active_metric = Metric::None;
}

void UIManager::show_pairing_passkey(uint32_t passkey) {
  _ble_passkey = passkey;
  _screen = Screen::PairingPasskey;
}

void UIManager::dismiss_pairing_passkey() {
  _ble_passkey = 0;
  if (_screen == Screen::PairingPasskey) {
    _screen = Screen::Home;
    _active_metric = Metric::None;
  }
}

// ---------------------------------------------------------------------------
// Stationary networking surface
// ---------------------------------------------------------------------------

void UIManager::set_provisioning_transport(ProvisioningTransport t) {
  _provisioning_transport = t;
  // Cursor always lands on the switch-transport row (the inactive option).
  _provisioning_row_index = 0;
  // QR payload depends on the active transport.
  _encode_provisioning_qr();
}

ProvisioningTransport UIManager::provisioning_transport() const { return _provisioning_transport; }

void UIManager::set_provisioning_ui_state(ProvisioningUiState s) { _provisioning_ui_state = s; }

void UIManager::show_info(const char *text) {
  if (text == nullptr) {
    _info_text[0] = '\0';
  } else {
    (void)snprintf(_info_text, sizeof(_info_text), "%s", text);
  }
  _screen = Screen::Info;
}

const char *wifi_failure_text(WifiDisconnectReason reason) {
  switch (reason) {
  case WifiDisconnectReason::auth_failed:
    return "Wrong password";
  case WifiDisconnectReason::no_ap_found:
    return "Network not found";
  case WifiDisconnectReason::assoc_failed:
    return "Connection refused";
  case WifiDisconnectReason::dhcp_failed:
    return "No IP address";
  case WifiDisconnectReason::connection_lost:
    return "No response";
  default:
    return "Connection failed";
  }
}

void UIManager::show_getting_started(bool from_boot) {
  _getting_started_from_boot = from_boot;
  // Encode setup QR on entry; failure leaves it empty (renderer skips it).
  (void)AirgradientProvisioning::encode_url_qr(SETUP_GUIDE_URL, &_qr);
  _screen = Screen::GettingStarted;
}

void UIManager::open_provisioning(ProvisioningTransport active) {
  // Idempotent reset — see header for the rationale.  Every entry starts
  // with a clean per-session UI sub-state regardless of how the prior
  // session was torn down.
  _provisioning_transport = active;
  _provisioning_row_index = 0;
  _provisioning_ui_state = ProvisioningUiState::WaitingForCredentials;
  _provisioning_confirm_kind = 0;
  _provisioning_confirm_index = 0;
  _provisioning_connected_ip = 0;
  _screen = Screen::Provisioning;
  _encode_provisioning_qr();
}

void UIManager::open_provisioning_confirm(uint8_t kind) {
  _provisioning_confirm_kind = kind;
  _provisioning_confirm_index = 0; // default highlight on "No"
  _screen = Screen::ProvisioningConfirm;
}

void UIManager::set_provisioning_connected(uint32_t ip) {
  _provisioning_connected_ip = ip;
  if (ip != 0) {
    _provisioning_ui_state = ProvisioningUiState::Connected;
  }
}

const char *UIManager::provisioning_status_text() const {
  // Connected state: formatted "Connected! a.b.c.d" rebuilt on demand so
  // the buffer stays valid across the next DisplayValues snapshot.
  if (_provisioning_ui_state == ProvisioningUiState::Connected || _provisioning_connected_ip != 0) {
    char ip_str[16];
    format_ipv4_be(_provisioning_connected_ip, ip_str);
    (void)snprintf(_provisioning_connected_text, sizeof(_provisioning_connected_text),
                   "Connected! %s", ip_str);
    return _provisioning_connected_text;
  }

  const bool ble = (_provisioning_transport == ProvisioningTransport::BleOnly ||
                    _provisioning_transport == ProvisioningTransport::BleAttached);
  switch (_provisioning_ui_state) {
  case ProvisioningUiState::WaitingForCredentials:
    return ble ? "Waiting for app..." : "Waiting for setup...";
  case ProvisioningUiState::SwitchingTransport:
    // Active transport is the source; the text names the target.
    return ble ? "Switching to Wi-Fi..." : "Switching to BLE...";
  case ProvisioningUiState::Connecting:
    return "Connecting...";
  case ProvisioningUiState::ConnectFailed:
    return "Connect failed - try again";
  case ProvisioningUiState::Connected:
    // Handled above when _provisioning_connected_ip is set.  Falling
    // through here means the state was set without a populated IP — show
    // the generic word and let the orchestrator fix up the IP next frame.
    return "Connected!";
  case ProvisioningUiState::Idle:
    return nullptr;
  }
  return nullptr;
}

void UIManager::_encode_provisioning_qr() {
  // BleOnly -> companion-app URL; WifiOnly -> WIFI: join descriptor.
  // On failure the QR stays zeroed and the renderer no-ops.
  if ((_provisioning_transport == ProvisioningTransport::BleOnly ||
       _provisioning_transport == ProvisioningTransport::BleAttached)) {
    (void)AirgradientProvisioning::encode_go_to_app_qr(&_qr);
    return;
  }
  const char *password = (_config.ap_password != nullptr) ? _config.ap_password : "";
  (void)AirgradientProvisioning::encode_wifi_qr(_ap_ssid_buf, password,
                                                AirgradientProvisioning::WifiAuth::Wpa, &_qr);
}

// ---------------------------------------------------------------------------
// Internal queries
// ---------------------------------------------------------------------------

bool UIManager::snackbar_active() const { return _snackbar_text[0] != '\0'; }

// ---------------------------------------------------------------------------
// Navigation helpers
// ---------------------------------------------------------------------------

void UIManager::go_home() { _screen = Screen::Home; }

void UIManager::navigate_back() {
  // Single source of truth for parent navigation, shared by the on-screen
  // "Back" rows and the double-press gesture.  Mirrors each screen's parent,
  // restoring the parent cursor where the "Back" rows did.
  switch (_screen) {
  case Screen::MainMenu:
    go_home();
    break;
  case Screen::TrackingMenu:
    _screen = Screen::MainMenu;
    _menu_index = MENU_TRACKING;
    break;
  case Screen::TrackingStatus:
    _screen = Screen::TrackingMenu;
    _tracking_menu_index = TRACKING_STATUS;
    break;
  case Screen::Settings:
    _screen = Screen::MainMenu;
    _menu_index = MENU_SETTINGS;
    break;
  case Screen::WifiSettings:
    _screen = Screen::Settings;
    _settings_index = SETTINGS_WIFI;
    break;
  case Screen::Operations:
    _screen = Screen::Settings;
    _settings_index = SETTINGS_OPERATIONS;
    break;
  case Screen::DisplayTouch:
    _screen = Screen::Settings;
    _settings_index = SETTINGS_DISPLAY_TOUCH;
    break;
  case Screen::SettingsChoice:
    _screen = _choice_parent;
    break;
  case Screen::About:
    _screen = Screen::Settings;
    _settings_index = SETTINGS_ABOUT;
    break;
  case Screen::Confirm:
    _screen = _confirm_parent;
    break;
  case Screen::HardwareTest:
    _screen = Screen::Settings;
    _settings_index = SETTINGS_HARDWARE_TEST;
    break;
  case Screen::PeripheralTest:
    // Leave the flow → back to the Hardware Test submenu on the Peripheral row.
    open_hardware_test();
    _hardware_test_index = HW_TEST_PERIPHERAL;
    break;
  case Screen::GpsTest:
    // Leave the live screen → Hardware Test submenu on the GPS row.
    open_hardware_test();
    _hardware_test_index = HW_TEST_GPS;
    break;
  case Screen::AccelTest:
    // Leave the live screen → Hardware Test submenu on the Accel row.
    open_hardware_test();
    _hardware_test_index = HW_TEST_ACCEL;
    break;
  case Screen::TagList:
    _screen = Screen::MainMenu;
    _menu_index = MENU_SETTINGS;
    break;
  case Screen::GettingStarted:
    if (!_getting_started_from_boot) {
      _screen = Screen::Settings;
      _settings_index = SETTINGS_SETUP_GUIDE;
    }
    break;
  default:
    // Home, Provisioning/ProvisioningConfirm (setup session), and
    // non-interactive screens have no back target.
    break;
  }
}

void UIManager::open_main_menu() {
  if (strcmp(_snackbar_text, "Unlocked") == 0) {
    show_snackbar(nullptr);
  }
  _active_metric = Metric::None; // clear selection behind the overlay
  _screen = Screen::MainMenu;
  _menu_index = 0;
}

void UIManager::open_settings() {
  _screen = Screen::Settings;
  _settings_index = FIRST_CONTENT_ROW;
}

void UIManager::open_settings_group(Screen screen) {
  _screen = screen;
  _group_index = FIRST_CONTENT_ROW;
}

void UIManager::open_settings_choice(SettingId setting_id) {
  _editing_setting_id = setting_id;
  _choice_parent = _screen;
  _screen = Screen::SettingsChoice;
  // Pre-select the currently active option.
  _settings_choice_index = (uint8_t)(2 + setting_current_option(setting_id));
  sync_choice_scroll();
}

void UIManager::open_about() {
  _screen = Screen::About;
  _about_index = 1;
}

void UIManager::open_tag_list() {
  _screen = Screen::TagList;
  _tag_list_index = 1;
  _tag_scroll_start = 0;
}

void UIManager::open_confirm(SettingId source_setting) {
  _confirm_source_setting = source_setting;
  _confirm_parent = _screen;
  _screen = Screen::Confirm;
  _confirm_index = 1;
}

void UIManager::open_hardware_test() {
  _screen = Screen::HardwareTest;
  _hardware_test_index = HW_TEST_PERIPHERAL;
}

void UIManager::open_peripheral_test() {
  _screen = Screen::PeripheralTest;
  _peripheral_index = 0; // default cursor on Pass
  // Sensible default until the orchestrator pushes the first step view.
  _peripheral_view = PeripheralTestView{};
  _peripheral_view.kind = PeripheralTestView::Kind::Actuator;
  _peripheral_view.prompt = "Back LED cycling?";
}

void UIManager::set_peripheral_test_view(const PeripheralTestView &view) {
  _peripheral_view = view;
  // Re-arm the Pass/Fail cursor whenever a fresh actuator step appears.
  if (view.kind == PeripheralTestView::Kind::Actuator) {
    _peripheral_index = 0;
  }
}

void UIManager::open_gps_test() { _screen = Screen::GpsTest; }

void UIManager::open_accel_test() { _screen = Screen::AccelTest; }

// ---------------------------------------------------------------------------
// Movement helpers
// ---------------------------------------------------------------------------

void UIManager::move_menu(int delta) {
  _menu_index = (uint8_t)wrap((int)_menu_index + delta, MAIN_MENU_TOTAL);
}

void UIManager::move_settings(int delta) {
  // All Settings rows fit on one page.
  _settings_index = (uint8_t)wrap((int)_settings_index + delta, SETTINGS_TOTAL);
}

void UIManager::move_settings_choice(int delta) {
  // Circular wrapping (including Exit/Back).
  int total = 2 + (int)setting_option_count(_editing_setting_id);
  _settings_choice_index = (uint8_t)wrap((int)_settings_choice_index + delta, total);
  sync_choice_scroll();
}

void UIManager::move_tag_list(int delta) {
  // Circular navigation, page-based scroll.
  _tag_list_index = (uint8_t)wrap((int)_tag_list_index + delta, TAG_LIST_TOTAL);
  _tag_scroll_start = page_scroll(_tag_list_index);
}

void UIManager::move_about(int delta) {
  // Circular between Exit (0) and Back (1).
  _about_index = (uint8_t)wrap((int)_about_index + delta, ABOUT_SELECTABLE_ROWS);
}

void UIManager::move_confirm(int delta) {
  // Circular across all 5 rows (index 2 is non-selectable but navigable).
  _confirm_index = (uint8_t)wrap((int)_confirm_index + delta, CONFIRM_TOTAL);
}

void UIManager::move_hardware_test(int delta) {
  // Circular navigation across all submenu rows.
  _hardware_test_index =
      (uint8_t)wrap((int)_hardware_test_index + delta, hardware_test_row_count());
}

uint8_t UIManager::hardware_test_row_count() const {
  if (_config.capabilities.supports(BoardFeature::BatteryCalibration)) {
    return HW_TEST_TOTAL;
  }
  return HW_TEST_TOTAL - 1;
}

void UIManager::browse_metric(int delta) {
  // No display_off guard here — browse_metric is only reachable from
  // dispatch_home() → handle_input(), which the orchestrator only calls
  // when unlocked.  When unlocked the dashboard is always visible
  // (display_off is suppressed by the orchestrator), so browsing is valid.
  //
  const bool show_temp_hum = display_temp_hum_for_interval(setting_measure_interval_seconds());
  int index = static_cast<int>(_active_metric);
  do {
    index = wrap(index + delta, CHART_OPTION_COUNT);
    _active_metric = static_cast<Metric>(index);
  } while (!show_temp_hum &&
           (_active_metric == Metric::Temp || _active_metric == Metric::Humidity));
}

// ---------------------------------------------------------------------------
// Settings choice helpers
// ---------------------------------------------------------------------------

const UIManager::SettingId *UIManager::group_items(Screen screen, uint8_t &count) const {
  static constexpr SettingId WIFI[] = {SettingId::Wifi, SettingId::LocalServer};
  static constexpr SettingId OPERATIONS[] = {SettingId::IdleInterval,   SettingId::TrackingInterval,
                                             SettingId::GpsMode,        SettingId::AutoLock,
                                             SettingId::Co2Calibration, SettingId::Buzzer,
                                             SettingId::LogMeasurements};
  static constexpr SettingId DISPLAY_TOUCH[] = {
      SettingId::PinnedChart,      SettingId::Units,
      SettingId::AltitudeUnit,     SettingId::PmDisplay,
      SettingId::BackLedIndicator, SettingId::BackLedBrightness,
      SettingId::TouchLed};
  static_assert(sizeof(OPERATIONS) / sizeof(OPERATIONS[0]) + 2 <= MAX_LIST_ROWS);
  static_assert(sizeof(DISPLAY_TOUCH) / sizeof(DISPLAY_TOUCH[0]) + 2 <= MAX_LIST_ROWS);

  if (screen == Screen::WifiSettings) {
    count = sizeof(WIFI) / sizeof(WIFI[0]);
    return WIFI;
  }
  if (screen == Screen::Operations) {
    count = sizeof(OPERATIONS) / sizeof(OPERATIONS[0]);
    return OPERATIONS;
  }
  if (screen == Screen::DisplayTouch) {
    count = sizeof(DISPLAY_TOUCH) / sizeof(DISPLAY_TOUCH[0]);
    if (!_config.capabilities.supports(BoardFeature::TouchLed)) {
      --count; // Touch LED is the final item.
    }
    return DISPLAY_TOUCH;
  }
  count = 0;
  return nullptr;
}

int UIManager::setting_measure_interval_seconds() const {
  return tracking_session_active(_tracking_state) ? _setting_tracking_interval_seconds
                                                  : _setting_idle_interval_seconds;
}

uint8_t UIManager::setting_option_count(SettingId setting_id) const {
  switch (setting_id) {
  case SettingId::TrackingDuration:
    return TRACKING_DURATION_COUNT;
  case SettingId::Units:
    return UNITS_COUNT;
  case SettingId::AltitudeUnit:
    return ALTITUDE_UNIT_COUNT;
  case SettingId::PmDisplay:
    return PM_DISPLAY_COUNT;
  case SettingId::PinnedChart:
    return CHART_OPTION_COUNT;
  case SettingId::TrackingInterval:
  case SettingId::IdleInterval: {
    uint8_t option_count = MEASURE_INTERVAL_COUNT -
                           measure_interval_option_start(setting_id == SettingId::IdleInterval);
    if (is_custom_measure_interval(editing_measure_interval_seconds(setting_id)))
      ++option_count;
    return option_count;
  }
  case SettingId::GpsMode:
    return GPS_MODE_COUNT;
  case SettingId::LogMeasurements:
  case SettingId::Wifi:
    return 2;
  case SettingId::AutoLock:
    return AUTO_LOCK_COUNT;
  case SettingId::BackLedBrightness:
    return LED_BRIGHTNESS_COUNT;
  case SettingId::BackLedIndicator:
    return LED_INDICATOR_COUNT;
  case SettingId::TouchLed:
    return TOUCH_LED_COUNT;
  case SettingId::Buzzer:
    return BUZZER_COUNT;
  case SettingId::LocalServer:
    return LOCAL_SERVER_COUNT;
  case SettingId::PlayMelody:
    return MELODY_COUNT;
  default:
    return 0;
  }
}

uint8_t UIManager::setting_current_option(SettingId setting_id) const {
  switch (setting_id) {
  case SettingId::Units:
    return _setting_units;
  case SettingId::AltitudeUnit:
    return _setting_altitude_unit;
  case SettingId::PmDisplay:
    return _setting_pm_display;
  case SettingId::PinnedChart:
    return static_cast<uint8_t>(_setting_pinned_chart);
  case SettingId::TrackingInterval:
  case SettingId::IdleInterval:
    if (is_custom_measure_interval(editing_measure_interval_seconds(setting_id)))
      return 0;
    return (uint8_t)(measure_interval_option_index(editing_measure_interval_seconds(setting_id)) -
                     measure_interval_option_start(setting_id == SettingId::IdleInterval));
  case SettingId::GpsMode:
    return _setting_gps_mode;
  case SettingId::LogMeasurements:
    return _setting_log_measurements;
  case SettingId::Wifi:
    return _setting_wifi;
  case SettingId::AutoLock:
    return _setting_auto_lock;
  case SettingId::BackLedBrightness:
    return _setting_back_led_brightness;
  case SettingId::BackLedIndicator:
    return _setting_back_led_indicator;
  case SettingId::TouchLed:
    return _setting_touch_led;
  case SettingId::Buzzer:
    return _setting_buzzer_volume;
  case SettingId::LocalServer:
    return _setting_local_server;
  case SettingId::PlayMelody:
    return _setting_melody;
  default:
    return 0;
  }
}

void UIManager::apply_setting_choice(uint8_t option_index) {
  // The UI Manager updates its internal state and returns
  // UIAction::SettingsChanged. The orchestrator is responsible for
  // reading back the new values and persisting to NVS.

  switch (_editing_setting_id) {
  case SettingId::Units:
    _setting_units = option_index;
    break;
  case SettingId::AltitudeUnit:
    _setting_altitude_unit = option_index;
    break;
  case SettingId::PmDisplay:
    _setting_pm_display = option_index;
    break;
  case SettingId::PinnedChart:
    if (option_index < CHART_OPTION_COUNT)
      _setting_pinned_chart = static_cast<Metric>(option_index);
    break;
  case SettingId::TrackingInterval:
  case SettingId::IdleInterval:
    if (is_custom_measure_interval(editing_measure_interval_seconds(_editing_setting_id))) {
      if (option_index == 0)
        break;
      --option_index;
    }
    option_index += measure_interval_option_start(_editing_setting_id == SettingId::IdleInterval);
    if (option_index < MEASURE_INTERVAL_COUNT) {
      if (_editing_setting_id == SettingId::IdleInterval)
        _setting_idle_interval_seconds = MEASURE_INTERVAL_OPTIONS[option_index].seconds;
      else
        _setting_tracking_interval_seconds = MEASURE_INTERVAL_OPTIONS[option_index].seconds;
    }
    break;
  case SettingId::GpsMode:
    _setting_gps_mode = option_index;
    break;
  case SettingId::LogMeasurements:
    _setting_log_measurements = option_index != 0;
    break;
  case SettingId::Wifi:
    _setting_wifi = option_index != 0;
    break;
  case SettingId::AutoLock:
    _setting_auto_lock = option_index;
    break;
  case SettingId::BackLedBrightness:
    _setting_back_led_brightness = option_index;
    break;
  case SettingId::BackLedIndicator:
    _setting_back_led_indicator = option_index;
    break;
  case SettingId::TouchLed:
    _setting_touch_led = option_index;
    break;
  case SettingId::Buzzer:
    _setting_buzzer_volume = option_index;
    break;
  case SettingId::LocalServer:
    if (option_index < LOCAL_SERVER_COUNT)
      _setting_local_server = option_index;
    break;
  case SettingId::PlayMelody:
    _setting_melody = option_index;
    break;
  default:
    break;
  }

  // The owning menu retains its cursor while the choice is open.
  navigate_back();
  _settings_choice_index = 1;
  _settings_choice_scroll_start = 0;
  _editing_setting_id = SettingId::None;
}

void UIManager::sync_choice_scroll() {
  uint8_t option_count = setting_option_count(_editing_setting_id);

  // No scrolling needed for header rows or short lists.
  if (_settings_choice_index <= 1 || option_count <= PAGE_SIZE) {
    _settings_choice_scroll_start = 0;
    return;
  }

  // Sliding-window scroll: keep the selected option visible.
  uint8_t option_idx = (uint8_t)(_settings_choice_index - 2);
  if (option_idx < _settings_choice_scroll_start) {
    _settings_choice_scroll_start = option_idx;
  } else if (option_idx >= (uint8_t)(_settings_choice_scroll_start + PAGE_SIZE)) {
    _settings_choice_scroll_start = (uint8_t)(option_idx - (PAGE_SIZE - 1));
  }

  uint8_t max_scroll = (option_count > PAGE_SIZE) ? (uint8_t)(option_count - PAGE_SIZE) : 0;
  if (_settings_choice_scroll_start > max_scroll) {
    _settings_choice_scroll_start = max_scroll;
  }
}

// ---------------------------------------------------------------------------
// Input dispatch — per screen
// ---------------------------------------------------------------------------

UIActionResult UIManager::dispatch_home(InputSource source, InputType type) {
  (void)type;
  switch (source) {
  case InputSource::TouchUp:
    browse_metric(-1);
    break;
  case InputSource::TouchDown:
    browse_metric(1);
    break;
  case InputSource::TouchEnter:
    open_main_menu();
    break;
  default:
    break;
  }
  return {};
}

UIActionResult UIManager::dispatch_menu(InputSource source, InputType type) {
  (void)type;
  UIActionResult result{};

  switch (source) {
  case InputSource::TouchUp:
    move_menu(-1);
    break;
  case InputSource::TouchDown:
    move_menu(1);
    break;
  case InputSource::TouchEnter:
    switch (_menu_index) {
    case 0: // Exit Menu
      go_home();
      break;
    case MENU_TRACKING:
      if (tracking_session_active(_tracking_state)) {
        _screen = Screen::TrackingMenu;
        _tracking_menu_index = TRACKING_STATUS;
      } else {
        open_settings_choice(SettingId::TrackingDuration);
      }
      break;
    case MENU_SETTINGS:
      open_settings();
      break;
    default:
      break;
    }
    break;
  default:
    break;
  }
  return result;
}

UIActionResult UIManager::dispatch_settings(InputSource source, InputType type) {
  (void)type;
  switch (source) {
  case InputSource::TouchUp:
    move_settings(-1);
    break;
  case InputSource::TouchDown:
    move_settings(1);
    break;
  case InputSource::TouchEnter:
    switch (_settings_index) {
    case 0:
      go_home();
      break;
    case 1:
      navigate_back();
      break;
    case SETTINGS_OPERATIONS:
      open_settings_group(Screen::Operations);
      break;
    case SETTINGS_WIFI:
      open_settings_group(Screen::WifiSettings);
      break;
    case SETTINGS_DISPLAY_TOUCH:
      open_settings_group(Screen::DisplayTouch);
      break;
    case SETTINGS_SETUP_GUIDE:
      show_getting_started(/*from_boot=*/false);
      break;
    case SETTINGS_ABOUT:
      open_about();
      break;
    case SETTINGS_HARDWARE_TEST:
      open_hardware_test();
      break;
    case SETTINGS_CLEAR_DATA:
      open_confirm(SettingId::ClearData);
      break;
    default:
      break;
    }
    break;
  default:
    break;
  }
  return {};
}

UIActionResult UIManager::dispatch_settings_group(InputSource source, InputType type) {
  (void)type;
  uint8_t count = 0;
  const SettingId *items = group_items(_screen, count);
  if (items == nullptr)
    return {};

  switch (source) {
  case InputSource::TouchUp:
    _group_index = (uint8_t)wrap((int)_group_index - 1, count + 2);
    break;
  case InputSource::TouchDown:
    _group_index = (uint8_t)wrap((int)_group_index + 1, count + 2);
    break;
  case InputSource::TouchEnter:
    if (_group_index == 0) {
      go_home();
    } else if (_group_index == 1) {
      navigate_back();
    } else if (_group_index < count + 2) {
      const SettingId setting = items[_group_index - 2];
      if (setting == SettingId::Co2Calibration)
        open_confirm(setting);
      else
        open_settings_choice(setting);
    }
    break;
  default:
    break;
  }
  return {};
}

UIActionResult UIManager::dispatch_settings_choice(InputSource source, InputType type) {
  (void)type;
  UIActionResult result{};

  switch (source) {
  case InputSource::TouchUp:
    move_settings_choice(-1);
    break;
  case InputSource::TouchDown:
    move_settings_choice(1);
    break;
  case InputSource::TouchEnter:
    if (_settings_choice_index == 0) {
      // Exit → Home
      go_home();
    } else if (_settings_choice_index == 1) {
      // Back → owning menu
      navigate_back();
    } else {
      // Apply chosen option
      uint8_t option_index = (uint8_t)(_settings_choice_index - 2);

      if (_editing_setting_id == SettingId::TrackingDuration) {
        result.duration_minutes = TRACKING_DURATION_MINUTES[option_index];
        if (_choice_parent == Screen::MainMenu) {
          result.action = UIAction::StartTracking;
          go_home();
        } else {
          result.action = UIAction::SetTrackingDuration;
          navigate_back();
        }
      } else if (_editing_setting_id == SettingId::PlayMelody) {
        // Play Melody is a transient action, not a persistent setting.
        // option_index 0 = Chime, 1 = Tetris -> MelodySelect 1, 2
        apply_setting_choice(option_index);
        result.action = UIAction::PlayMelody;
        result.melody = static_cast<MelodySelect>(option_index + 1);
      } else {
        apply_setting_choice(option_index);
        result.action = UIAction::SettingsChanged;
      }
    }
    break;
  default:
    break;
  }
  return result;
}

UIActionResult UIManager::dispatch_about(InputSource source, InputType type) {
  (void)type;

  switch (source) {
  case InputSource::TouchUp:
    move_about(-1);
    break;
  case InputSource::TouchDown:
    move_about(1);
    break;
  case InputSource::TouchEnter:
    if (_about_index == 0) {
      // Exit → Home
      go_home();
    } else if (_about_index == 1) {
      // Back → Settings (cursor on "About Device")
      navigate_back();
    }
    break;
  default:
    break;
  }
  return {};
}

UIActionResult UIManager::dispatch_confirm(InputSource source, InputType type) {
  (void)type;
  UIActionResult result{};

  switch (source) {
  case InputSource::TouchUp:
    move_confirm(-1);
    break;
  case InputSource::TouchDown:
    move_confirm(1);
    break;
  case InputSource::TouchEnter:
    switch (_confirm_index) {
    case 0: // Exit → Home
      go_home();
      break;
    case 1: // Back → owning menu (cursor on source action)
      navigate_back();
      break;
    case 3: // No → owning menu (cursor on source action)
      navigate_back();
      break;
    case 4: // Yes → perform action, go home
      go_home();
      if (_confirm_source_setting == SettingId::ClearData) {
        result.action = UIAction::ClearData;
      } else if (_confirm_source_setting == SettingId::Co2Calibration) {
        result.action = UIAction::CalibrateCo2;
      } else if (_confirm_source_setting == SettingId::FgLearning) {
        // Orchestrator writes factory state and reboots into FG learning.
        result.action = UIAction::ArmFgLearning;
      }
      break;
    case 2: // Question label — non-selectable, do nothing
    default:
      break;
    }
    break;
  default:
    break;
  }
  return result;
}

UIActionResult UIManager::dispatch_tag_list(InputSource source, InputType type) {
  (void)type;
  UIActionResult result{};

  switch (source) {
  case InputSource::TouchUp:
    move_tag_list(-1);
    break;
  case InputSource::TouchDown:
    move_tag_list(1);
    break;
  case InputSource::TouchEnter:
    if (_tag_list_index == 0) {
      // Exit → Home
      go_home();
    } else if (_tag_list_index == 1) {
      // Back → MainMenu
      navigate_back();
    } else {
      // Select tag
      uint8_t tag_idx = (uint8_t)(_tag_list_index - 2);
      if (tag_idx < TAG_COUNT) {
        go_home();
        result.action = UIAction::SaveTag;
        result.tag_index = tag_idx;
        result.tag_label = TAG_LABELS[tag_idx];
      }
    }
    break;
  default:
    break;
  }
  return result;
}

UIActionResult UIManager::dispatch_provisioning(InputSource source, InputType type) {
  (void)type;
  UIActionResult result{};

  switch (source) {
  case InputSource::TouchUp:
  case InputSource::TouchDown:
    move_provisioning(1); // 2 rows — direction is irrelevant
    break;
  case InputSource::TouchEnter:
    // Row 0 = switch transport, row 1 = cancel setup.  Open the
    // confirmation overlay; the orchestrator routes Yes via the new
    // UIAction values returned from dispatch_provisioning_confirm.
    open_provisioning_confirm(_provisioning_row_index);
    break;
  default:
    break;
  }
  return result;
}

UIActionResult UIManager::dispatch_provisioning_confirm(InputSource source, InputType type) {
  (void)type;
  UIActionResult result{};

  switch (source) {
  case InputSource::TouchUp:
  case InputSource::TouchDown:
    move_provisioning_confirm(1); // 2-button toggle
    break;
  case InputSource::TouchEnter:
    if (_provisioning_confirm_index == 0) {
      // No → back to Provisioning page, no action.
      _screen = Screen::Provisioning;
    } else {
      // Yes → emit the kind-specific action.  The orchestrator routes
      // ConfirmSwitchProvisioningTransport (kind=0) back into the page
      // and routes ConfirmCancelProvisioning (kind=1) to change_mode.
      if (_provisioning_confirm_kind == 0) {
        result.action = UIAction::ConfirmSwitchProvisioningTransport;
        _screen = Screen::Provisioning;
      } else {
        result.action = UIAction::ConfirmCancelProvisioning;
        // Stay on the confirm screen visually — the orchestrator will
        // tear the session down and the leave-render will repaint Home /
        // Portable on its own.
      }
    }
    break;
  default:
    break;
  }
  return result;
}

UIActionResult UIManager::dispatch_getting_started(InputSource source, InputType type) {
  UIActionResult result{};

  // Single action row — only TouchEnter acts.
  if (source == InputSource::TouchEnter) {
    if (_getting_started_from_boot) {
      // Orchestrator marks the flag and leaves to Home; keep _screen here.
      if (type == InputType::LongPress) {
        result.action = UIAction::AckOnboarding;
      }
    } else if (type == InputType::ShortPress) {
      // Back → Settings, cursor on Setup Guide (flag unchanged).
      navigate_back();
    }
  }
  return result;
}

UIActionResult UIManager::dispatch_hardware_test(InputSource source, InputType type) {
  (void)type;
  UIActionResult result{};

  switch (source) {
  case InputSource::TouchUp:
    move_hardware_test(-1);
    break;
  case InputSource::TouchDown:
    move_hardware_test(1);
    break;
  case InputSource::TouchEnter:
    if (_hardware_test_index == 0) {
      // Exit → Home
      go_home();
    } else if (_hardware_test_index == 1) {
      // Back → Settings (cursor on "Hardware Test")
      navigate_back();
    } else if (_hardware_test_index == HW_TEST_PERIPHERAL) {
      // Peripheral Test → start the guided flow (orchestrator drives hardware).
      open_peripheral_test();
      result.action = UIAction::RunPeripheralTest;
    } else if (_hardware_test_index == HW_TEST_GPS) {
      // GPS Test → open the live screen (orchestrator starts receiver + TTFF).
      open_gps_test();
      result.action = UIAction::OpenGpsTest;
    } else if (_hardware_test_index == HW_TEST_ACCEL) {
      // Accel Test → open the live screen (orchestrator polls + classifies).
      open_accel_test();
      result.action = UIAction::OpenAccelTest;
    } else if (_config.capabilities.supports(BoardFeature::BatteryCalibration) &&
               _hardware_test_index == HW_TEST_FG_LEARNING) {
      // FG Learning → strong confirm dialog (Back/No return here).
      open_confirm(SettingId::FgLearning);
    } else if (_hardware_test_index == hardware_test_row_count() - 1) {
      open_settings_choice(SettingId::PlayMelody);
    }
    break;
  default:
    break;
  }
  return result;
}

UIActionResult UIManager::dispatch_peripheral_test(InputSource source, InputType type) {
  (void)type;
  UIActionResult result{};

  switch (_peripheral_view.kind) {
  case PeripheralTestView::Kind::Actuator:
    switch (source) {
    case InputSource::TouchUp:
    case InputSource::TouchDown:
      _peripheral_index = (uint8_t)(_peripheral_index == 0 ? 1 : 0); // toggle Pass/Fail
      break;
    case InputSource::TouchEnter:
      result.action =
          (_peripheral_index == 0) ? UIAction::PeripheralStepPass : UIAction::PeripheralStepFail;
      break;
    default:
      break;
    }
    break;
  case PeripheralTestView::Kind::Testing:
    // Automatic phase — ignore input.
    break;
  case PeripheralTestView::Kind::Summary:
    if (source == InputSource::TouchEnter) {
      navigate_back(); // back to Hardware Test submenu
      result.action = UIAction::PeripheralTestExit;
    }
    break;
  }
  return result;
}

UIActionResult UIManager::dispatch_gps_test(InputSource source, InputType type) {
  (void)type;
  // Live screen: nothing to browse, so any touch exits. The orchestrator
  // detects the screen leaving GpsTest and restores GPS state (no exit action).
  if (source == InputSource::TouchUp || source == InputSource::TouchDown ||
      source == InputSource::TouchEnter) {
    navigate_back(); // back to Hardware Test submenu on the GPS row
  }
  return {};
}

UIActionResult UIManager::dispatch_accel_test(InputSource source, InputType type) {
  (void)type;
  // Live screen: nothing to browse, so any touch exits. The orchestrator
  // detects the screen leaving AccelTest and restores hardware (no exit action).
  if (source == InputSource::TouchUp || source == InputSource::TouchDown ||
      source == InputSource::TouchEnter) {
    navigate_back(); // back to Hardware Test submenu on the Accel row
  }
  return {};
}

void UIManager::move_provisioning(int delta) {
  // Two rows: 0 = switch transport, 1 = cancel setup.
  _provisioning_row_index =
      static_cast<uint8_t>(wrap(static_cast<int>(_provisioning_row_index) + delta, 2));
}

void UIManager::move_provisioning_confirm(int delta) {
  // Two buttons: 0 = No (default), 1 = Yes.
  _provisioning_confirm_index =
      static_cast<uint8_t>(wrap(static_cast<int>(_provisioning_confirm_index) + delta, 2));
}

// ---------------------------------------------------------------------------
// Row population
// ---------------------------------------------------------------------------

void UIManager::sync_tracking_state(TrackingState state) {
  _tracking_state = state;
  if (!display_temp_hum_for_interval(setting_measure_interval_seconds()) &&
      (_active_metric == Metric::Temp || _active_metric == Metric::Humidity)) {
    _active_metric = Metric::None;
  }
  if (state == TrackingState::Idle &&
      (_screen == Screen::TrackingMenu || _screen == Screen::TrackingStatus ||
       (_screen == Screen::SettingsChoice && _editing_setting_id == SettingId::TrackingDuration &&
        _choice_parent == Screen::TrackingMenu))) {
    // A finished session has no Tracking parent menu to return to.
    _screen = Screen::MainMenu;
    _menu_index = MENU_TRACKING;
  }
}

UIActionResult UIManager::dispatch_tracking_menu(InputSource source, InputType /*type*/) {
  UIActionResult result{};
  if (source == InputSource::TouchUp || source == InputSource::TouchDown) {
    const int delta = source == InputSource::TouchUp ? -1 : 1;
    _tracking_menu_index =
        static_cast<uint8_t>(wrap(_tracking_menu_index + delta, TRACKING_MENU_TOTAL));
  } else if (source == InputSource::TouchEnter) {
    switch (_tracking_menu_index) {
    case 0:
      go_home();
      break;
    case TRACKING_BACK:
      navigate_back();
      break;
    case TRACKING_STATUS:
      open_tracking_status();
      break;
    case TRACKING_PAUSE_RESUME:
      result.action = _tracking_state == TrackingState::Paused ? UIAction::ResumeTracking
                                                               : UIAction::PauseTracking;
      go_home();
      break;
    case TRACKING_DURATION:
      open_settings_choice(SettingId::TrackingDuration);
      break;
    case TRACKING_STOP:
      result.action = UIAction::StopTracking;
      go_home();
      break;
    }
  }
  return result;
}

UIActionResult UIManager::dispatch_tracking_status(InputSource source, InputType /*type*/) {
  if (source == InputSource::TouchUp || source == InputSource::TouchDown) {
    const int delta = source == InputSource::TouchUp ? -1 : 1;
    _tracking_status_index =
        static_cast<uint8_t>(wrap(_tracking_status_index + delta, TRACKING_STATUS_SELECTABLE_ROWS));
  } else if (source == InputSource::TouchEnter) {
    if (_tracking_status_index == 0) {
      go_home();
    } else if (_tracking_status_index == TRACKING_BACK) {
      navigate_back();
    } else if (_tracking_status_index == TRACKING_STATUS_SWITCH) {
      _tracking_status_view = _tracking_status_view == TrackingStatusView::Session
                                  ? TrackingStatusView::Gps
                                  : TrackingStatusView::Session;
    }
  }
  return {};
}

void UIManager::populate_tracking_rows(DisplayValues &v, uint32_t remaining_minutes) const {
  v.list.row_count = TRACKING_MENU_TOTAL;
  copy_row(v, 0, "Exit", false);
  copy_row(v, TRACKING_BACK, "Back", false);
  copy_row(v, TRACKING_STATUS, "Status", false);
  copy_row(v, TRACKING_PAUSE_RESUME,
           _tracking_state == TrackingState::Paused ? "Resume Tracking" : "Pause Tracking", false);
  copy_row(v, TRACKING_STOP, "Stop Tracking", false);
  char label[24];
  if (remaining_minutes == TRACKING_TIME_INVALID_S) {
    snprintf(label, sizeof(label), "Stop after: Off");
  } else {
    snprintf(label, sizeof(label), "Stop in: %lum", static_cast<unsigned long>(remaining_minutes));
  }
  copy_row(v, TRACKING_DURATION, label, false);
  v.list.selected_row = _tracking_menu_index;
  v.list.show_separator_after_back = true;
}

void UIManager::populate_tracking_status_rows(DisplayValues &v,
                                              const TrackingStatusSnapshot &status,
                                              TrackingState tracking_state, bool gps_enabled,
                                              const GpsData *gps_data) const {
  static_assert(TRACKING_STATUS_TOTAL <= MAX_LIST_ROWS);
  v.list.row_count = TRACKING_STATUS_TOTAL;
  v.list.selected_row = _tracking_status_index;
  v.list.show_separator_after_back = true;
  copy_row(v, 0, "Exit", false);
  copy_row(v, TRACKING_BACK, "Back", false);
  const GpsData *gps = gps_enabled ? gps_data : nullptr;
  const bool recognized_fix = gps != nullptr && (gps->fix.fix_type == GpsFixType::Fix2D ||
                                                 gps->fix.fix_type == GpsFixType::Fix3D);
  char text[TRACKING_STATUS_LABEL_CAPACITY];
  if (_tracking_status_view == TrackingStatusView::Session) {
    copy_row(v, TRACKING_STATUS_SWITCH, "GPS details > (1/2)", false);
    const char *state = "--";
    if (tracking_state == TrackingState::Recording)
      state = "Recording";
    else if (tracking_state == TrackingState::Paused)
      state = "Paused";
    (void)snprintf(text, sizeof(text), "State: %s", state);
    copy_row(v, 3, text, true);
    copy_row(v, 4, "UTC: --", true);
    if (recognized_fix && is_gps_timestamp_valid(gps->timestamp) &&
        is_gps_time_of_day_valid(gps->timestamp)) {
      (void)snprintf(text, sizeof(text), "UTC: %02d:%02d:%02d", gps->timestamp.hour,
                     gps->timestamp.minute, gps->timestamp.second);
      copy_row(v, 4, text, true);
    }
    copy_tracking_duration(v, 5, "Active", status.recording_s);
    copy_tracking_duration(v, 6, "Elapsed", status.elapsed_s);
    copy_row(v, 7, "Points: --", true);
    if (status.point_count_known) {
      (void)snprintf(text, sizeof(text), "Points: %lu",
                     static_cast<unsigned long>(status.point_count));
      copy_row(v, 7, text, true);
    }
    if (status.point_count_known && status.point_count == 0) {
      copy_row(v, 8, "Last: No points yet", true);
    } else {
      copy_tracking_duration(v, 8, "Last", status.last_record_age_s);
    }
    return;
  }

  copy_row(v, TRACKING_STATUS_SWITCH, "Session > (2/2)", false);
  copy_row(v, 3, gps_enabled ? "GPS: On" : "GPS: Off", true);
  const char *fix = "--";
  if (gps != nullptr) {
    switch (gps->fix.fix_type) {
    case GpsFixType::NoFix:
      fix = "NoFix";
      break;
    case GpsFixType::Fix2D:
      fix = "2D";
      break;
    case GpsFixType::Fix3D:
      fix = "3D";
      break;
    }
  }
  (void)snprintf(text, sizeof(text), "Fix: %s", fix);
  copy_row(v, 4, text, true);
  copy_row(v, 5, "Sats: --", true);
  if (gps != nullptr && is_satellite_count_valid(gps->fix.satellite_count)) {
    (void)snprintf(text, sizeof(text), "Sats: %d", gps->fix.satellite_count);
    copy_row(v, 5, text, true);
  }
  copy_row(v, 6, "HDOP: --", true);
  if (gps != nullptr && is_hdop_valid(gps->fix.hdop)) {
    // Scientific notation bounds even FLT_MAX to eight value characters.
    const char *format = gps->fix.hdop >= HDOP_SCIENTIFIC_THRESHOLD ? "HDOP: %.1e" : "HDOP: %.1f";
    (void)snprintf(text, sizeof(text), format, static_cast<double>(gps->fix.hdop));
    copy_row(v, 6, text, true);
  }
  copy_row(v, 7, "Lat: --", true);
  if (recognized_fix && is_latitude_valid(gps->position.latitude)) {
    (void)snprintf(text, sizeof(text), "Lat: %.5f", gps->position.latitude);
    copy_row(v, 7, text, true);
  }
  copy_row(v, 8, "Lon: --", true);
  if (recognized_fix && is_longitude_valid(gps->position.longitude)) {
    (void)snprintf(text, sizeof(text), "Lon: %.5f", gps->position.longitude);
    copy_row(v, 8, text, true);
  }
}

void UIManager::populate_menu_rows(DisplayValues &v) const {
  copy_row(v, 0, "Exit Menu", false);
  copy_row(v, MENU_TRACKING,
           tracking_session_active(_tracking_state) ? "Tracking" : "Start Tracking", false);
  copy_row(v, MENU_SETTINGS, "Settings", false);
  v.list.row_count = MAIN_MENU_TOTAL;
  v.list.selected_row = _menu_index;
}

void UIManager::populate_settings_rows(DisplayValues &v) const {
  copy_row(v, 0, "Exit", false);
  copy_row(v, 1, "Back", false);
  copy_row(v, SETTINGS_OPERATIONS, "Operations", false);
  copy_row(v, SETTINGS_WIFI, "Wi-Fi", false);
  copy_row(v, SETTINGS_DISPLAY_TOUCH, "Display & Touch", false);
  copy_row(v, SETTINGS_SETUP_GUIDE, "Setup Guide", false);
  copy_row(v, SETTINGS_ABOUT, "About Device", false);
  copy_row(v, SETTINGS_HARDWARE_TEST, "Hardware Test", false);
  copy_row(v, SETTINGS_CLEAR_DATA, "Clear Data", false);
  v.list.row_count = SETTINGS_TOTAL;
  v.list.selected_row = _settings_index;
  v.list.show_separator_after_back = true;
}

void UIManager::populate_settings_group_rows(DisplayValues &v) const {
  copy_row(v, 0, "Exit", false);
  copy_row(v, 1, "Back", false);
  v.list.show_separator_after_back = true;

  uint8_t count = 0;
  const SettingId *items = group_items(_screen, count);
  for (uint8_t i = 0; i < count; ++i) {
    char label[48] = {};
    switch (items[i]) {
    case SettingId::Units:
      (void)snprintf(label, sizeof(label), "Temperature Unit: %s", UNITS_OPTIONS[_setting_units]);
      break;
    case SettingId::AltitudeUnit:
      (void)snprintf(label, sizeof(label), "Altitude Unit: %s",
                     ALTITUDE_UNIT_OPTIONS[_setting_altitude_unit]);
      break;
    case SettingId::PmDisplay:
      (void)snprintf(label, sizeof(label), "PM Display: %s",
                     PM_DISPLAY_OPTIONS[_setting_pm_display]);
      break;
    case SettingId::PinnedChart:
      (void)snprintf(label, sizeof(label), "Pinned Chart");
      break;
    case SettingId::TrackingInterval:
    case SettingId::IdleInterval: {
      const int seconds = editing_measure_interval_seconds(items[i]);
      const char *name = items[i] == SettingId::TrackingInterval ? "Tracking int." : "Idle int.";
      const int option_index = measure_interval_option_index(seconds);
      if (option_index >= 0) {
        (void)snprintf(label, sizeof(label), "%s %s", name,
                       MEASURE_INTERVAL_OPTIONS[option_index].label);
      } else {
        (void)snprintf(label, sizeof(label), "%s %ds", name, seconds);
      }
    } break;
    case SettingId::Co2Calibration:
      (void)snprintf(label, sizeof(label), "CO2 Calibration");
      break;
    case SettingId::LogMeasurements:
      (void)snprintf(label, sizeof(label), "Log Measurement %s",
                     _setting_log_measurements ? "On" : "Off");
      break;
    case SettingId::GpsMode: {
      // Keep the longest summary within the 19-character list-row width.
      static const char *const GPS_SUMMARIES[] = {"Always Off", "When tracking", "Always On"};
      (void)snprintf(label, sizeof(label), "GPS: %s", GPS_SUMMARIES[_setting_gps_mode]);
    } break;
    case SettingId::AutoLock: {
      static const char *const LOCK_SUMMARIES[] = {"Off", "10s", "30s", "60s"};
      (void)snprintf(label, sizeof(label), "Auto Lock: %s", LOCK_SUMMARIES[_setting_auto_lock]);
    } break;
    case SettingId::BackLedBrightness:
      (void)snprintf(label, sizeof(label), "LED Brightness");
      break;
    case SettingId::BackLedIndicator:
      (void)snprintf(label, sizeof(label), "LED Indicator: %s",
                     LED_INDICATOR_OPTIONS[_setting_back_led_indicator]);
      break;
    case SettingId::TouchLed:
      (void)snprintf(label, sizeof(label), "Touch LED: %s", TOUCH_LED_OPTIONS[_setting_touch_led]);
      break;
    case SettingId::Buzzer:
      (void)snprintf(label, sizeof(label), "Buzzer: %s", BUZZER_OPTIONS[_setting_buzzer_volume]);
      break;
    case SettingId::Wifi:
      (void)snprintf(label, sizeof(label), "Wi-Fi: %s", _setting_wifi ? "On" : "Off");
      break;
    case SettingId::LocalServer:
      (void)snprintf(label, sizeof(label), "Home Assistant: %s",
                     _setting_local_server ? "On" : "Off");
      break;
    default:
      break;
    }
    copy_row(v, (uint8_t)(2 + i), label, false);
  }
  v.list.row_count = (uint8_t)(2 + count);
  v.list.selected_row = _group_index;
}

void UIManager::populate_settings_choice_rows(DisplayValues &v) const {
  copy_row(v, 0, "Exit", false);
  copy_row(v, 1, "Back", false);
  v.list.show_separator_after_back = true;

  if (_editing_setting_id == SettingId::IdleInterval ||
      _editing_setting_id == SettingId::TrackingInterval) {
    populate_measure_interval_choice_rows(v);
    return;
  }

  const uint8_t option_count = setting_option_count(_editing_setting_id);
  const char *const *options = nullptr;

  switch (_editing_setting_id) {
  case SettingId::TrackingDuration:
    options = TRACKING_DURATION_OPTIONS;
    break;
  case SettingId::Units:
    options = UNITS_OPTIONS;
    break;
  case SettingId::AltitudeUnit:
    options = ALTITUDE_UNIT_OPTIONS;
    break;
  case SettingId::PmDisplay:
    options = PM_DISPLAY_OPTIONS;
    break;
  case SettingId::PinnedChart:
    options = CHART_OPTIONS;
    break;
  case SettingId::GpsMode:
    options = GPS_MODE_OPTIONS;
    break;
  case SettingId::LogMeasurements:
  case SettingId::Wifi:
    options = LOCAL_SERVER_OPTIONS;
    break;
  case SettingId::AutoLock:
    options = AUTO_LOCK_OPTIONS;
    break;
  case SettingId::BackLedBrightness:
    options = LED_BRIGHTNESS_OPTIONS;
    break;
  case SettingId::BackLedIndicator:
    options = LED_INDICATOR_OPTIONS;
    break;
  case SettingId::TouchLed:
    options = TOUCH_LED_OPTIONS;
    break;
  case SettingId::Buzzer:
    options = BUZZER_OPTIONS;
    break;
  case SettingId::LocalServer:
    options = LOCAL_SERVER_OPTIONS;
    break;
  case SettingId::PlayMelody:
    options = MELODY_OPTIONS;
    break;
  default:
    break;
  }

  uint8_t visible = 0;
  if (options != nullptr) {
    for (uint8_t i = 0; i < PAGE_SIZE && (_settings_choice_scroll_start + i) < option_count; ++i) {
      copy_row(v, (uint8_t)(2 + visible), options[_settings_choice_scroll_start + i], false);
      ++visible;
    }
  }

  v.list.row_count = (uint8_t)(2 + visible);
  v.list.selected_row = display_row(_settings_choice_index, _settings_choice_scroll_start);
}

void UIManager::populate_measure_interval_choice_rows(DisplayValues &v) const {
  const bool has_custom =
      is_custom_measure_interval(editing_measure_interval_seconds(_editing_setting_id));
  const uint8_t option_count = setting_option_count(_editing_setting_id);
  uint8_t visible = 0;

  for (uint8_t i = 0; i < PAGE_SIZE && (_settings_choice_scroll_start + i) < option_count; ++i) {
    const uint8_t option_index = (uint8_t)(_settings_choice_scroll_start + i);
    if (has_custom && option_index == 0) {
      char label[48];
      (void)snprintf(label, sizeof(label), "Custom (%ds)",
                     editing_measure_interval_seconds(_editing_setting_id));
      copy_row(v, (uint8_t)(2 + visible), label, false);
    } else {
      uint8_t fixed_index = option_index;
      if (has_custom)
        --fixed_index;
      fixed_index += measure_interval_option_start(_editing_setting_id == SettingId::IdleInterval);
      copy_row(v, (uint8_t)(2 + visible), MEASURE_INTERVAL_OPTIONS[fixed_index].label, false);
    }
    ++visible;
  }

  v.list.row_count = (uint8_t)(2 + visible);
  v.list.selected_row = display_row(_settings_choice_index, _settings_choice_scroll_start);
}

void UIManager::populate_about_rows(DisplayValues &v) const {
  copy_row(v, 0, "Exit", false);
  copy_row(v, 1, "Back", false);
  v.list.row_count = 2;
  v.list.selected_row = _about_index;
  v.list.show_separator_after_back = true;

  v.about.title = "AirGradient Go";
  v.about.firmware = _about_firmware;
  v.about.serial = _about_serial;
  v.about.hardware = "Open Source Hardware";
}

void UIManager::populate_confirm_rows(DisplayValues &v) const {
  copy_row(v, 0, "Exit", false);
  copy_row(v, 1, "Back", false);

  const char *question = "Confirm?";
  if (_confirm_source_setting == SettingId::ClearData) {
    question = "Clear Data?";
  } else if (_confirm_source_setting == SettingId::Co2Calibration) {
    question = "Calibrate CO2?";
  } else if (_confirm_source_setting == SettingId::FgLearning) {
    question = "Start Battery Calibration?";
  }
  copy_row(v, 2, question, true); // non-selectable

  copy_row(v, 3, "No", false);
  copy_row(v, 4, "Yes", false);
  v.list.row_count = 5;
  v.list.selected_row = _confirm_index;
  v.list.show_separator_after_back = true;
}

void UIManager::populate_tag_list_rows(DisplayValues &v) const {
  copy_row(v, 0, "Exit", false);
  copy_row(v, 1, "Back", false);
  v.list.show_separator_after_back = true;

  // Compute page-based scroll
  uint8_t scroll = page_scroll(_tag_list_index);

  uint8_t visible = 0;
  for (uint8_t i = 0; i < PAGE_SIZE && (scroll + i) < TAG_COUNT; ++i) {
    copy_row(v, (uint8_t)(2 + visible), TAG_LABELS[scroll + i], false);
    ++visible;
  }

  v.list.row_count = (uint8_t)(2 + visible);
  v.list.selected_row = display_row(_tag_list_index, scroll);
}

void UIManager::populate_provisioning_rows(DisplayValues &v) const {
  // Two action rows.  Labels depend on the active transport — row 0 is
  // always the switch-transport button, row 1 is always cancel-setup.
  const bool ble_active = (_provisioning_transport == ProvisioningTransport::BleOnly ||
                           _provisioning_transport == ProvisioningTransport::BleAttached);
  copy_row(v, 0, ble_active ? "Use portal" : "Use app", false);
  copy_row(v, 1, "Cancel setup", false);
  v.list.row_count = 2;
  v.list.selected_row = _provisioning_row_index;
}

void UIManager::populate_provisioning_confirm_rows(DisplayValues &v) const {
  // The renderer (DisplayService::_draw_provisioning_confirm) reads the
  // question from v.list.rows[0].text and draws the No/Yes buttons itself.
  // Question text depends on kind + active transport (see spec).
  const char *question = "Confirm?";
  if (_provisioning_confirm_kind == 0) {
    // Switch transport — name the target transport, not the source.
    question = ((_provisioning_transport == ProvisioningTransport::BleOnly ||
                 _provisioning_transport == ProvisioningTransport::BleAttached))
                   ? "Switch to Wi-Fi setup?"
                   : "Switch to app setup?";
  } else {
    question = "Cancel setup?";
  }
  copy_row(v, 0, question, true); // non-selectable; renderer uses text only
  v.list.row_count = 1;
  v.list.selected_row = _provisioning_confirm_index; // No/Yes button selection
}

void UIManager::populate_getting_started_rows(DisplayValues &v) const {
  v.getting_started_from_boot = _getting_started_from_boot;
  // Single action row; label depends on entry source.
  copy_row(v, 0, _getting_started_from_boot ? "Hold menu to start" : "Back", false);
  v.list.row_count = 1;
  v.list.selected_row = 0;
}

void UIManager::populate_hardware_test_rows(DisplayValues &v) const {
  copy_row(v, 0, "Exit", false);
  copy_row(v, 1, "Back", false);
  v.list.show_separator_after_back = true;
  copy_row(v, HW_TEST_PERIPHERAL, "Peripheral Test", false);
  copy_row(v, HW_TEST_GPS, "GPS Test", false);
  copy_row(v, HW_TEST_ACCEL, "Accelerometer Test", false);
  if (_config.capabilities.supports(BoardFeature::BatteryCalibration)) {
    copy_row(v, HW_TEST_FG_LEARNING, "Battery Calibration", false);
  }
  v.list.row_count = hardware_test_row_count();
  copy_row(v, v.list.row_count - 1, "Play Melody", false);
  v.list.selected_row = _hardware_test_index;
}

void UIManager::populate_peripheral_test_rows(DisplayValues &v) const {
  switch (_peripheral_view.kind) {
  case PeripheralTestView::Kind::Actuator: {
    const char *prompt = _peripheral_view.prompt ? _peripheral_view.prompt : "Working?";
    copy_row(v, 0, prompt, true); // non-selectable header
    copy_row(v, 1, "Pass", false);
    copy_row(v, 2, "Fail", false);
    v.list.row_count = 3;
    v.list.selected_row = (uint8_t)(1 + (_peripheral_index != 0 ? 1 : 0));
    break;
  }
  case PeripheralTestView::Kind::Testing:
    copy_row(v, 0, "Testing sensors...", true);
    copy_row(v, 1, "Please wait", true);
    v.list.row_count = 2;
    v.list.selected_row = 0; // disabled rows never highlight
    break;
  case PeripheralTestView::Kind::Summary: {
    const auto &pv = _peripheral_view;
    char label[48];
    (void)snprintf(label, sizeof(label), "%s - tap to exit", pv.overall ? "PASS" : "FAIL");
    copy_row(v, 0, label, true);

    auto row = [&](uint8_t i, const char *name, bool pass) {
      char buf[48];
      (void)snprintf(buf, sizeof(buf), "%s: %s", name, pass ? "PASS" : "FAIL");
      copy_row(v, i, buf, false);
    };
    uint8_t next_row = 1;
    row(next_row++, "Back LED", pv.back_led);
    if (_config.capabilities.supports(BoardFeature::TouchLed)) {
      row(next_row++, "Touch LED", pv.touch_led);
    }
    row(next_row++, "Buzzer", pv.buzzer);
    row(next_row++, "Temp/Hum", pv.temp_hum);
    row(next_row++, "CO2", pv.co2);
    row(next_row++, "PM", pv.pm);
    row(next_row++, "TVOC/NOx", pv.tvoc_nox);
    row(next_row++, "Pressure", pv.pressure);
    v.list.row_count = next_row;
    v.list.selected_row = 0; // header disabled; any tap exits
    break;
  }
  }
}

void UIManager::populate_gps_test_rows(DisplayValues &v, const GpsData *gps,
                                       const GpsTestTiming &timing) const {
  copy_row(v, 0, "GPS Test - tap to exit", true); // non-selectable header

  char buf[48];

  // TTFF mm:ss — running until the first fix latches, then frozen. A trailing
  // "..." marks the still-counting state.
  const unsigned mm = static_cast<unsigned>(timing.ttff_secs / 60);
  const unsigned ss = static_cast<unsigned>(timing.ttff_secs % 60);
  (void)snprintf(buf, sizeof(buf), "TTFF: %02u:%02u%s", mm, ss, timing.ttff_fixed ? "" : " ...");
  copy_row(v, 1, buf, false);

  const char *fix_str = "NoFix";
  if (gps != nullptr) {
    switch (gps->fix.fix_type) {
    case GpsFixType::Fix2D:
      fix_str = "2D";
      break;
    case GpsFixType::Fix3D:
      fix_str = "3D";
      break;
    default:
      fix_str = "NoFix";
      break;
    }
  }
  (void)snprintf(buf, sizeof(buf), "Fix: %s", fix_str);
  copy_row(v, 2, buf, false);

  if (gps != nullptr && is_satellite_count_valid(gps->fix.satellite_count)) {
    (void)snprintf(buf, sizeof(buf), "Sats: %d", gps->fix.satellite_count);
  } else {
    (void)snprintf(buf, sizeof(buf), "Sats: --");
  }
  copy_row(v, 3, buf, false);

  if (gps != nullptr && gps->fix.hdop > 0.0f) {
    (void)snprintf(buf, sizeof(buf), "HDOP: %.1f", static_cast<double>(gps->fix.hdop));
  } else {
    (void)snprintf(buf, sizeof(buf), "HDOP: --");
  }
  copy_row(v, 4, buf, false);

  if (gps != nullptr && is_latitude_valid(gps->position.latitude)) {
    (void)snprintf(buf, sizeof(buf), "Lat: %.5f", gps->position.latitude);
  } else {
    (void)snprintf(buf, sizeof(buf), "Lat: --");
  }
  copy_row(v, 5, buf, false);

  if (gps != nullptr && is_longitude_valid(gps->position.longitude)) {
    (void)snprintf(buf, sizeof(buf), "Lon: %.5f", gps->position.longitude);
  } else {
    (void)snprintf(buf, sizeof(buf), "Lon: --");
  }
  copy_row(v, 6, buf, false);

  if (gps != nullptr && is_gps_timestamp_valid(gps->timestamp)) {
    (void)snprintf(buf, sizeof(buf), "UTC: %02d:%02d:%02d", gps->timestamp.hour,
                   gps->timestamp.minute, gps->timestamp.second);
  } else {
    (void)snprintf(buf, sizeof(buf), "UTC: No time");
  }
  copy_row(v, 7, buf, false);

  v.list.row_count = 8;
  v.list.selected_row = 0; // header disabled; any tap exits
}

void UIManager::populate_accel_test_rows(DisplayValues &v, const AccelTestSnapshot &accel) const {
  copy_row(v, 0, "Accel Test - tap to exit", true); // non-selectable header

  char buf[48];

  (void)snprintf(buf, sizeof(buf), "WHO_AM_I: 0x%02X (%s)", accel.who_am_i,
                 accel.id_ok ? "OK" : "BAD");
  copy_row(v, 1, buf, false);

  if (accel.read_ok) {
    (void)snprintf(buf, sizeof(buf), "X: %d mg", accel.x_mg);
    copy_row(v, 2, buf, false);
    (void)snprintf(buf, sizeof(buf), "Y: %d mg", accel.y_mg);
    copy_row(v, 3, buf, false);
    (void)snprintf(buf, sizeof(buf), "Z: %d mg", accel.z_mg);
    copy_row(v, 4, buf, false);
    (void)snprintf(buf, sizeof(buf), "|a|: %u mg", accel.magnitude_mg);
    copy_row(v, 5, buf, false);
  } else {
    copy_row(v, 2, "X: --", false);
    copy_row(v, 3, "Y: --", false);
    copy_row(v, 4, "Z: --", false);
    copy_row(v, 5, "|a|: --", false);
  }

  (void)snprintf(buf, sizeof(buf), "Result: %s", accel.pass ? "PASS" : "FAIL");
  copy_row(v, 6, buf, false);

  v.list.row_count = 7;
  v.list.selected_row = 0; // header disabled; any tap exits
}

// ---------------------------------------------------------------------------
// Chart extraction
// ---------------------------------------------------------------------------

void UIManager::populate_chart(DisplayValues &v, const ChartHistoryView &history) const {
  populate_display_chart(v.home.chart, v.chart_metric(), history.samples, history.count,
                         _chart_buf);
}

int UIManager::editing_measure_interval_seconds(SettingId id) const {
  return id == SettingId::TrackingInterval ? _setting_tracking_interval_seconds
                                           : _setting_idle_interval_seconds;
}

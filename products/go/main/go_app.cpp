/**
 * AirGradient Go — GoApp Implementation
 *
 * Contains all boot-path logic moved from main.cpp.  Hardware access is
 * routed through the GoBoard interface for testability.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "go_app.h"
#include "go_display_chart.h"

#include <cstdio>

#include "ag_log.h"
#include "common.h"
#include "led/go_led_types.h"
#ifndef TEST_HOST
#include "board_config.h"
#include <esp_system.h>
#else
// Minimal pin/bus constants for host test compilation.
inline constexpr int PIN_BUTTON_POWER = 5;
inline constexpr int GPS_BAUD = 115200;
// Stub esp_reset_reason for host builds.
enum esp_reset_reason_t { ESP_RST_UNKNOWN = 0 };
inline esp_reset_reason_t esp_reset_reason() { return ESP_RST_UNKNOWN; }
#endif
#include "go_ble.h"
#include "go_ble_advertisement.h"
#include "accel/accel_service.h"
#include "go_buzzer.h"
#include "go_cloud.h"
#ifndef TEST_HOST
#include "fg_learning/fg_learning_runner.h"
#endif
#include "go_events.h"
#include "go_input.h"
#include "go_local_api.h"
#include "go_melody_sync.h"
#include "go_orchestrator.h"
#include "go_ota.h"
#include "go_power.h"
#include "go_sensor_producer.h"
#include "go_runtime_policy.h"
#include "go_settings.h"
#include "go_storage.h"
#include "go_type_helpers.hpp"
#include "go_ui.h"
#include "go_ulp.h"
#include "go_wifi.h"
#include "services/wifi_manager.h"

#include "gps/gps_service.h"
#include "measurement_corrections.h"
#include "retained_uptime.h"
#include "rtos.h"
#include "serial_command/serial_command.h"
#include "services/local_server.h"
#include "services/sensor_manager.h"

static constexpr uint32_t WIFI_RECOVERY_SCAN_TIMEOUT_MS = 10000;

static constexpr const char *TAG = "app";

// HTTP host for WiFi pull OTA. Mirrors AgClient's (private) default cloud
// domain; keep in sync with the Cloud service host.
static constexpr const char *OTA_HTTP_DOMAIN = "hw.airgradient.com";

// Offline SGP41 acquisition timing belongs to Go.
static constexpr uint32_t FAST_PATH_GAS_CONDITIONING_MS = 10000;
static constexpr uint32_t FAST_PATH_GAS_SAMPLE_INTERVAL_MS = 500;
static constexpr uint32_t FAST_PATH_LIGHT_SLEEP_MIN_MS = 1000;
// Leave room for waking and issuing the raw command before conditioning expires.
static constexpr uint32_t FAST_PATH_GAS_WAKE_MARGIN_MS = 100;
static constexpr uint32_t FAST_PATH_BLE_ADVERTISING_INTERVAL_US = 50000;

/// A transient BMS communication failure gets one same-boot retry.
static constexpr uint8_t BMS_INIT_MAX_ATTEMPTS = 2;
static constexpr uint32_t BMS_INIT_RETRY_DELAY_MS = 100;

static constexpr uint8_t CHARGING_BOOT_STATUS_ATTEMPTS = 3;
static constexpr uint32_t CHARGING_BOOT_STATUS_RETRY_MS = 100;
static constexpr uint32_t CHARGING_ONLY_POLL_INTERVAL_MS = 2000;
static constexpr uint32_t BOOT_FEEDBACK_DELAY_MS = 500;

namespace {
struct FastPathWifiScan {
  WifiManager *manager = nullptr;
  RtosQueueHandle result = nullptr;
  char ssid[33] = {};
  uint64_t deadline_ms = 0;
};

WifiScanBand saved_network_scan_band(WifiManager &manager) {
  WifiSavedNetwork saved[WIFI_MAX_SAVED_NETWORKS];
  const uint8_t count = manager.list_saved_networks(saved, WIFI_MAX_SAVED_NETWORKS);
  bool has_2g = false;
  bool has_5g = false;
  for (uint8_t i = 0; i < count; ++i) {
    switch (saved[i].last_band) {
    case WifiBand::Ghz2_4:
      has_2g = true;
      break;
    case WifiBand::Ghz5:
      has_5g = true;
      break;
    default:
      return WifiScanBand::Both;
    }
  }
  if (has_2g == has_5g) {
    return WifiScanBand::Both;
  }
  return has_2g ? WifiScanBand::Ghz2_4 : WifiScanBand::Ghz5;
}

void finish_wifi_scan(FastPathWifiScan &scan, const volatile bool &button_pressed,
                      uint32_t max_wait_ms) {
  if (scan.manager == nullptr) {
    return;
  }
  if (scan.result != nullptr) {
    const uint64_t now = RTOS::get_time_ms();
    uint32_t remaining_ms = 0;
    if (!button_pressed && scan.deadline_ms > now) {
      remaining_ms = static_cast<uint32_t>(scan.deadline_ms - now);
    }
    (void)RTOS::queue_receive(scan.result, scan.ssid, std::min(max_wait_ms, remaining_ms));
  }
  if (scan.manager->set_mode(WifiMode::Off) != WifiStatus::Ok) {
    AG_LOGW(TAG, "fast-path: Wi-Fi stop failed; continuing");
  }
  scan.manager->set_on_scan_complete(nullptr);
  RTOS::queue_delete(scan.result);
  scan.result = nullptr;
  scan.manager = nullptr;
}

void wait_for_warmup(PowerService &power, FastPathWifiScan &scan,
                     const volatile bool &button_pressed, uint32_t duration_ms) {
  const uint64_t until = RTOS::get_time_ms() + duration_ms;
  finish_wifi_scan(scan, button_pressed, duration_ms);
  const uint64_t now = RTOS::get_time_ms();
  if (now < until) {
    power.enter_light_sleep(static_cast<uint32_t>(until - now), false);
  }
}

Screen charging_screen(const BmsStatus &status, Screen current) {
  if (!status.is_charging_state_valid()) {
    return current;
  }
  return is_bms_charging(status.charging_state) ? Screen::ShutdownCharging
                                                : Screen::ShutdownCharged;
}

// Strings owned by GoApp that WifiService::Config holds pointers into.
// Stack-allocated in run_*; lifetime = process (functions never return).
struct StationaryStrings {
  std::string ap_ssid;               // "airgradient-<12-hex>"
  std::string hostname;              // "airgradient_<12-hex>"
  std::string ble_manufacturer_data; // "P-1PSG#<12-hex>"
  std::string ble_device_name;       // "AirGradient Go <last4>" (matches Portable)
};

StationaryStrings make_stationary_strings(const std::string &serial) {
  char ble_name[BLE_ADV_NAME_BUF_SIZE];
  compute_ble_adv_name(serial.c_str(), ble_name, sizeof(ble_name));
  return {"airgradient-" + serial, "airgradient_" + serial,
          std::string(STATIONARY_AGO_MODEL_CODE) + "#" + serial, ble_name};
}

WifiService::Config make_wifi_service_config(const StationaryStrings &s, const char *serial,
                                             const char *firmware_version) {
  WifiService::Config cfg{};
  cfg.ap_ssid = s.ap_ssid.c_str();
  cfg.ble_device_name = s.ble_device_name.c_str(); // same name as Portable
  cfg.ble_serial_number = serial;
  cfg.ble_firmware_version = firmware_version;
  cfg.ble_model_name = STATIONARY_AGO_MODEL_CODE;
  cfg.ble_manufacturer_data = s.ble_manufacturer_data.c_str();
  cfg.serial_number = serial;
  cfg.firmware_version = firmware_version;
  cfg.model = STATIONARY_AGO_MODEL_CODE;
  cfg.hostname = s.hostname.c_str();
  cfg.http_port = CONFIG_AG_HTTP_PORT;
  return cfg;
}

} // namespace

// ===========================================================================
// Construction
// ===========================================================================

GoApp::GoApp(GoBoard &board) : _board(board) {}

bool GoApp::init_bms_with_retry() {
  for (uint8_t attempt = 1; attempt <= BMS_INIT_MAX_ATTEMPTS; ++attempt) {
    if (_board.init_bms()) {
      return true;
    }

    AG_LOGE(TAG, "BMS initialization attempt %u/%u failed", static_cast<unsigned int>(attempt),
            static_cast<unsigned int>(BMS_INIT_MAX_ATTEMPTS));
    if (attempt < BMS_INIT_MAX_ATTEMPTS) {
      RTOS::delay_ms(BMS_INIT_RETRY_DELAY_MS);
    }
  }

  AG_LOGE(TAG, "BMS initialization failed after %u attempts",
          static_cast<unsigned int>(BMS_INIT_MAX_ATTEMPTS));
  return false;
}

static int expected_gps_baud_at_boot(WakeCause cause, const GoSettings &settings,
                                     const RtcAppState &state) {
  if (cause == WakeCause::PowerOn) {
    return GpsDriver::MODULE_DEFAULT_BAUD;
  }
  if (is_gps_active_at_boot(settings, state)) {
    return GpsDriver::MODULE_ACTIVE_BAUD;
  }
  return GpsDriver::MODULE_DEFAULT_BAUD;
}

// ===========================================================================
// GoApp::run() — boot path selection
// ===========================================================================

void GoApp::run() {
  retained_uptime::init();
  log_heap(TAG, "boot:run-entry");

  const BoardCapabilities capabilities = _board.capabilities();

  // Factory fuel-gauge learning pre-empts every normal boot path. Only the
  // lightweight, idempotent init_nvs() is needed to read FactorySettings; the
  // heavy hardware initialization and BMS retry happen inside the factory
  // path. A timer wake, button wake, or charger re-plug during an active run
  // always routes here, which makes resume-across-ship-off automatic.
  _board.init_nvs();
  FactorySettings fs{};
  load_factory_settings(_board.config_store(), fs);
  if (capabilities.supports(BoardFeature::BatteryCalibration) &&
      is_factory_learning_stage_active(fs.fg_learning_stage)) {
    run_factory_learning_path(load_rtc_app_state()); // never returns
  }

  WakeCause cause = PowerService::get_wake_cause();
  RtcAppState state = load_rtc_app_state();
  BmsStatus charging_status{};
  const bool charging_only_eligible =
      detect_charging_only_boot(charging_status, state.has_flag(RtcAppFlag::ChargingOnlyRequested));

  AG_LOGI(TAG,
          "reset_reason=%d wake_cause=%d rtc_state: behavior=%d lock=%d gps=%d "
          "tracking=%d session=%u warm=%d",
          static_cast<int>(esp_reset_reason()), static_cast<int>(cause),
          static_cast<int>(state.behavior), static_cast<int>(state.lock_state),
          state.has_flag(RtcAppFlag::GpsEnabled), static_cast<int>(state.tracking_state),
          state.tracking_session_id, state.has_flag(RtcAppFlag::SensorsWarm));

  state.behavior = Behavior::Idle;
  state.tracking_state = TrackingState::Idle;
  state.tracking_session_id = 0;
  state.tracking_timing = {};
  const BootPath path = select_boot_path(cause, state, charging_only_eligible);
  switch (path) {
  case BootPath::ChargingOnly:
    run_charging_only(charging_status);
    break; // never reached
  case BootPath::FastPath:
    run_fast_path(state);
    break; // never reached
  case BootPath::ButtonWake:
    run_button_wake_path(state);
    break; // never reached
  case BootPath::Interactive:
    AG_LOGI(TAG, "Serial number: %s", _board.serial_number().c_str());
    run_interactive(cause, state, {});
    break; // never reached
  }
}

// ===========================================================================
// Charging-only boot — USB power alone does not start the application
// ===========================================================================

bool GoApp::detect_charging_only_boot(BmsStatus &status, bool requested) {
  if (!requested && !PowerService::is_power_on_reset()) {
    return false;
  }

  if (!requested && pending_tracking_start(_board.config_store())) {
    return false; // A tracking restart needs interactive startup even with USB present.
  }

  _board.init_buses();
  if (init_bms_with_retry()) {
    auto *bms = _board.bms();
    for (uint8_t attempt = 0; bms != nullptr && attempt < CHARGING_BOOT_STATUS_ATTEMPTS;
         ++attempt) {
      status = {};
      if (bms->read_status(status) && status.is_power_source_valid()) {
        return bms_power_source_has_external_input(status.power_source);
      }
      if (attempt + 1 < CHARGING_BOOT_STATUS_ATTEMPTS) {
        RTOS::delay_ms(CHARGING_BOOT_STATUS_RETRY_MS);
      }
    }
  }
  status = {};
  return false;
}

void GoApp::run_charging_only(const BmsStatus &initial_status) {
  AG_LOGI(TAG, "charging-only boot");
  const auto &gpio = _board.gpio_hal();
  _board.init_fuel_gauge();
  auto &power = _board.power();
  power.set_pm_power(false);

  RtcAppState state{};
  prepare_gps_for_sleep(state);
  power.save_state(state); // Consume the one-shot charging-only request.

  _board.init_spi();
  auto &display = _board.display();
  DisplayValues values{};
  values.screen = charging_screen(initial_status, Screen::ShutdownCharging);
  display.init(values);
  display.flush();
  display.stop();

  display.deep_sleep();
  // Configure the button for normal wake from charging-only light sleep.
  gpio.configure(PIN_BUTTON_POWER, gpio::Mode::Input, gpio::PullMode::PullUp,
                 gpio::InterruptType::Disabled);
  for (;;) {
    power.reset_ext_watchdog();
    if (power.enter_light_sleep(CHARGING_ONLY_POLL_INTERVAL_MS)) {
      _board.restart();
      return;
    }

    BmsStatus status{};
    if (!power.poll_status(status) || !status.is_power_source_valid()) {
      continue; // A failed read is not evidence of an unplug.
    }
    if (bms_power_source_has_external_input(status.power_source)) {
      const Screen next_screen = charging_screen(status, values.screen);
      if (next_screen != values.screen) {
        values.screen = next_screen;
        display.update_sync(values);
        display.deep_sleep();
      }
      continue;
    }

    values.screen = Screen::ShutdownUser;
    display.update_sync(values); // Wakes the panel and waits for the full refresh.
    display.deep_sleep();
    power.shutdown();
    return;
  }
}

// ===========================================================================
// Factory fuel-gauge learning path
// ===========================================================================

void GoApp::run_factory_learning_path(const RtcAppState & /*state*/) {
  AG_LOGI(TAG, "run_factory_learning_path: entering factory fuel-gauge learning");
#ifndef TEST_HOST
  _board.init_core();
  _board.init_fuel_gauge();
  if (!init_bms_with_retry()) {
    AG_LOGE(TAG, "BMS unavailable during factory learning; restarting");
    _board.restart();
    return;
  }
  _board.release_gpio_holds();

  FgLearningRunner runner({
      .power = _board.power(),
      .display = _board.display(),
      .led = _board.led_service(),
      .buzzer = _board.buzzer_service(),
      .config_store = _board.config_store(),
      .board = _board,
      .storage = _board.storage(), // mounts NAND (init_spi done by init_core)
  });
  runner.run(); // never returns
#endif
}

// ===========================================================================
// Fast-path boot (timer wake, locked)
// ===========================================================================

bool GoApp::prepare_gps_for_sleep(RtcAppState &state, bool probe_receiver) {
  const auto settings = _board.load_settings();
  if (!settings.onboarding_done) {
    return false; // Leave the receiver available for manufacturing diagnostics.
  }
  if (is_gps_active_at_boot(settings, state)) {
    state.gps_wake_deadline_ms = 0;
    return false;
  }
  const uint64_t now = RTOS::get_retained_time_ms();
  if (state.gps_wake_deadline_ms > now) {
    return true;
  }
  const bool probe_after_wake = probe_receiver;
  auto *driver = _board.new_gps_driver();
  if (driver != nullptr) {
    // The retained sleep has expired. Probe before issuing the next request.
    GpsService service(*driver, nullptr,
                       {.wake_deadline_ms = probe_after_wake ? 0 : state.gps_wake_deadline_ms,
                        .fast_path_sleep_probe = probe_after_wake});
    if (probe_after_wake) {
      AG_LOGI(TAG, "Timer wake: probing GPS before long sleep");
    }
    if (service.request_sleep(static_cast<uint32_t>(settings.idle_interval_seconds) * 1000)) {
      state.gps_wake_deadline_ms = service.sleep_deadline_ms();
      AG_LOGI(TAG, "GPS sleep command sent");
      return true;
    } else if (probe_after_wake) {
      AG_LOGI(TAG, "GPS probe/sleep not completed; retaining previous deadline");
    } else {
      AG_LOGW(TAG, "GPS sleep request failed");
    }
  }
  return false;
}

void GoApp::run_fast_path(const RtcAppState &state) {
  AG_LOGI(TAG, "run_fast_path: entering fast-path boot (sensors_warm=%d)",
          state.has_flag(RtcAppFlag::SensorsWarm));
  log_heap(TAG, "boot:fast-path:enter");

  // ISR for button detection during blocking operations.
  volatile bool button_pressed = false;
  _board.install_button_isr(PIN_BUTTON_POWER, &button_pressed);

  _board.ulp_stop();

  // Load snapshot here so it stays on this (non-returning) stack.
  // execute_fast_path may reference it via pointer in the handoff.
  RtcDisplaySnapshot snapshot{};
  bool snapshot_valid = load_rtc_display_snapshot(&snapshot);

  auto result = execute_fast_path(state, button_pressed, &snapshot, snapshot_valid);

  _board.remove_button_isr(PIN_BUTTON_POWER);

  if (result.outcome == FastPathResult::Outcome::Shutdown) {
    _board.power().shutdown();
    return;
  }

  RtcAppState save = state;
  save.set_flag(RtcAppFlag::SensorsWarm, result.sensors_warm);
  save.gps_wake_deadline_ms = result.gps_wake_deadline_ms;
  if (result.has_measures) {
    save.measurement_log_sequence = _board.storage().current_measurement_log();
  }

  if (result.outcome == FastPathResult::Outcome::Sleep) {
    if (result.has_measures) {
      _board.display().stop();
      _board.display().deep_sleep();
    }
    _board.ulp_start();
    log_heap(TAG, "boot:fast-path:before-sleep");
    _board.power().save_state(save);
    _board.power().enter_sleep(result.sleep_duration_ms);
    // Never returns — CPU reboots on wake.
    return;
  }

  _board.power().save_state(save);

  if (result.outcome == FastPathResult::Outcome::Promote && _board.bms() == nullptr &&
      !init_bms_with_retry()) {
    AG_LOGE(TAG, "BMS unavailable during fast-path promotion; restarting");
    _board.restart();
    return;
  }

  // Promotion to interactive — wire fast_path_measures pointer into
  // result struct (lives on this non-returning stack).
  if (result.has_measures) {
    result.handoff.fast_path_measures = &result.measures;
  }

  AG_LOGI(TAG, "fast-path promoting to interactive (button=%d)", static_cast<int>(button_pressed));
  run_interactive(WakeCause::Timer, save, result.handoff);
}

// ===========================================================================
// GoApp::execute_fast_path() — testable core
// ===========================================================================

GoApp::FastPathResult GoApp::execute_fast_path(const RtcAppState &state,
                                               const volatile bool &button_pressed,
                                               const RtcDisplaySnapshot *snapshot,
                                               bool snapshot_valid) {
  const uint32_t boot_time_ms = static_cast<uint32_t>(RTOS::get_time_ms());

  // --- Core init (NVS must be ready before load_settings) ---
  _board.init_core();
  _board.init_fuel_gauge();
  if (!init_bms_with_retry()) {
    AG_LOGW(TAG, "fast-path continuing without BMS");
  }
  _board.release_gpio_holds();
  GoSettings settings = _board.load_settings();
  FastPathWifiScan wifi_scan;
  if (settings.wifi_enabled && !button_pressed && _board.wifi_manager().has_saved_networks()) {
    wifi_scan.manager = &_board.wifi_manager();
    wifi_scan.result = RTOS::queue_create(1, sizeof(wifi_scan.ssid));
    if (wifi_scan.result != nullptr && wifi_scan.manager->initialize() == WifiStatus::Ok &&
        wifi_scan.manager->set_mode(WifiMode::Sta) == WifiStatus::Ok) {
      WifiScanConfig scan_config;
      scan_config.band = saved_network_scan_band(*wifi_scan.manager);
      wifi_scan.manager->set_on_scan_complete(
          [manager = wifi_scan.manager, result = wifi_scan.result](const WifiScanEntry *results,
                                                                   uint16_t count) {
            char ssid[33] = {};
            manager->select_saved_network(results, count, ssid);
            RTOS::queue_send(result, ssid);
          });
      const uint64_t scan_started_ms = RTOS::get_time_ms();
      if (wifi_scan.manager->start_scan(scan_config) == WifiStatus::Ok) {
        wifi_scan.deadline_ms = scan_started_ms + WIFI_RECOVERY_SCAN_TIMEOUT_MS;
      }
    }
  }
  _board.power().set_pm_power(true);
  const bool sensors_warm = state.has_flag(RtcAppFlag::SensorsWarm);
  SensorManager &sm = _board.sensors(sensors_warm);
  const uint64_t pm_ready_ms =
      sensors_warm ? 0 : RTOS::get_time_ms() + CONFIG_SENSOR_WARMUP_DURATION_MS;

  bool pm_sleep_attempted = false;

  // GPS sleep probing overlaps PM warmup, outside gas conditioning.
  // Preserve an unexpired receiver sleep deadline.
  RtcAppState gps_state = state;
  const bool gps_sleep_sent = prepare_gps_for_sleep(gps_state, true);

  PowerService &power = _board.power();
  TVOCNOxData gas{};
  const uint64_t conditioning_end_ms = RTOS::get_time_ms() + FAST_PATH_GAS_CONDITIONING_MS;
  if (sm.start_tvoc_nox_conditioning()) {
    const uint64_t wake_at_ms = conditioning_end_ms - FAST_PATH_GAS_WAKE_MARGIN_MS;
    const uint64_t now = RTOS::get_time_ms();
    if (now < wake_at_ms) {
      wait_for_warmup(power, wifi_scan, button_pressed, static_cast<uint32_t>(wake_at_ms - now));
    }

    // Raw-only acquisition discards the first sample, then retains the next.
    TVOCNOxData discard{};
    if (RTOS::get_time_ms() < conditioning_end_ms && sm.read_tvoc_nox_raw(discard)) {
      RTOS::delay_ms(FAST_PATH_GAS_SAMPLE_INTERVAL_MS);
      (void)sm.read_tvoc_nox_raw(gas);
    }
    if (!sm.stop_tvoc_nox_measurement()) {
      AG_LOGE(TAG, "fast-path: gas heater shutdown failed");
    }
  }

  // Normally gas conditioning covers PM warmup too. This only waits when gas
  // is absent or acquisition ended early, and PM was not already warm.
  const uint64_t now = RTOS::get_time_ms();
  if (now < pm_ready_ms) {
    const uint32_t remaining_ms = static_cast<uint32_t>(pm_ready_ms - now);
    if (remaining_ms < FAST_PATH_LIGHT_SLEEP_MIN_MS) {
      RTOS::delay_ms(remaining_ms);
    } else {
      wait_for_warmup(power, wifi_scan, button_pressed, remaining_ms);
    }
  }

  // --- One-shot measurement ---
  MeasuresAGo ago{};
  Measures measures = sm.start_measures(1, SensorGroup::PM | SensorGroup::Other);
  measures.tvoc_nox = gas;
  // Preserve Offline's raw-tick placeholders for display and stored index fields.
  measures.tvoc_nox.tvoc_index = measures.tvoc_nox.tvoc_raw;
  measures.tvoc_nox.nox_index = measures.tvoc_nox.nox_raw;
  ago = measures_to_ago(measures);
  AG_LOGI(TAG,
          "fast-path: temp=%.1f hum=%.1f pm25=%.1f co2=%d tvoc=%d nox=%d "
          "tvoc_raw=%d nox_raw=%d pres=%.1f",
          ago.temp_hum_a.temperature, ago.temp_hum_a.humidity, ago.pm_a.pm_25, ago.co2.co2,
          ago.tvoc_nox.tvoc_index, ago.tvoc_nox.nox_index, ago.tvoc_nox.tvoc_raw,
          ago.tvoc_nox.nox_raw, ago.pressure.pressure);

  const uint32_t awake_ms = static_cast<uint32_t>(RTOS::get_time_ms()) - boot_time_ms;
  const auto preliminary_sleep = power.decide_sleep(
      settings, LockState::Locked, TrackingState::Idle, awake_ms, settings.wifi_enabled);
  // No extra scan wait after measurement, including cycles with no warmup wait.
  finish_wifi_scan(wifi_scan, button_pressed, 0);
  const bool wifi_found = wifi_scan.ssid[0] != '\0';
  if (!wifi_found && preliminary_sleep.type == PowerService::SleepType::Deep &&
      !power.should_hold_pm_sensor(preliminary_sleep.duration_ms)) {
    pm_sleep_attempted = true;
    if (!sm.pm_sleep()) {
      AG_LOGW(TAG, "fast-path: PM sleep failed; next cycle requires full preparation");
    }
  }

  // --- Storage + cache ---
  StorageService &stor = _board.storage();
  stor.cache_measurement(ago);
  stor.backup_cache();

  // --- Display + sleep decision ---
  const PowerSnapshot power_snapshot = power.poll_bms();
  if (settings.log_measurements) {
    const bool resumed = state.measurement_log_sequence == 0 ||
                         stor.resume_measurements(state.measurement_log_sequence);
    MeasurementLogRecord record{};
    record.timestamp = time(nullptr);
    record.sensors = ago;
    record.battery_percentage = power_snapshot.battery_percentage;
    if (!resumed || !stor.append_measurement(record)) {
      AG_LOGE(TAG, "fast-path measurement log append failed");
    }
    if (!stor.close_measurements()) {
      AG_LOGE(TAG, "fast-path measurement log sync failed");
    }
  }
  DisplayService &disp = _board.display();
  DisplayValues values =
      build_fast_path_display(ago, power_snapshot, settings, settings.wifi_enabled, time(nullptr));
  values.header.connectivity.wifi_enabled = settings.wifi_enabled;
  values.header.connectivity.wifi_connected = false;
  // Rendering is synchronous even when panel refresh is deferred. Keep the
  // sample buffer alive through init() and the saved display snapshot.
  float chart_samples[DISPLAY_CHART_BUF_SIZE]{};
  if (values.chart_metric() != Metric::None) {
    MeasuresAGo cache[DISPLAY_CHART_BUF_SIZE];
    const uint16_t count = stor.read_cache(cache, DISPLAY_CHART_BUF_SIZE);
    const auto corrections =
        effective_measurement_corrections(settings, TrackingState::Idle, settings.wifi_enabled);
    for (uint16_t i = 0; i < count; ++i) {
      cache[i] = apply_measurement_corrections(cache[i], corrections);
    }
    populate_display_chart(values.home.chart, values.chart_metric(), cache,
                           static_cast<uint8_t>(count), chart_samples);
  }
  if (power_snapshot.ship_mode_request == ShipModeRequest::OverTemperature ||
      power_snapshot.ship_mode_request == ShipModeRequest::UnderTemperature) {
    values.screen = power_snapshot.ship_mode_request == ShipModeRequest::UnderTemperature
                        ? Screen::ShutdownTemperatureLow
                        : Screen::ShutdownTemperature;
    disp.init(values);
    return {
        .outcome = FastPathResult::Outcome::Shutdown,
        .handoff = {},
        .measures = ago,
        .has_measures = true,
        .sleep_duration_ms = 0,
        .sensors_warm = false,
        .gps_wake_deadline_ms = gps_state.gps_wake_deadline_ms,
    };
  }
  // Broadcast raw measurements, matching Portable BLE, while the
  // synchronous display refresh runs.
  AgBleServer *broadcast = nullptr;
  if (!wifi_found && !button_pressed && preliminary_sleep.type == PowerService::SleepType::Deep &&
      power_snapshot.ship_mode_request == ShipModeRequest::None) {
    MeasuresAGo advertised = ago;
    advertised.power.battery_percentage = power_snapshot.battery_percentage;
    const auto payload =
        GoBleAdvertisement::manufacturer_data(GoBleAdvertisement::encode(advertised));
    broadcast = &_board.ble_server();
    if (!broadcast->init("") ||
        !broadcast->set_service_list_broadcast(GoBleAdvertisement::SERVICE_UUID, payload.data(),
                                               payload.size()) ||
        !broadcast->set_advertising_interval(FAST_PATH_BLE_ADVERTISING_INTERVAL_US) ||
        !broadcast->start_advertising()) {
      AG_LOGW(TAG, "fast-path: BLE broadcast setup failed");
      broadcast->deinit();
      broadcast = nullptr;
    }
  }

  disp.init(values);

  if (broadcast != nullptr) {
    if (!broadcast->stop_advertising()) {
      AG_LOGW(TAG, "fast-path: BLE broadcast stop failed");
    }
    broadcast->deinit();
  }

  uint32_t final_awake_ms = static_cast<uint32_t>(RTOS::get_time_ms()) - boot_time_ms;
  auto decision = power.decide_sleep(settings, LockState::Locked, TrackingState::Idle,
                                     final_awake_ms, settings.wifi_enabled);
  if (!wifi_found && !button_pressed && decision.type == PowerService::SleepType::Deep &&
      (!gps_sleep_sent || gps_state.gps_wake_deadline_ms <= RTOS::get_retained_time_ms())) {
    // Retry before the final sleep calculation so probing consumes this interval.
    prepare_gps_for_sleep(gps_state, true);
    final_awake_ms = static_cast<uint32_t>(RTOS::get_time_ms()) - boot_time_ms;
    decision = power.decide_sleep(settings, LockState::Locked, TrackingState::Idle, final_awake_ms,
                                  settings.wifi_enabled);
  }
  bool warm = false;

  if (!wifi_found && decision.type == PowerService::SleepType::Deep) {
    warm = !pm_sleep_attempted && power.should_hold_pm_sensor(decision.duration_ms);
    if (!warm && !pm_sleep_attempted) {
      // Long sleep: stop the PM fan for the sleep window. Next boot's
      // init() wakes the sensor and re-warms (sensors_warm=false).
      if (!sm.pm_sleep()) {
        AG_LOGW(TAG, "fast-path: PM sleep failed; next cycle requires full preparation");
      }
    }
  }

  // Observe the latched button once, after acquisition, storage, and display.
  const bool button_caused = button_pressed;
  if (!wifi_found && !button_caused && decision.type == PowerService::SleepType::Deep) {
    return {
        .outcome = FastPathResult::Outcome::Sleep,
        .handoff = {},
        .measures = ago,
        .has_measures = true,
        .sleep_duration_ms = decision.duration_ms,
        .sensors_warm = warm,
        .gps_wake_deadline_ms = gps_state.gps_wake_deadline_ms,
    };
  }

  // --- Build promotion handoff ---
  //
  // NOTE: handoff.fast_path_measures is NOT set here.  The MeasuresAGo
  // value is returned in FastPathResult::measures.  The caller
  // (run_fast_path) sets fast_path_measures to point into the result
  // struct, which lives on the caller's non-returning stack.

  BootHandoff handoff{};
  handoff.measurement_completed = true;
  handoff.measurement_started_ms = boot_time_ms;
  handoff.wifi_state = wifi_found ? BootWifiState::NetworkFound : BootWifiState::Off;
  if (wifi_found) {
    std::memcpy(handoff.wifi_ssid, wifi_scan.ssid, sizeof(handoff.wifi_ssid));
  }
  // fast_path_measures left null — caller wires the pointer (see note above)

  if (button_caused) {
    handoff.initial_lock_state = LockState::Unlocked;
    handoff.suppress_wake_press = true;
    handoff.display_snapshot = snapshot_valid ? snapshot : nullptr;
    handoff.display_painted = false;
  } else {
    handoff.initial_lock_state = LockState::Locked;
    handoff.display_painted = true;
  }

  return {
      .outcome = FastPathResult::Outcome::Promote,
      .handoff = handoff,
      .measures = ago,
      .has_measures = true,
      .sleep_duration_ms = 0,
      .sensors_warm = false,
      .gps_wake_deadline_ms = gps_state.gps_wake_deadline_ms,
  };
}

// ===========================================================================
// Button-wake boot path
// ===========================================================================

void GoApp::run_button_wake_path(const RtcAppState &state) {
  AG_LOGI(TAG, "run_button_wake_path: entering button-wake boot");

  // -----------------------------------------------------------------------
  // Phase 1: Early paint
  // -----------------------------------------------------------------------

  // V2 display D/C requires the I2C expander before any display access.
  if (_board.variant() == BoardVariant::V2) {
    _board.init_buses();
  }
  _board.init_spi();
  DisplayService &disp = _board.display();

  RtcDisplaySnapshot snapshot{};
  const bool snapshot_valid = load_rtc_display_snapshot(&snapshot);

  AG_LOGI(TAG,
          "button_wake: snapshot_valid=%d co2=%d pm25=%.1f temp=%.1f hum=%.1f "
          "tvoc=%d nox=%d pres=%.1f alt=%.1f batt=%d charging=%d "
          "gps_en=%d gps_fix=%d tracking=%d ble=%d fahrenheit=%d feet=%d usaqi=%d",
          snapshot_valid, snapshot.co2_ppm, snapshot.pm25_ugm3, snapshot.temperature_c,
          snapshot.humidity_pct, snapshot.tvoc_index, snapshot.nox_index, snapshot.pressure_hpa,
          snapshot.altitude_m, snapshot.battery_pct, snapshot.is_battery_charging,
          snapshot.gps_enabled, snapshot.gps_fix, static_cast<int>(snapshot.tracking_state),
          snapshot.ble_enabled, snapshot.use_fahrenheit, snapshot.use_feet, snapshot.pm_use_usaqi);

  DisplayValues wake_values = build_wake_values(snapshot, snapshot_valid, time(nullptr));

  // Returns in ~10 ms.  Worker task handles the SPI full refresh (~3 s).
  disp.init(wake_values, /* defer_refresh= */ true);

  // Stop LP Core before main-CPU watchdog setup.
  _board.ulp_stop();

  // -----------------------------------------------------------------------
  // Phase 2: Parallel init (~300 ms)
  // Non-SPI peripherals — runs while the display refreshes in background.
  // -----------------------------------------------------------------------

  _board.init_core();
  _board.init_fuel_gauge();
  if (!init_bms_with_retry()) {
    AG_LOGE(TAG, "BMS unavailable during button wake; restarting");
    _board.restart();
    return;
  }
  _board.release_gpio_holds();
  _board.power().set_pm_power(true);

  GoSettings settings = _board.load_settings();

  SensorManager &sm = _board.sensors();

  // GPS driver (UART — no SPI contention)
  auto *gps_driver = _board.new_gps_driver();

  // Touch sensor (I2C)
  auto *touch = _board.new_touch_sensor();

  // Event queue
  RtosQueueHandle event_queue = RTOS::queue_create(EVENT_QUEUE_DEPTH, sizeof(Event));

  // Construct producer services
  auto *sensor_producer =
      new SensorProducer(sm, event_queue,
                         {
                             .task_stack_size = 4096,
                             .task_priority = 5,
                             .co2_abc_days = settings.co2_abc_days,
                             .tvoc_learning_offset = settings.tvoc_learning_offset,
                             .nox_learning_offset = settings.nox_learning_offset,
                         });

  auto *gps_service = new GpsService(
      *gps_driver, event_queue,
      {
          .baud_rate = GPS_BAUD,
          .task_stack_size = 4096,
          .task_priority = 3,
          .expected_baud = expected_gps_baud_at_boot(WakeCause::Button, settings, state),
          .wake_deadline_ms = state.gps_wake_deadline_ms,
      });

  // InputService: suppress the first ButtonPower event (the wake press)
  auto input_config = _board.input_config();
  input_config.suppress_button_wake = true;
  auto *input_service = new InputService(*touch, _board.gpio_hal(), event_queue, input_config);

  auto *accel_service = new AccelService(_board.new_accel_sensor(), _board.gpio_hal(), event_queue,
                                         {.pin_int = _board.accel_interrupt_pin()});

  PowerService &pwr = _board.power();

  std::string serial = _board.serial_number();
  const char *firmware_version = _board.firmware_version();
  AG_LOGI(TAG, "Serial number: %s", serial.c_str());

  auto *local_api_service =
      new GoLocalApiService(event_queue, {
                                             .serial_number = serial.c_str(),
                                             .firmware_version = firmware_version,
                                             .model = STATIONARY_AGO_MODEL_CODE,
                                             .capabilities = _board.capabilities(),
                                         });
  auto *local_server =
      new LocalServer(_board.http_server(), {*local_api_service, local_api_service,
                                             ConfigAccess::ReadWrite, local_api_service});

  auto *ui_manager = new UIManager({
      .firmware_version = firmware_version,
      .serial_number = serial.c_str(),
      .capabilities = _board.capabilities(),
  });

  // Start producer tasks — touch and sensors operational from here (~310 ms)
  sensor_producer->start();
  input_service->start();
  if (!accel_service->start()) {
    AG_LOGW(TAG, "accelerometer worker not started");
  }
  log_heap(TAG, "boot:button-wake:phase2-end");

  // -----------------------------------------------------------------------
  // Phase 3: Storage init (blocks on SPI until display refresh finishes)
  // -----------------------------------------------------------------------

  StorageService &stor = _board.storage();

  // BleService construction requires StorageService and borrows the
  // shared BLE server from the board (Portable mode owns it for now;
  // Stationary provisioning will borrow it under mutual exclusion).
  auto *ble_service = new BleService(event_queue, stor, _board.ble_server());

  // OtaService borrows the shared server + PowerService and owns the writer.
  // The WiFi paint callback is passed per-call by the orchestrator.
  auto *ota_service = new OtaService(_board.ble_server(), pwr,
                                     {
                                         .serial_number = serial.c_str(),
                                         .firmware_version = firmware_version,
                                         .http_domain = OTA_HTTP_DOMAIN,
                                     });

  // WifiService owns the Stationary networking lifecycle. Borrows
  // wifi/ble/http from the board; no driver init until enter_stationary().
  auto *stationary_strings = new StationaryStrings(make_stationary_strings(serial));
  auto *wifi_service = new WifiService(
      event_queue,
      {_board.wifi_manager(), _board.ble_server(), _board.http_server(), *local_server},
      make_wifi_service_config(*stationary_strings, serial.c_str(), firmware_version));

  // Inert until start(); heap claimed only when Stationary + online.
  auto *cloud_service = new CloudService(
      event_queue, {_board.ag_client(), *wifi_service, *ota_service}, CloudService::Config{});
  auto *serial_command_channel = new UsbSerialCommandChannel();
  auto *serial_command_service = new SerialCommandService(event_queue, *serial_command_channel);
  if (!settings.onboarding_done && !serial_command_service->start()) {
    AG_LOGE(TAG, "failed to start serial command service during onboarding");
  }
  // LED service — init and start before orchestrator.
  LedService &led = _board.led_service();
  led.init(/*preserve_output=*/true);
  led.start();

  // Buzzer service — init and start before orchestrator.
  BuzzerService &buzzer = _board.buzzer_service();
  buzzer.init();
  buzzer.start();
  buzzer.set_enabled(settings.buzzer_enabled);

  log_heap(TAG, "boot:button-wake:phase3-end");

  // -----------------------------------------------------------------------
  // Phase 4: Orchestrator — display + all services ready
  // -----------------------------------------------------------------------

  Orchestrator::Services services = {
      .sensor_producer = *sensor_producer,
      .gps_service = *gps_service,
      .input_service = *input_service,
      .display_service = disp,
      .led_service = led,
      .buzzer_service = buzzer,
      .storage_service = stor,
      .power_service = pwr,
      .ui_manager = *ui_manager,
      .ble_service = *ble_service,
      .wifi = *wifi_service,
      .cloud = *cloud_service,
      .local_api = *local_api_service,
      .serial_command = *serial_command_service,
      .board = _board,
      .ota = *ota_service,
      .accel_service = *accel_service,
  };

  auto *orchestrator =
      new Orchestrator(event_queue, services, settings, _board.config_store(), serial.c_str());

  BootHandoff handoff{};
  handoff.display_painted = true;
  handoff.suppress_wake_press = true;
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_snapshot = snapshot_valid ? &snapshot : nullptr;
  orchestrator->init(WakeCause::Button, handoff);
  orchestrator->run(); // Never returns.
}

// ===========================================================================
// run_interactive — unified interactive entry
// ===========================================================================

void GoApp::run_interactive(WakeCause cause, RtcAppState boot_state, BootHandoff handoff,
                            const char *boot_message) {
  // Timer promotion already distinguishes a background wake from a Power press.
  if (cause != WakeCause::Timer) {
    handoff.initial_lock_state = LockState::Unlocked;
  }
  if (cause == WakeCause::PowerOn && pending_tracking_start(_board.config_store())) {
    handoff.tracking_restart = true;
    handoff.suppress_wake_press = true;
  }

  const char *splash_text = boot_message != nullptr ? boot_message : BOOT_SPLASH_TEXT;
  // --- Early display paint ---
  // Start the e-paper refresh before BMS, sensor, and NAND initialization.
  // V2 needs I2C and the expander first; V1 can defer I2C initialization.
  // The display worker owns SPI while it refreshes.
  bool boot_splash_requested = false;
  if (!handoff.display_painted) {
    if (_board.variant() == BoardVariant::V2) {
      _board.init_buses();
    }
    _board.init_spi();
    DisplayService &early_display = _board.display();

    DisplayValues initial_values{};
    if (handoff.tracking_restart) {
      // Keep the e-paper image through boot; the first normal update paints tracking.
      early_display.init(initial_values, false, /*skip_initial_refresh=*/true);
    } else {
      if (handoff.display_snapshot != nullptr) {
        initial_values = build_wake_values(*handoff.display_snapshot, true, time(nullptr));
      } else {
        initial_values = build_boot_splash_values(handoff.initial_lock_state);
        initial_values.info_text = splash_text;
        boot_splash_requested = true;
      }

      early_display.init(initial_values, /* defer_refresh= */ true);
    }
    handoff.display_painted = true;
  }

  // --- Complete any missing core init (idempotent) ---
  _board.init_core();
  _board.init_fuel_gauge();
  if (!init_bms_with_retry()) {
    AG_LOGE(TAG, "BMS unavailable during interactive boot; restarting");
    _board.restart();
    return;
  }
  _board.release_gpio_holds();
  _board.power().set_pm_power(true);

  GoSettings settings = _board.load_settings();

  // --- LED boot animation (fire early so it feels immediate) ---
  LedService &led = _board.led_service();
  led.init(/*preserve_output=*/cause != WakeCause::PowerOn);
  led.start();

  // --- Buzzer service ---
  BuzzerService &buzzer = _board.buzzer_service();
  buzzer.init();
  buzzer.start();
  buzzer.set_enabled(settings.buzzer_enabled);

  SensorManager &sm = _board.sensors();

  // --- GPS driver for the interactive service ---
  auto *gps_driver = _board.new_gps_driver();

  // --- Touch sensor (never done in fast path) ---
  auto *touch = _board.new_touch_sensor();

  // --- Storage ---
  // NAND shares the display SPI bus. Finish the early splash refresh before
  // mounting storage so its initialization cannot contend with the EPD.
  DisplayService &disp = _board.display();
  disp.flush();
  StorageService &stor = _board.storage();

  // --- Event queue ---
  RtosQueueHandle event_queue = RTOS::queue_create(EVENT_QUEUE_DEPTH, sizeof(Event));

  std::string serial = _board.serial_number();
  const char *firmware_version = _board.firmware_version();
  AG_LOGI(TAG, "Serial number: %s", serial.c_str());

  auto *local_api_service =
      new GoLocalApiService(event_queue, {
                                             .serial_number = serial.c_str(),
                                             .firmware_version = firmware_version,
                                             .model = STATIONARY_AGO_MODEL_CODE,
                                             .capabilities = _board.capabilities(),
                                         });
  auto *local_server =
      new LocalServer(_board.http_server(), {*local_api_service, local_api_service,
                                             ConfigAccess::ReadWrite, local_api_service});

  // --- BLE ---
  // Borrow the shared AgBleServer from the board so Stationary
  // provisioning can later reuse the same instance under orchestrator-
  // enforced mutual exclusion.
  auto *ble_service = new BleService(event_queue, stor, _board.ble_server());

  // --- WifiService ---
  auto *stationary_strings = new StationaryStrings(make_stationary_strings(serial));
  auto *wifi_service = new WifiService(
      event_queue,
      {_board.wifi_manager(), _board.ble_server(), _board.http_server(), *local_server},
      make_wifi_service_config(*stationary_strings, serial.c_str(), firmware_version));

  auto *serial_command_channel = new UsbSerialCommandChannel();
  auto *serial_command_service = new SerialCommandService(event_queue, *serial_command_channel);
  if (!settings.onboarding_done && !serial_command_service->start()) {
    AG_LOGE(TAG, "failed to start serial command service during onboarding");
  }

  // --- Service construction ---
  auto *sensor_producer = new SensorProducer(sm, event_queue,
                                             {.task_stack_size = 4096,
                                              .task_priority = 5,
                                              .co2_abc_days = settings.co2_abc_days,
                                              .tvoc_learning_offset = settings.tvoc_learning_offset,
                                              .nox_learning_offset = settings.nox_learning_offset});

  auto *gps_service =
      new GpsService(*gps_driver, event_queue,
                     {.baud_rate = GPS_BAUD,
                      .task_stack_size = 4096,
                      .task_priority = 3,
                      .expected_baud = expected_gps_baud_at_boot(cause, settings, boot_state),
                      .wake_deadline_ms = boot_state.gps_wake_deadline_ms});

  auto input_config = _board.input_config();
  input_config.suppress_button_wake = handoff.suppress_wake_press;
  auto *input_service = new InputService(*touch, _board.gpio_hal(), event_queue, input_config);

  auto *accel_service = new AccelService(_board.new_accel_sensor(), _board.gpio_hal(), event_queue,
                                         {.pin_int = _board.accel_interrupt_pin()});

  PowerService &pwr = _board.power();

  auto *ui_manager = new UIManager({
      .firmware_version = firmware_version,
      .serial_number = serial.c_str(),
      .capabilities = _board.capabilities(),
  });

  // Seed UI state after the early splash paint. Orchestrator opens the guide
  // during init for fresh devices; onboarded devices wait for a measurement.
  if (boot_splash_requested) {
    ui_manager->show_info(splash_text);
  }

  // --- OtaService (borrows the shared server + PowerService; owns the writer) ---
  auto *ota_service = new OtaService(_board.ble_server(), pwr,
                                     {
                                         .serial_number = serial.c_str(),
                                         .firmware_version = firmware_version,
                                         .http_domain = OTA_HTTP_DOMAIN,
                                     });

  // --- CloudService (inert until start()) ---
  auto *cloud_service = new CloudService(
      event_queue, {_board.ag_client(), *wifi_service, *ota_service}, CloudService::Config{});

  // Boot animation — runs after the splash refresh is scheduled so the screen
  // can update in parallel with the chime/LED.
  if (cause == WakeCause::PowerOn && !handoff.tracking_restart) {
    if (!settings.onboarding_done) {
      // Fresh unit defaults buzzer + back LED off; force a one-time synced
      // chime + LED welcome, then restore the persisted settings.
      buzzer.set_enabled(true);
      play_synced(buzzer, led, MelodySelect::Chime);
      buzzer.set_enabled(settings.buzzer_enabled);
      led.back_set_brightness(settings.back_led_brightness);
    } else {
      led.back_set_brightness(settings.back_led_brightness);
      led.back_animate(BackAnimation::Boot);
      buzzer.play(PATTERN_BOOT, PATTERN_BOOT_COUNT);
      if (settings.buzzer_enabled || settings.back_led_brightness != LedBrightness::Off) {
        // Allow the melody and LED chase to progress before radio startup.
        RTOS::delay_ms(BOOT_FEEDBACK_DELAY_MS);
      }
    }
  }

  // --- Start producer tasks ---
  sensor_producer->start();
  input_service->start();
  if (!accel_service->start()) {
    AG_LOGW(TAG, "accelerometer worker not started");
  }

  // --- Orchestrator ---
  Orchestrator::Services services = {
      .sensor_producer = *sensor_producer,
      .gps_service = *gps_service,
      .input_service = *input_service,
      .display_service = disp,
      .led_service = led,
      .buzzer_service = buzzer,
      .storage_service = stor,
      .power_service = pwr,
      .ui_manager = *ui_manager,
      .ble_service = *ble_service,
      .wifi = *wifi_service,
      .cloud = *cloud_service,
      .local_api = *local_api_service,
      .serial_command = *serial_command_service,
      .board = _board,
      .ota = *ota_service,
      .accel_service = *accel_service,
  };

  auto *orchestrator =
      new Orchestrator(event_queue, services, settings, _board.config_store(), serial.c_str());
  orchestrator->init(cause, handoff);
  log_heap(TAG, "boot:interactive:before-run");
  orchestrator->run(); // Never returns.
}

// ===========================================================================
// Pure utility functions
// ===========================================================================

BootPath select_boot_path(WakeCause cause, const RtcAppState &state, bool charging_only_eligible) {
  if (charging_only_eligible || state.has_flag(RtcAppFlag::ChargingOnlyRequested)) {
    return BootPath::ChargingOnly;
  }
  if (cause == WakeCause::Timer) {
    if (PowerService::is_fast_path_wake(cause, state)) {
      return BootPath::FastPath;
    }
  }
  if (cause == WakeCause::Button) {
    return BootPath::ButtonWake;
  }
  return BootPath::Interactive;
}

bool is_gps_active_at_boot(const GoSettings &settings, const RtcAppState &) {
  return GoRuntimePolicy{settings}.gps_active();
}

MeasuresAGo measures_to_ago(const Measures &m) {
  MeasuresAGo ago{};
  ago.temp_hum_a = m.temp_hum_a;
  ago.pm_a = m.pm_a;
  ago.co2 = m.co2;
  ago.tvoc_nox = m.tvoc_nox;
  ago.power = m.power;
  ago.pressure = m.pressure;
  return ago;
}

DisplayValues build_fast_path_display(const MeasuresAGo &measures, const PowerSnapshot &bms,
                                      const GoSettings &settings, bool wifi_fallback,
                                      int64_t utc_seconds) {
  const MeasuresAGo corrected = apply_measurement_corrections(
      measures, effective_measurement_corrections(settings, TrackingState::Idle, wifi_fallback));
  DisplayValues v{};

  if (corrected.co2.is_valid()) {
    v.home.readings.co2_ppm = corrected.co2.co2;
  }
  if (corrected.pm_a.is_pm_25_valid()) {
    v.home.readings.pm25_ugm3 = corrected.pm_a.pm_25;
  }
  if (corrected.temp_hum_a.is_temp_valid()) {
    v.home.readings.temperature_c = corrected.temp_hum_a.temperature;
  }
  if (corrected.temp_hum_a.is_hum_valid()) {
    v.home.readings.humidity_pct = corrected.temp_hum_a.humidity;
  }
  if (corrected.tvoc_nox.is_tvoc_index_valid()) {
    v.home.readings.tvoc_index = corrected.tvoc_nox.tvoc_index;
  }
  if (corrected.tvoc_nox.is_nox_index_valid()) {
    v.home.readings.nox_index = corrected.tvoc_nox.nox_index;
  }
  if (corrected.pressure.is_pressure_valid()) {
    v.home.readings.pressure_hpa = corrected.pressure.pressure;
  }
  if (corrected.pressure.is_altitude_valid()) {
    v.home.readings.altitude_m = corrected.pressure.altitude;
  }

  if (bms.battery_percentage >= 0.0f) {
    v.header.battery.pct = static_cast<uint8_t>(bms.battery_percentage);
  }
  v.header.battery.is_charging = is_bms_charging(bms.charging_status);
  v.header.battery.is_plugged_in =
      bms_power_source_has_external_input(bms.charger_status.power_source);

  v.header.locked = true;
  v.header.datetime_valid = is_utc_time_valid(utc_seconds);
  v.header.logging_active = settings.log_measurements;
  v.screen = Screen::Home;

  v.preferences.use_fahrenheit = settings.use_fahrenheit;
  v.preferences.use_feet = settings.use_feet;
  v.preferences.pm_use_usaqi = settings.pm_use_usaqi;
  v.home.pinned_chart = settings.pinned_chart;
  v.home.show_temp_hum = display_temp_hum_for_interval(settings.active_measure_interval_seconds());
  v.home.display_off = false;

  return v;
}

DisplayValues build_boot_splash_values(LockState lock_state) {
  DisplayValues v{};
  v.screen = Screen::Info;
  v.info_text = BOOT_SPLASH_TEXT;
  v.header.locked = lock_state == LockState::Locked;
  v.home.display_off = false;
  return v;
}

DisplayValues build_wake_values(const RtcDisplaySnapshot &snapshot, bool snapshot_valid,
                                int64_t utc_seconds) {
  DisplayValues v{};

  if (snapshot_valid) {
    v.home.readings.co2_ppm = snapshot.co2_ppm;
    v.home.readings.pm25_ugm3 = snapshot.pm25_ugm3;
    v.home.readings.temperature_c = snapshot.temperature_c;
    v.home.readings.humidity_pct = snapshot.humidity_pct;
    v.home.readings.tvoc_index = snapshot.tvoc_index;
    v.home.readings.nox_index = snapshot.nox_index;
    v.home.readings.pressure_hpa = snapshot.pressure_hpa;
    v.home.readings.altitude_m = snapshot.altitude_m;
    v.header.battery.pct = snapshot.battery_pct;
    v.header.battery.is_charging = snapshot.is_battery_charging;
    v.header.battery.is_plugged_in = snapshot.is_plugged_in;
    v.header.connectivity.gps_enabled = snapshot.gps_enabled;
    v.header.connectivity.gps_fix = snapshot.gps_fix;
    v.header.tracking_state = snapshot.tracking_state;
    v.header.logging_active =
        snapshot.logging_active && snapshot.tracking_state == TrackingState::Idle;
    v.header.connectivity.ble_enabled = snapshot.ble_enabled;
    v.preferences.use_fahrenheit = snapshot.use_fahrenheit;
    v.preferences.use_feet = snapshot.use_feet;
    v.preferences.pm_use_usaqi = snapshot.pm_use_usaqi;
    v.home.show_temp_hum = snapshot.show_temp_hum;
    v.home.pinned_chart = snapshot.pinned_chart;
  }

  v.screen = Screen::Home;
  v.header.locked = false;
  v.header.datetime_valid = is_utc_time_valid(utc_seconds);
  v.home.display_off = false;
  v.snackbar_text = "Unlocked";

  return v;
}

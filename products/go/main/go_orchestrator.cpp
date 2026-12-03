/**
 * AirGradient Go — Orchestrator implementation
 *
 * Central event loop, event dispatch, timer management, state transitions,
 * display updates, and sleep cycle management.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "go_orchestrator.h"
#include "gps/gps_power_policy.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <utility>

#include "ag_log.h"
#include "common.h"
#include "go_ble_protocol.h"
#include "go_board.h"
#include "go_local_api.h"
#include "go_melody.h"
#include "go_melody_sync.h"
#include "go_power.h"
#include "go_runtime_policy.h"
#include "go_tracking_session.h"
#include "go_type_helpers.hpp"
#include "rtos.h"
#include "services/ag_client.h"

static constexpr const char *TAG = "Orchestrator";

static constexpr uint32_t BLE_CONNECTION_WINDOW_MS = 60000;
static constexpr uint32_t BLE_IDLE_TIMEOUT_MS = 60000;
static constexpr uint32_t CONNECTIVITY_HANDOFF_DELAY_MS = 3000;
static constexpr uint32_t BLE_RELEASE_DRAIN_MS = 200;
static constexpr uint32_t CONNECTIVITY_RETRY_MS = 1000;
static constexpr uint32_t CONNECTIVITY_POLL_MS = 50;

static constexpr uint32_t MAX_SHAKE_EVENT_AGE_MS = 500;

// BLE is_ble_active() start-edge poll cadence (2 s), gated on an
// authenticated client or a still-latched is_ble_active().
static constexpr uint32_t OTA_BLE_POLL_INTERVAL_MS = 2000;

static void log_sensor_snapshot(const MeasuresAGo &d) {
  AG_LOGI(TAG,
          "MeasuresAGo:\n"
          "temperature: %.2f\n"
          "humidity: %.2f\n"
          "pm_01: %.1f\n"
          "pm_25: %.1f\n"
          "pm_10: %.1f\n"
          "pm_05_pc: %.0f\n"
          "pm_01_pc: %.0f\n"
          "pm_25_pc: %.0f\n"
          "pm_10_pc: %.0f\n"
          "co2: %d\n"
          "tvoc_index: %d\n"
          "tvoc_raw: %d\n"
          "nox_index: %d\n"
          "nox_raw: %d\n"
          "battery_voltage: %.2f\n"
          "charging_voltage: %.2f\n"
          "pressure: %.1f\n"
          "altitude: %.1f",
          static_cast<double>(d.temp_hum_a.temperature), static_cast<double>(d.temp_hum_a.humidity),
          static_cast<double>(d.pm_a.pm_01), static_cast<double>(d.pm_a.pm_25),
          static_cast<double>(d.pm_a.pm_10), static_cast<double>(d.pm_a.pm_05_pc),
          static_cast<double>(d.pm_a.pm_01_pc), static_cast<double>(d.pm_a.pm_25_pc),
          static_cast<double>(d.pm_a.pm_10_pc), d.co2.co2, d.tvoc_nox.tvoc_index,
          d.tvoc_nox.tvoc_raw, d.tvoc_nox.nox_index, d.tvoc_nox.nox_raw,
          static_cast<double>(d.power.battery_voltage),
          static_cast<double>(d.power.charging_voltage), static_cast<double>(d.pressure.pressure),
          static_cast<double>(d.pressure.altitude));
}

// Map a shutdown (ship-mode) reason to the BLE disconnect reason.
static BleDiscReason disc_reason_for_shutdown(ShipModeRequest reason) {
  switch (reason) {
  case ShipModeRequest::OverTemperature:
  case ShipModeRequest::UnderTemperature:
    return BleDiscReason::Overheat;
  case ShipModeRequest::OverDischarge:
    return BleDiscReason::LowBatt;
  case ShipModeRequest::None:
  default:
    return BleDiscReason::User;
  }
}

static bool merge_config_update(const GoConfigUpdate &update, GoConfigSource source,
                                GoSettings &candidate, BoardCapabilities capabilities) {
  bool has_update = false;

  if (has_go_config_field(update.update_mask, GoConfigField::PmStandard)) {
    candidate.pm_use_usaqi = update.pm_use_usaqi;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::TemperatureUnit)) {
    candidate.use_fahrenheit = update.use_fahrenheit;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::AltitudeUnit)) {
    candidate.use_feet = update.use_feet;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::PinnedChart)) {
    candidate.pinned_chart = update.pinned_chart;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::TrackingInterval)) {
    candidate.tracking_interval_seconds = update.tracking_interval_seconds;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::LogMeasurements)) {
    candidate.log_measurements = update.log_measurements;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::IdleInterval)) {
    candidate.idle_interval_seconds = update.idle_interval_seconds;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::GpsMode)) {
    candidate.gps_mode = update.gps_mode;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::BackLedBrightness)) {
    candidate.back_led_brightness = update.back_led_brightness;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::BackLedIndicator)) {
    candidate.back_led_indicator = update.back_led_indicator;
    has_update = true;
  }
  if (capabilities.supports(BoardFeature::TouchLed) &&
      has_go_config_field(update.update_mask, GoConfigField::TouchLedIntensity)) {
    candidate.touch_led_intensity = update.touch_led_intensity;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::BuzzerEnabled)) {
    candidate.buzzer_enabled = update.buzzer_enabled;
    has_update = true;
  }
  // Cloud Fetch intentionally does not own connectivity or source-control
  // policy. These fields are Local Server settings only.
  if (source != GoConfigSource::CloudFetch &&
      has_go_config_field(update.update_mask, GoConfigField::CloudConnection)) {
    candidate.disable_cloud = update.disable_cloud;
    has_update = true;
  }
  if (source != GoConfigSource::CloudFetch &&
      has_go_config_field(update.update_mask, GoConfigField::ConfigurationControl)) {
    candidate.configuration_control = update.configuration_control;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::Co2AbcDays)) {
    candidate.co2_abc_days = update.co2_abc_days;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::TvocLearningOffset)) {
    candidate.tvoc_learning_offset = update.tvoc_learning_offset;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::NoxLearningOffset)) {
    candidate.nox_learning_offset = update.nox_learning_offset;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::Pm25Correction)) {
    candidate.corrections.pm25 = update.corrections.pm25;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::TemperatureCorrection)) {
    candidate.corrections.temperature = update.corrections.temperature;
    has_update = true;
  }
  if (has_go_config_field(update.update_mask, GoConfigField::HumidityCorrection)) {
    candidate.corrections.humidity = update.corrections.humidity;
    has_update = true;
  }

  return has_update;
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

Orchestrator::Orchestrator(RtosQueueHandle event_queue, const Services &services,
                           GoSettings settings, ConfigStore &config_store, const char *serial)
    : _event_queue(event_queue), _svc(services), _capabilities(services.board.capabilities()),
      _settings(std::move(settings)), _config_store(config_store), _serial(serial), _raw_measures(),
      _corrected_measures() {}

// ---------------------------------------------------------------------------
// Boot initialization
// ---------------------------------------------------------------------------

void Orchestrator::init(WakeCause cause, const BootHandoff &handoff) {
  _connectivity = ConnectivityState::Uninitialized;
  AG_LOGI(TAG,
          "init: wake_cause=%d display_painted=%d measurement_done=%d "
          "lock=%d",
          static_cast<int>(cause), static_cast<int>(handoff.display_painted),
          static_cast<int>(handoff.measurement_completed),
          static_cast<int>(handoff.initial_lock_state));

  // A reboot never resumes a tracking session; stored records remain intact.
  _tracking_stop_ms = 0;
  _tracking_timing = {};
  _tracking_state = TrackingState::Idle;
  _tracking_session_id = 0;
  _behavior = Behavior::Idle;
  _gps_enabled = _settings.gps_mode != GpsMode::AlwaysOff;

  if (cause == WakeCause::PowerOn) {
    _svc.storage_service.finish_measurements();
  } else if (_settings.log_measurements) {
    const auto retained = load_rtc_app_state();
    const uint32_t sequence = retained.measurement_log_sequence;
    if (sequence != 0 && !_svc.storage_service.resume_measurements(sequence)) {
      AG_LOGE(TAG, "measurement log resume failed");
    }
  }

  // Interactive startup allows a fresh Wi-Fi window regardless of wake cause.
  _wifi_fallback = false;
  _wifi_setup_pending = cause == WakeCause::PowerOn && !handoff.tracking_restart &&
                        _settings.wifi_enabled && !_svc.wifi.has_saved_networks();

  // --- Apply initial lock state ---
  if (handoff.initial_lock_state == LockState::Unlocked) {
    if (handoff.tracking_restart) {
      _lock_state = LockState::Unlocked;
      _last_input_ms = static_cast<uint32_t>(RTOS::get_time_ms());
    } else if (handoff.display_painted) {
      // Display already shows unlocked UI — set state directly.
      // Do NOT call unlock() which would trigger update_display().
      _lock_state = LockState::Unlocked;
      _last_input_ms = static_cast<uint32_t>(RTOS::get_time_ms());
      _svc.ui_manager.show_snackbar("Unlocked");
      uint32_t now_ms = static_cast<uint32_t>(RTOS::get_time_ms());
      _svc.ui_manager.mark_snackbar_submitted(now_ms);
      _display_has_snackbar = true;
      _snackbar_refresh_deadline_ms = now_ms + SNACKBAR_DURATION_MS + SNACKBAR_CLEAR_GRACE_MS;
    } else {
      // Display not yet showing unlocked UI — unlock triggers
      // update_display() which will paint the unlocked frame.
      unlock();
    }
  }

  // --- Seed cached measures from boot ---
  // Fresh fast-path measurements take priority over retained history.
  bool has_raw_measures = handoff.fast_path_measures != nullptr;
  if (handoff.fast_path_measures != nullptr) {
    _raw_measures = *handoff.fast_path_measures;
    _svc.cloud.update_measures_snapshot(_raw_measures);
  } else if (cause == WakeCause::Button) {
    has_raw_measures = _svc.storage_service.read_latest_cached_measurement(_raw_measures);
  }
  if (has_raw_measures) {
    _corrected_measures = apply_measurement_corrections(
        _raw_measures,
        effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback));
  } else if (handoff.display_snapshot != nullptr) {
    // The RTC snapshot contains presentation values, so it can seed the
    // corrected display view but must never become authoritative raw data.
    _corrected_measures.co2.co2 = handoff.display_snapshot->co2_ppm;
    _corrected_measures.pm_a.pm_25 = handoff.display_snapshot->pm25_ugm3;
    _corrected_measures.temp_hum_a.temperature = handoff.display_snapshot->temperature_c;
    _corrected_measures.temp_hum_a.humidity = handoff.display_snapshot->humidity_pct;
    _corrected_measures.tvoc_nox.tvoc_index = handoff.display_snapshot->tvoc_index;
    _corrected_measures.tvoc_nox.nox_index = handoff.display_snapshot->nox_index;
    _corrected_measures.pressure.pressure = handoff.display_snapshot->pressure_hpa;
    _corrected_measures.pressure.altitude = handoff.display_snapshot->altitude_m;
  }

  // --- Mark first measurement done if boot already measured ---
  if (handoff.measurement_completed) {
    _first_measurement_done = true;
  }

  if (handoff.tracking_restart) {
    // Consume intent before starting: ordinary reboots must never resume a session.
    TrackingStartSnapshot snapshot{};
    if (pending_tracking_snapshot(_config_store, snapshot)) {
      // Saved presentation values are not fresh sensor data.
      _corrected_measures.co2.co2 = snapshot.co2_ppm;
      _corrected_measures.pm_a.pm_25 = snapshot.pm25_ugm3;
      _corrected_measures.temp_hum_a.temperature = snapshot.temperature_c;
      _corrected_measures.temp_hum_a.humidity = snapshot.humidity_pct;
      _corrected_measures.tvoc_nox.tvoc_index = snapshot.tvoc_index;
      _corrected_measures.tvoc_nox.nox_index = snapshot.nox_index;
      _corrected_measures.pressure.pressure = snapshot.pressure_hpa;
      _corrected_measures.pressure.altitude = snapshot.altitude_m;
    }
    if (save_pending_tracking_start(_config_store, false)) {
      (void)begin_tracking_session(snapshot.duration_minutes);
    } else {
      AG_LOGE(TAG, "Unable to consume pending tracking start");
      _svc.ui_manager.show_snackbar("Tracking start could not be saved");
    }
  }

  // Cold-boot splash gate: run_interactive seeds UIManager via show_info()
  // before this point, so detect the splash from the current screen rather
  // than handoff.display_painted (already flipped to true).
  if (!handoff.measurement_completed && handoff.fast_path_measures == nullptr &&
      _svc.ui_manager.current_screen() == Screen::Info) {
    _boot_splash_active = true;
  }

  _svc.ui_manager.sync_tracking_state(_tracking_state);

  // Load wake brightness without rendering over the controller's retained output.
  if (cause == WakeCause::PowerOn) {
    _svc.led_service.back_set_brightness(_settings.back_led_brightness);
  } else {
    _svc.led_service.back_restore_brightness(_settings.back_led_brightness);
  }
  _svc.led_service.touch_set_intensity(_settings.touch_led_intensity);

  // --- Common tail ---
  _svc.ui_manager.sync_settings(_settings);

  if (!handoff.measurement_completed) {
    // Boot warmup runs before the producer consumes this notification.
    start_measurement(MeasurementOrigin::Scheduled);
  }

  _latest_power =
      _svc.power_service.poll_bms(_first_measurement_done && !_raw_measures.pm_a.is_pm_25_valid());
  if (_latest_power.ship_mode_request == ShipModeRequest::OverTemperature ||
      _latest_power.ship_mode_request == ShipModeRequest::UnderTemperature) {
    shutdown(_latest_power.ship_mode_request);
    return;
  }

  uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  _last_measurement_ms = handoff.measurement_completed ? handoff.measurement_started_ms : now;
  _last_bms_poll_ms = now;
  _last_bms_status_poll_ms = now;
  _last_ext_wdt_ms = now;
  if (handoff.initial_lock_state != LockState::Unlocked || !handoff.display_painted) {
    _last_input_ms = now;
  }

  publish_local_snapshots();
  publish_local_wifi_snapshot();

  if (is_gps_active() || _settings.onboarding_done) {
    const uint32_t initial_gps_sleep_ms = is_gps_active() ? 0 : gps_sleep_interval_ms();
    if (!_svc.gps_service.start(initial_gps_sleep_ms)) {
      AG_LOGE(TAG, "Failed to start GPS task");
    }
  }

  // The first-use guide needs no readings. Open it once initialization is
  // complete, while the sensor producer warms up. An active Wi-Fi setup
  // session owns its screen and must keep it.
  if (_boot_splash_active && !_settings.onboarding_done && !_setup_session_active &&
      _svc.ui_manager.current_screen() == Screen::Info) {
    _boot_splash_active = false;
    begin_session_if_needed(); // Silent unlock; sensors and BLE keep running.
    _svc.ui_manager.show_getting_started(/*from_boot=*/true);
    AG_LOGI(TAG, "first-boot guide ready; first measurement pending");
    update_display(/*wait=*/true);
  }
  _ble_window = BleWindow::Closed;
  if (_connectivity == ConnectivityState::Uninitialized) {
    _connectivity = ConnectivityState::Off;
  }
  if (handoff.wifi_state == BootWifiState::NetworkFound) {
    reconcile_connectivity(handoff.wifi_ssid);
  }
  reconcile_runtime(false);
  if (handoff.tracking_restart) {
    // Show the started session and saved readings without waiting for sensor warmup.
    update_display(/*wait=*/true);
  }
}

// ---------------------------------------------------------------------------
// Main event loop
// ---------------------------------------------------------------------------

void Orchestrator::run() {
  AG_LOGI(TAG, "run: entering main event loop");

  while (true) {
    // Sleep check: enter sleep when locked and first measurement is done
    if (_lock_state == LockState::Locked && _first_measurement_done) {
      try_enter_sleep(); // Returns only when sleep conditions are not met
    }

    uint32_t timeout = compute_queue_timeout_ms();
    Event evt{};
    if (RTOS::queue_receive(_event_queue, &evt, timeout)) {
      dispatch(evt);
    }

    check_timers();
  }
}

// ---------------------------------------------------------------------------
// Timer management
// ---------------------------------------------------------------------------

bool Orchestrator::auto_lock_allowed() const {
  return _lock_state == LockState::Unlocked && _settings.auto_lock_seconds > 0 &&
         !_setup_session_active && !_svc.ui_manager.is_focus_screen() &&
         !_svc.ui_manager.is_hardware_test_screen() &&
         _svc.ui_manager.current_screen() != Screen::TrackingStatus;
}

bool Orchestrator::tracking_status_refresh_allowed() const {
  return _svc.ui_manager.current_screen() == Screen::TrackingStatus &&
         _lock_state == LockState::Unlocked && tracking_session_active(_tracking_state);
}

void Orchestrator::sync_tracking_status_lifecycle() {
  const bool visible = _svc.ui_manager.current_screen() == Screen::TrackingStatus;
  const bool entered = visible && !_tracking_status_was_visible;
  if (_tracking_status_was_visible && !visible) {
    _last_input_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  }
  _tracking_status_was_visible = visible;

  if (!tracking_status_refresh_allowed()) {
    _tracking_status_refresh_armed = false;
  } else if (entered) {
    _tracking_status_refresh_deadline_ms =
        static_cast<uint32_t>(RTOS::get_time_ms()) + TRACKING_STATUS_REFRESH_INTERVAL_MS;
    _tracking_status_refresh_armed = true;
  }
}

void Orchestrator::refresh_tracking_status() {
  // Late timer handlers (for example OTA) can replace the page.
  sync_tracking_status_lifecycle();
  if (!_tracking_status_refresh_armed) {
    return;
  }
  const uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  if (static_cast<int32_t>(_tracking_status_refresh_deadline_ms - now) > 0) {
    return;
  }

  const bool accepted = update_display(/*wait=*/false);
  _tracking_status_refresh_deadline_ms =
      static_cast<uint32_t>(RTOS::get_time_ms()) +
      (accepted ? TRACKING_STATUS_REFRESH_INTERVAL_MS : TRACKING_STATUS_REFRESH_RETRY_MS);
}

uint32_t Orchestrator::compute_queue_timeout_ms() const {
  uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  uint32_t next = UINT32_MAX;
  const auto until = [now](uint32_t deadline) {
    return static_cast<int32_t>(deadline - now) <= 0 ? 0u : deadline - now;
  };

  if (_tracking_stop_ms != 0) {
    const uint64_t elapsed_now = RTOS::get_retained_time_ms();
    const uint64_t remaining =
        _tracking_stop_ms > elapsed_now ? _tracking_stop_ms - elapsed_now : 0;
    next = std::min(next, static_cast<uint32_t>(remaining));
  }

  // Sensor measurement + BMS deadlines are paused while sensitive services
  // are paused (Provisioning / ProvisioningConfirm).  Their _last_*_ms
  // values stay frozen and are rebased to "now" on resume so the next
  // deadline lands a full interval into the future, not back-to-back to
  // catch up on missed cycles.
  uint32_t interval_ms =
      static_cast<uint32_t>(_settings.active_measure_interval_seconds(_tracking_state)) * 1000;
  if (!_provisioning_sensitive_services_paused) {
    // Sensor timer deadline
    if (!_measurement_pending && _pm_state == PmState::Ready) {
      uint32_t deadline = _last_measurement_ms + interval_ms;
      uint32_t remaining = until(deadline);
      next = std::min(next, remaining);
    }

    // BMS full-telemetry deadline
    uint32_t bms_remaining = until((_last_bms_poll_ms + BMS_POLL_INTERVAL_MS));
    next = std::min(next, bms_remaining);

    // BMS fast charging-status deadline
    uint32_t bms_status_remaining = until((_last_bms_status_poll_ms + BMS_STATUS_POLL_INTERVAL_MS));
    next = std::min(next, bms_status_remaining);
  }

  // Inactivity scheduling and execution share the same eligibility policy.
  if (auto_lock_allowed()) {
    uint32_t inact_interval = static_cast<uint32_t>(_settings.auto_lock_seconds) * 1000;
    uint32_t inact_remaining = until((_last_input_ms + inact_interval));
    next = std::min(next, inact_remaining);
  }

  // While the MCU is awake, an asleep PM sensor keeps its preparation deadline
  // even when policy permits MCU sleep. Deep sleep hands preparation to boot.
  if (_pm_state == PmState::Asleep && !_provisioning_sensitive_services_paused) {
    uint32_t measure_deadline = _last_measurement_ms + interval_ms;
    uint32_t prepare_deadline = measure_deadline - CONFIG_SENSOR_WARMUP_DURATION_MS;
    uint32_t pm_remaining = until(prepare_deadline);
    next = std::min(next, pm_remaining);
  }

  // Snackbar refresh deadline — moot during a setup session because
  // snackbars are suppressed on session screens, but explicitly skipped
  // here too so the orchestrator does not wake just to clear a no-op.
  if (_snackbar_refresh_deadline_ms != 0 && !_provisioning_sensitive_services_paused) {
    uint32_t sb_remaining = until(_snackbar_refresh_deadline_ms);
    next = std::min(next, sb_remaining);
  }

  // External watchdog deadline — always a candidate (ext WDT is never
  // suppressed during a session, per spec).  Without this, the gated
  // session path can leave `next == UINT32_MAX`, which the overdue clamp
  // below misinterprets as 0 and busy-spins the main loop, starving the
  // IDLE task and tripping the task WDT (~5 s).
  uint32_t ext_wdt_remaining = until((_last_ext_wdt_ms + EXT_WDT_INTERVAL_MS));
  next = std::min(next, ext_wdt_remaining);

  // Accelerometer test poll deadline (only while its live screen is open).
  if (_svc.ui_manager.current_screen() == Screen::AccelTest) {
    uint32_t accel_remaining = until((_last_accel_poll_ms + ACCEL_TEST_POLL_INTERVAL_MS));
    next = std::min(next, accel_remaining);
  }

  if (_connectivity != ConnectivityState::Uninitialized) {
    if (!wifi_cleanup_pending() &&
        (_ble_window == BleWindow::Pending || _svc.ble_service.is_connected())) {
      next = std::min(next, CONNECTIVITY_POLL_MS);
    }
    if (_ble_window == BleWindow::Open) {
      next = std::min(next, until(_ble_window_deadline_ms));
    }
    if (connectivity_timer_active()) {
      next = std::min(next, until(_connectivity_deadline_ms));
    }
  }

  // Wi-Fi initial-connect / fallback deadline
  uint32_t wifi_deadline = _svc.wifi.next_deadline_ms();
  if (wifi_deadline != 0) {
    next = std::min(next, until(wifi_deadline));
  }

  if (_local_api_activation_retry_deadline_ms != 0) {
    next = std::min(next, until(_local_api_activation_retry_deadline_ms));
  }

  // Wi-Fi checks are scheduled by cloud. Only BLE start-edge polling lives here.
  if (_svc.ble_service.is_initialized() &&
      (_svc.ble_service.is_authenticated() || _svc.ota.is_ble_active())) {
    const uint32_t ota_remaining = until((_last_ota_check_ms + OTA_BLE_POLL_INTERVAL_MS));
    next = std::min(next, ota_remaining);
  }

  if (_tracking_status_refresh_armed && tracking_status_refresh_allowed()) {
    const int32_t remaining = static_cast<int32_t>(_tracking_status_refresh_deadline_ms - now);
    // Clamp this candidate before min() so an overdue refresh cannot be hidden.
    next = std::min(next, remaining <= 0 ? 0u : static_cast<uint32_t>(remaining));
  }

  if (_display_feedback_pending && _svc.ui_manager.current_screen() == Screen::Home &&
      background_display_update_allowed()) {
    const int32_t remaining = static_cast<int32_t>(_display_feedback_retry_ms - now);
    next = std::min(next, remaining <= 0 ? 0u : static_cast<uint32_t>(remaining));
  }

  // If any deadline already passed, the unsigned subtraction yields a large
  // number — clamp to 0 so check_timers() fires immediately.
  if (next > MAX_REASONABLE_TIMEOUT_MS) {
    next = 0;
  }

  return next;
}

bool Orchestrator::ble_idle_timeout_allowed() const {
  return _svc.ble_service.is_initialized() && _svc.ble_service.is_connected() &&
         _lock_state == LockState::Locked && !tracking_session_active(_tracking_state) &&
         !_svc.ble_service.export_active() && !_co2_calibration_pending && !_setup_session_active &&
         !_svc.wifi.is_provisioning() && !_svc.ota.is_ble_active() && !_ota_committed &&
         !_shutting_down && !_manufacturing_mode && !_provisioning_sensitive_services_paused &&
         _connectivity == ConnectivityState::Ble;
}

void Orchestrator::reset_ble_idle_timer() {
  const uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  // Reserve zero for inactive, including when a reset lands exactly on clock rollover.
  _ble_idle_since_ms = std::max(now, uint32_t{1});
}

void Orchestrator::check_ble_idle_timeout() {
  if (!ble_idle_timeout_allowed()) {
    _ble_idle_since_ms = 0;
    return;
  }
  if (_svc.ble_service.has_pending_writes() || _svc.wifi.has_pending_ble_provisioning_request()) {
    return; // Wait for dispatch() to consume the pending request.
  }
  if (_ble_idle_since_ms == 0) {
    reset_ble_idle_timer();
    return;
  }
  const uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  if (static_cast<int32_t>(now - _ble_idle_since_ms) >= static_cast<int32_t>(BLE_IDLE_TIMEOUT_MS)) {
    AG_LOGI(TAG, "BLE idle timeout: releasing connection");
    _ble_window = BleWindow::Closed;
    stop_ble();
    _connectivity = ConnectivityState::Off;
    // Teardown suppresses disconnect callbacks; submit the new icon state here.
    request_background_display_update(/*wait=*/true);
  }
}

void Orchestrator::check_timers() {
  uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());

  uint32_t interval =
      static_cast<uint32_t>(_settings.active_measure_interval_seconds(_tracking_state)) * 1000;

  // The following timers are all skipped while sensitive services are
  // paused (Provisioning / ProvisioningConfirm).  Skipping the firing
  // branch — and not the read of _last_*_ms — means the deadline
  // effectively freezes; rebase_periodic_clocks() rolls _last_*_ms
  // forward on session leave so we don't fire back-to-back catch-up.
  if (!_provisioning_sensitive_services_paused) {
    // --- PM pre-wake timer (fires warmup_duration before next measurement) ---
    if (_pm_state == PmState::Asleep) {
      uint32_t measure_deadline = _last_measurement_ms + interval;
      uint32_t prepare_deadline = measure_deadline - CONFIG_SENSOR_WARMUP_DURATION_MS;
      if ((now - prepare_deadline) < MAX_REASONABLE_TIMEOUT_MS) {
        AG_LOGI(TAG, "PM pre-wake: powering on and requesting prepare");
        prepare_pm();
      }
    }

    // --- Sensor timer (single) ---
    if ((now - _last_measurement_ms) >= interval && !_measurement_pending &&
        _pm_state == PmState::Ready) {
      start_measurement(MeasurementOrigin::Scheduled);
      _last_measurement_ms = now;
    }

    // --- BMS full telemetry timer ---
    if ((now - _last_bms_poll_ms) >= BMS_POLL_INTERVAL_MS) {
      on_bms_timer();
    }

    // --- BMS fast charging-status timer (between full polls) ---
    if ((now - _last_bms_status_poll_ms) >= BMS_STATUS_POLL_INTERVAL_MS) {
      on_bms_status_timer();
    }

    // --- Snackbar refresh timer ---
    // Snackbars are suppressed on session screens, so this is a no-op
    // there in any case; the explicit gate avoids spurious wake-ups.
    if (_snackbar_refresh_deadline_ms != 0 &&
        (now - _snackbar_refresh_deadline_ms) < MAX_REASONABLE_TIMEOUT_MS) {
      _snackbar_refresh_deadline_ms = 0;
      if (_svc.ui_manager.clear_expired_snackbar(now) && _display_has_snackbar) {
        request_background_display_update();
      }
    }
  }

  // --- External watchdog timer (never suppressed — must keep running
  // during the session or the device reboots mid-setup) ---
  if ((now - _last_ext_wdt_ms) >= EXT_WDT_INTERVAL_MS) {
    _svc.power_service.reset_ext_watchdog();
    _last_ext_wdt_ms = now;
  }

  // --- Tracking duration timer ---
  check_tracking_deadline();

  // Observe page exits before applying inactivity, including a remote Stop.
  if (_tracking_status_was_visible || _svc.ui_manager.current_screen() == Screen::TrackingStatus) {
    sync_tracking_status_lifecycle();
  }

  // --- Auto-lock timer ---
  if (auto_lock_allowed()) {
    uint32_t inact_interval = static_cast<uint32_t>(_settings.auto_lock_seconds) * 1000;
    const uint32_t inactivity_now = static_cast<uint32_t>(RTOS::get_time_ms());
    if ((inactivity_now - _last_input_ms) >= inact_interval) {
      on_inactivity_timeout();
    }
  }

  // --- Accelerometer test poll (live X/Y/Z refresh while its screen is open) ---
  if (_svc.ui_manager.current_screen() == Screen::AccelTest &&
      (now - _last_accel_poll_ms) >= ACCEL_TEST_POLL_INTERVAL_MS) {
    _last_accel_poll_ms = now;
    poll_accel_test();
  }

  check_ble_idle_timeout();
  reconcile_connectivity();

  // --- Wi-Fi service tick (clears expired deadline / fires synthetic disco) ---
  _svc.wifi.tick(now);

  if (_local_api_activation_retry_deadline_ms != 0 &&
      (now - _local_api_activation_retry_deadline_ms) < MAX_REASONABLE_TIMEOUT_MS) {
    _local_api_activation_retry_deadline_ms = 0;
    (void)activate_local_endpoint();
  }

  // BLE transfers still run synchronously from their start-edge poll.
  if (_svc.ble_service.is_initialized() &&
      (_svc.ble_service.is_authenticated() || _svc.ota.is_ble_active())) {
    if ((now - _last_ota_check_ms) >= OTA_BLE_POLL_INTERVAL_MS) {
      _last_ota_check_ms = now;
      if (_svc.ota.is_ble_active() && tracking_session_active(_tracking_state)) {
        // Ignore OTA while Recording or Paused, without interrupting tracking.
        _svc.ota.discard_ble_start();
      } else if (_svc.ota.is_ble_active()) {
        // Latched START is a committed transfer — quiesce + paint up front.
        _ota_committed = false;
        enter_ota();
        paint_updating_firmware();
        _ota_committed = true;
        finish_ota(_svc.ota.run_ble());
        reset_ble_idle_timer();
      }
    }
  }

  if (_tracking_status_refresh_armed) {
    refresh_tracking_status();
  }

  if (_display_feedback_pending && _svc.ui_manager.current_screen() == Screen::Home &&
      background_display_update_allowed() &&
      static_cast<int32_t>(static_cast<uint32_t>(RTOS::get_time_ms()) -
                           _display_feedback_retry_ms) >= 0) {
    update_display();
  }
}

void Orchestrator::on_bms_timer() {
  log_heap(TAG, "bms.timer:tick");
  const bool was_charging = is_bms_charging(_latest_power.charging_status);
  const BmsPowerSource previous_power_source = _latest_power.charger_status.power_source;
  _latest_power =
      _svc.power_service.poll_bms(_first_measurement_done && !_raw_measures.pm_a.is_pm_25_valid());
  uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  _last_bms_poll_ms = now;
  _last_bms_status_poll_ms = now; // Full poll subsumes the fast status check.

  if (_latest_power.ship_mode_request != ShipModeRequest::None) {
    shutdown(_latest_power.ship_mode_request);
    return; // system is shutting down — skip further processing
  }

  if (was_charging != is_bms_charging(_latest_power.charging_status) ||
      previous_power_source != _latest_power.charger_status.power_source) {
    // Full polling already checks PMID health. Publish the edge before a later
    // fast status poll compares against this updated snapshot.
    update_charging_feedback();
  } else if (_svc.ble_service.is_initialized()) {
    // Steady-state Status refresh is Read-only; transitions also send a delta.
    _svc.ble_service.update_status(_latest_power, _latest_gps, _tracking_session_id,
                                   _tracking_state);
  }
}

void Orchestrator::on_bms_status_timer() {
  BmsStatus status{};
  if (_svc.power_service.poll_status(status)) {
    bool was_charging = is_bms_charging(_latest_power.charging_status);
    const BmsPowerSource previous_power_source = _latest_power.charger_status.power_source;
    _latest_power.charging_status = status.charging_state;
    _latest_power.charger_status = status;
    bool now_charging = is_bms_charging(status.charging_state);
    if (was_charging != now_charging || previous_power_source != status.power_source) {
      AG_LOGI(
          TAG, "charger status changed: charge=%s -> %s source=%s -> %s",
          was_charging ? "charging" : "not charging", now_charging ? "charging" : "not charging",
          bms_power_source_str(previous_power_source), bms_power_source_str(status.power_source));

      // Re-kick PMID boost if the unplug transition collapsed the rail.
      _svc.power_service.ensure_pmid_healthy();

      update_charging_feedback();
    }
  }

  _last_bms_status_poll_ms = static_cast<uint32_t>(RTOS::get_time_ms());
}

void Orchestrator::update_charging_feedback() {
  // The delta also refreshes the full Read snapshot with the latest battery data.
  if (_svc.ble_service.is_initialized()) {
    _svc.ble_service.notify_charging_status(_latest_power, _latest_gps, _tracking_session_id,
                                            _tracking_state);
  }
  // Submit after notification, waiting out a busy worker so this edge is not lost.
  request_background_display_update(/*wait=*/true);
}

void Orchestrator::on_inactivity_timeout() {
  if (auto_lock_allowed()) {
    lock(/*automatic=*/true);
  }
}

void Orchestrator::reschedule_sensor_timer(const GoSettings &previous_settings) {
  if (previous_settings.active_measure_interval_seconds(_tracking_state) ==
      _settings.active_measure_interval_seconds(_tracking_state)) {
    return;
  }
  _last_measurement_ms = static_cast<uint32_t>(RTOS::get_time_ms());

  // Reconcile PM state with the new interval.
  uint32_t new_interval_ms =
      static_cast<uint32_t>(_settings.active_measure_interval_seconds(_tracking_state)) * 1000;
  if (_svc.power_service.should_sleep_pm_sensor(new_interval_ms)) {
    if (!_measurement_pending && !_refresh_pending && !_periph.active &&
        _pm_state == PmState::Ready) {
      _svc.sensor_producer.request_pm_sleep();
      _pm_state = PmState::Sleeping;
    }
  } else {
    // Back to always-on: connect now, then wake + warm the (possibly asleep) sensor.
    prepare_pm();
  }
  try_refresh();
}

// ---------------------------------------------------------------------------
// Event dispatch
// ---------------------------------------------------------------------------

void Orchestrator::dispatch(const Event &event) {
  switch (event.type) {
  case EventType::SensorDataReady:
    on_sensor_data(event.sensor_data.measures, event.sensor_data.origin);
    break;
  case EventType::PmPreparationStarted:
  case EventType::PmPrepared:
  case EventType::PmSensorAsleep:
    on_pm_event(event.type);
    break;
  case EventType::SensorTestDone:
    on_sensor_test_done(event.sensor_test_results);
    break;
  case EventType::GpsFixUpdate:
    on_gps_fix(event.gps_data);
    break;
  case EventType::InputPress:
    on_input(event.input);
    break;
  case EventType::ShakeDetected:
    on_shake_detected(event.shake_detected_ms);
    break;

  // BLE events
  case EventType::BleConnected:
    on_ble_connected();
    break;
  case EventType::BleDisconnected:
    on_ble_disconnected();
    break;
  case EventType::BleConfigWrite:
    on_ble_config_write();
    break;
  case EventType::BleHistoryWrite:
    on_ble_history_write();
    break;
  case EventType::BlePairingRequest:
    on_ble_pairing_request(event.ble_passkey);
    break;
  case EventType::BleAuthComplete:
    on_ble_auth_complete(event.ble_auth_ok);
    break;

  // Calibration events
  case EventType::Co2CalibrationDone:
    on_co2_calibration_done(static_cast<Co2CalibrationResult>(event.co2_cal_result));
    break;
  case EventType::Co2AbcPeriodDone:
    on_co2_abc_period_done(static_cast<Co2AbcPeriodResult>(event.co2_abc_result));
    break;
  case EventType::TvocNoxLearningOffsetDone:
    on_tvoc_nox_learning_offset_done(
        static_cast<TvocNoxLearningOffsetResult>(event.tvoc_nox_learning_offset_result));
    break;

  // UI action events (reserved for future programmatic triggers)
  case EventType::UserStartTracking:
    start_tracking();
    break;
  case EventType::UserPauseTracking:
    pause_tracking();
    break;
  case EventType::UserResumeTracking:
    resume_tracking();
    break;
  case EventType::UserStopTracking:
    stop_tracking();
    break;
  case EventType::UserToggleGps:
    _gps_enabled = event.gps_enabled;
    break;
  case EventType::SettingsChanged:
    apply_settings_change();
    break;
  case EventType::ClearData:
    clear_data();
    break;
  case EventType::SaveTag:
    save_tag(event.tag_index, nullptr);
    break;

  // System events
  case EventType::InactivityTimeout:
    on_inactivity_timeout();
    break;
  case EventType::MeasurementTimer:
    check_timers(); // legacy event: just re-check all timers
    break;
  case EventType::WakeFromSleep:
    break; // wake handled in init()

  // Wi-Fi
  case EventType::WifiConnected:
    on_wifi_connected(event.wifi_ip);
    break;
  case EventType::WifiDisconnected:
    on_wifi_disconnected(static_cast<WifiDisconnectReason>(event.wifi_disconnect_reason));
    break;

  case EventType::WifiConnectionTimeout:
    if (_manufacturing_mode) {
      on_wifi_disconnected(WifiDisconnectReason::connection_lost);
    } else if (_bring_up_pending && _setup_session_active) {
      enter_provisioning_page(_svc.ble_service.is_initialized() ? ProvisioningTransport::BleAttached
                                                                : ProvisioningTransport::BleOnly);
    } else if (wifi_connection_allowed()) {
      enter_wifi_fallback();
    }
    break;

  case EventType::WifiSuspendComplete:
    on_wifi_suspend_complete(event.wifi_suspend_ok);
    break;

  case EventType::ProvisioningStateChanged:
    on_provisioning_state_changed(event.prov);
    break;

  case EventType::BleProvisioningRequest:
    if (_svc.wifi.handle_ble_provisioning_request(ble_provisioning_allowed())) {
      reset_ble_idle_timer();
    }
    break;
  case EventType::BleProvisioningScanComplete:
    _svc.wifi.finish_ble_provisioning();
    reset_ble_idle_timer();
    reconcile_connectivity();
    break;

  case EventType::CloudStopped:
    on_cloud_stopped();
    break;

  case EventType::WifiOtaAvailable:
    on_wifi_ota_available();
    break;

  case EventType::PostMeasuresResult:
    AG_LOGI(TAG, "post_measures result=%d", static_cast<int>(event.cloud_result));
    break;

  case EventType::FetchConfigResult:
    AG_LOGI(TAG, "fetch_config result=%d", static_cast<int>(event.fetch_config.result));
    if (event.fetch_config.result == static_cast<CloudResultByte>(AgClientResult::Ok)) {
      apply_config_update(event.fetch_config.update, GoConfigSource::CloudFetch);
      handle_cloud_action_requests(event.fetch_config);
    }
    break;

  case EventType::LocalApiRequestReady:
    on_local_api_request(event.local_api_epoch);
    break;

  case EventType::SerialCommandRequest:
    handle_serial_command(event.serial_command_request);
    break;
  }
}

void Orchestrator::handle_cloud_action_requests(const FetchConfigEventPayload &payload) {
  if (!is_go_config_update_allowed(_settings.configuration_control, GoConfigSource::CloudFetch,
                                   payload.update)) {
    return;
  }

  if (payload.co2_calibration_requested) {
    _co2_calibration_pending = true;
    _svc.sensor_producer.request_co2_calibration();
  }
  if (payload.led_test_requested) {
    run_led_test();
  }
  if (payload.gps_test_requested) {
    trigger_gps_test();
  }
}

void Orchestrator::on_local_api_request(uint32_t event_epoch) {
  LocalApiRequest request{};
  if (!_svc.local_api.pop_request(event_epoch, request)) {
    return;
  }

  switch (request.kind) {
  case LocalApiRequestKind::Config:
    apply_config_update(request.config, GoConfigSource::LocalServer);
    break;
  case LocalApiRequestKind::Action:
    switch (request.action) {
    case ActionId::CalibrateCo2:
      _co2_calibration_pending = true;
      _svc.sensor_producer.request_co2_calibration();
      break;
    case ActionId::TestLeds:
      run_led_test();
      break;
    case ActionId::TestGps:
      trigger_gps_test();
      break;
    default:
      AG_LOGW(TAG, "unsupported queued local action=%u", static_cast<unsigned>(request.action));
      break;
    }
    break;
  }
}

void Orchestrator::handle_serial_command(const SerialCommandRequest &request) {
  SerialCommandResult result{};

  if (_settings.onboarding_done && !_manufacturing_mode) {
    _svc.serial_command.complete(result);
    return;
  }

  switch (request.kind) {
  case SerialCommandKind::GetSerial:
    if (_serial == nullptr) {
      break;
    }
    result.kind = SerialCommandResultKind::Serial;
    std::strncpy(result.serial, _serial, sizeof(result.serial) - 1);
    break;

  case SerialCommandKind::SetPmSlr: {
    GoSettings candidate = _settings;
    candidate.corrections.pm25 = request.pm25_correction;
    if (!is_go_settings_valid(candidate)) {
      result.kind = SerialCommandResultKind::InvalidArgument;
    } else if (activate_settings_candidate(candidate)) {
      result.kind = SerialCommandResultKind::SlrPm;
      result.pm25_correction = candidate.corrections.pm25;
    }
    break;
  }

  case SerialCommandKind::SetTemperatureSlr: {
    GoSettings candidate = _settings;
    candidate.corrections.temperature = request.linear_correction;
    if (!is_go_settings_valid(candidate)) {
      result.kind = SerialCommandResultKind::InvalidArgument;
    } else if (activate_settings_candidate(candidate)) {
      result.kind = SerialCommandResultKind::SlrTemperature;
      result.linear_correction = candidate.corrections.temperature;
    }
    break;
  }

  case SerialCommandKind::SetHumiditySlr: {
    GoSettings candidate = _settings;
    candidate.corrections.humidity = request.linear_correction;
    if (!is_go_settings_valid(candidate)) {
      result.kind = SerialCommandResultKind::InvalidArgument;
    } else if (activate_settings_candidate(candidate)) {
      result.kind = SerialCommandResultKind::SlrHumidity;
      result.linear_correction = candidate.corrections.humidity;
    }
    break;
  }

  case SerialCommandKind::GetPmSlr:
    if (_settings.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw ||
        _settings.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::FactoryCalibration) {
      result.kind = SerialCommandResultKind::SlrPm;
      result.pm25_correction = _settings.corrections.pm25;
    } else {
      result.kind = SerialCommandResultKind::SlrNotSet;
    }
    break;

  case SerialCommandKind::GetTemperatureSlr:
    if (_settings.corrections.temperature.algorithm == LinearCorrectionAlgorithm::Custom) {
      result.kind = SerialCommandResultKind::SlrTemperature;
      result.linear_correction = _settings.corrections.temperature;
    } else {
      result.kind = SerialCommandResultKind::SlrNotSet;
    }
    break;

  case SerialCommandKind::GetHumiditySlr:
    if (_settings.corrections.humidity.algorithm == LinearCorrectionAlgorithm::Custom) {
      result.kind = SerialCommandResultKind::SlrHumidity;
      result.linear_correction = _settings.corrections.humidity;
    } else {
      result.kind = SerialCommandResultKind::SlrNotSet;
    }
    break;

  case SerialCommandKind::FactoryReset:
    if (factory_reset(/*preserve_corrections=*/true)) {
      result.kind = SerialCommandResultKind::Reset;
    }
    break;
  }

  _svc.serial_command.complete(result);
}

void Orchestrator::apply_config_update(const GoConfigUpdate &update, GoConfigSource source) {
  if (!is_go_config_update_allowed(_settings.configuration_control, source, update)) {
    AG_LOGW(TAG, "config update discarded: source=%u no longer allowed",
            static_cast<unsigned>(source));
    return;
  }

  GoSettings candidate = _settings;
  if (!merge_config_update(update, source, candidate, _capabilities)) {
    return;
  }
  if (!is_go_settings_valid(candidate)) {
    AG_LOGW(TAG, "config update discarded: source=%u produced invalid candidate",
            static_cast<unsigned>(source));
    return;
  }
  if (candidate.equals(_settings)) {
    return;
  }
  if (!activate_settings_candidate(candidate)) {
    AG_LOGW(TAG, "config update discarded: source=%u settings save failed",
            static_cast<unsigned>(source));
  }
}

// ---------------------------------------------------------------------------
// Event handlers
// ---------------------------------------------------------------------------

void Orchestrator::update_back_led_indicator() {
  // Callers retain ownership guards while diagnostic effects are active.
  switch (_settings.back_led_indicator) {
  case BackLedIndicator::Aqi:
    if (_corrected_measures.pm_a.is_pm_25_valid()) {
      _svc.led_service.back_update_aqi(_corrected_measures.pm_a.pm_25);
    } else {
      _svc.led_service.back_clear_aqi();
    }
    return;
  case BackLedIndicator::Co2:
    if (_corrected_measures.co2.is_valid()) {
      _svc.led_service.back_update_co2(_corrected_measures.co2.co2);
    } else {
      _svc.led_service.back_off();
    }
    return;
  }
  _svc.led_service.back_off();
}

void Orchestrator::on_sensor_data(const MeasuresAGo &data, MeasurementOrigin origin) {
  _measurement_pending = false;
  const bool refreshed = _refresh_pending;
  clear_refresh();

  // Always overwrite all fields — single interval, no group-based gating.
  _raw_measures.pm_a = data.pm_a;
  _raw_measures.co2 = data.co2;
  _raw_measures.temp_hum_a = data.temp_hum_a;
  _raw_measures.tvoc_nox = data.tvoc_nox;
  _raw_measures.pressure = data.pressure;
  _raw_measures.power.battery_voltage = _latest_power.battery_voltage;
  _raw_measures.power.charging_voltage = _latest_power.charging_voltage;
  _raw_measures.power.battery_percentage = _latest_power.battery_percentage;
  _corrected_measures = apply_measurement_corrections(
      _raw_measures, effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback));
  _svc.local_api.publish_measurement_snapshot(_corrected_measures);
  AG_LOGI(TAG,
          "Measurement corrections: temp %.2f -> %.2f, humidity %.2f -> %.2f, "
          "pm25 %.1f -> %.1f",
          static_cast<double>(_raw_measures.temp_hum_a.temperature),
          static_cast<double>(_corrected_measures.temp_hum_a.temperature),
          static_cast<double>(_raw_measures.temp_hum_a.humidity),
          static_cast<double>(_corrected_measures.temp_hum_a.humidity),
          static_cast<double>(_raw_measures.pm_a.pm_25),
          static_cast<double>(_corrected_measures.pm_a.pm_25));

  _first_measurement_done = true;

  // Back LEDs — show the selected measurement, off for invalid. Suppressed
  // while the peripheral test owns the LEDs, or while the accelerometer test
  // shows its pass/fail colour, so neither is clobbered mid-flow.
  if (!_periph.active && _svc.ui_manager.current_screen() != Screen::AccelTest) {
    update_back_led_indicator();
  }

  // PM sensor recovery: after persistent PM failure, power-cycle the
  // SPS30 via boost kill then re-trigger measurement.
  if (_raw_measures.pm_a.is_pm_25_valid()) {
    _pm_first_fail_ms = 0;
  } else if (_first_measurement_done) {
    const uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
    if (_pm_first_fail_ms == 0) {
      _pm_first_fail_ms = now ? now : 1; // avoid 0 sentinel collision
    } else if ((now - _pm_first_fail_ms) >= PM_RECOVERY_TIMEOUT_MS) {
      _pm_first_fail_ms = 0;
      AG_LOGW(TAG, "PM invalid for %" PRIu32 " ms -> power-cycle recovery", PM_RECOVERY_TIMEOUT_MS);
      _svc.power_service.recover_pm_sensor();
      _pm_state = PmState::Asleep;
      prepare_pm();
    }
  }

  // Onboarded devices keep the splash until readings arrive. Fresh devices
  // already left it for the guide in init(). Wi-Fi setup owns its Info -> Home
  // transition, so a measurement must not replace that session's screen.
  if (_boot_splash_active) {
    _boot_splash_active = false;
    if (!_setup_session_active && _svc.ui_manager.current_screen() == Screen::Info) {
      _svc.ui_manager.reset_to_home();
    }
  }

  log_sensor_snapshot(_raw_measures);

  // Unconditional — snapshot is ready for the next Cloud arm.
  _svc.cloud.update_measures_snapshot(_raw_measures);

  if (origin == MeasurementOrigin::Scheduled) {
    _svc.storage_service.cache_measurement(_raw_measures);
    if (_settings.log_measurements && _tracking_state == TrackingState::Idle) {
      MeasurementLogRecord record{};
      record.timestamp = time(nullptr);
      record.sensors = _raw_measures;
      record.battery_percentage = _latest_power.battery_percentage;
      if (!_svc.storage_service.append_measurement(record)) {
        AG_LOGE(TAG, "measurement log append failed");
      }
    }
    // Record
    if (is_recording()) {
      RoutePoint p{};
      p.timestamp = time(nullptr);
      p.gps = _latest_gps;
      p.sensors = _raw_measures;
      p.battery_percentage = _latest_power.battery_percentage;
      const uint32_t record_s = tracking_seconds_from_ms(RTOS::get_retained_time_ms());
      const uint32_t count_before = _svc.storage_service.current_route_point_count();
      // Failures are logged by the storage layer; the session keeps running
      // and re-attempts on each subsequent measurement.
      (void)_svc.storage_service.append_route_point(p);
      // A full write can advance the counter even when a subsequent sync fails.
      if (_svc.storage_service.current_route_point_count() > count_before &&
          !tracking_timing_record_accepted(_tracking_timing, _tracking_state, record_s)) {
        _tracking_timing.last_record_s = TRACKING_TIME_INVALID_S;
      }
    }
  }

  // Update BLE measures characteristic (always for READ; notifies when connected)
  // BLE transports raw measurements; clients decide whether and how to apply
  // the correction settings from Config.
  _svc.ble_service.notify_measures(_raw_measures, _latest_gps, time(nullptr));

  try_start_peripheral_sensor_test();
  sleep_pm_if_idle();

  if (refreshed) {
    AG_LOGI(TAG, "refresh complete");
    update_refresh_display();
  } else {
    request_background_display_update();
  }
}

void Orchestrator::sleep_pm_if_idle() {
  if (_periph.active || _measurement_pending || _refresh_pending) {
    return;
  }

  // The producer sleeps PM before PmSensorAsleep lets us isolate the bus.
  uint32_t interval_ms =
      static_cast<uint32_t>(_settings.active_measure_interval_seconds(_tracking_state)) * 1000;
  const uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  const int32_t until_regular = static_cast<int32_t>(_last_measurement_ms + interval_ms - now);
  const uint32_t remaining_ms = until_regular > 0 ? static_cast<uint32_t>(until_regular) : 0;
  if (_pm_state == PmState::Ready && _svc.power_service.should_sleep_pm_sensor(remaining_ms)) {
    _svc.sensor_producer.request_pm_sleep();
    _pm_state = PmState::Sleeping;
  }
}

void Orchestrator::on_co2_calibration_done(Co2CalibrationResult result) {
  _co2_calibration_pending = false;
  reset_ble_idle_timer();
  switch (result) {
  case Co2CalibrationResult::Success:
    AG_LOGI(TAG, "CO2 calibration succeeded");
    _svc.ui_manager.show_snackbar("CO2 cal. done");
    _svc.ble_service.notify_command_result(BleCommand::Co2Calibration, true);
    break;
  case Co2CalibrationResult::Unsupported:
    AG_LOGW(TAG, "CO2 calibration unsupported by sensor");
    _svc.ui_manager.show_snackbar("CO2 cal. unsupported");
    _svc.ble_service.notify_command_result(BleCommand::Co2Calibration, false,
                                           BLE_VAL_ERR_UNSUPPORTED);
    break;
  case Co2CalibrationResult::Failed:
    AG_LOGW(TAG, "CO2 calibration failed");
    _svc.ui_manager.show_snackbar("CO2 cal. failed");
    _svc.ble_service.notify_command_result(BleCommand::Co2Calibration, false,
                                           BLE_VAL_ERR_CALIBRATION_FAILED);
    break;
  }
  update_display();
}

void Orchestrator::on_co2_abc_period_done(Co2AbcPeriodResult result) {
  switch (result) {
  case Co2AbcPeriodResult::Success:
    AG_LOGI(TAG, "CO2 ABC period applied");
    break;
  case Co2AbcPeriodResult::Unsupported:
    AG_LOGW(TAG, "CO2 ABC period unsupported by sensor");
    break;
  case Co2AbcPeriodResult::Failed:
    AG_LOGW(TAG, "CO2 ABC period application failed");
    break;
  }
}

void Orchestrator::on_tvoc_nox_learning_offset_done(TvocNoxLearningOffsetResult result) {
  switch (result) {
  case TvocNoxLearningOffsetResult::Success:
    AG_LOGI(TAG, "TVOC/NOx learning offsets applied");
    break;
  case TvocNoxLearningOffsetResult::Unsupported:
    AG_LOGW(TAG, "TVOC/NOx learning offsets unsupported by sensor");
    break;
  case TvocNoxLearningOffsetResult::Failed:
    AG_LOGW(TAG, "TVOC/NOx learning offset application failed");
    break;
  }
}

void Orchestrator::on_gps_fix(const GpsData &data) {
  // The GPS test ungates the receiver even when settings leave GPS inactive,
  // so process fixes while its screen is open regardless of is_gps_active().
  const bool gps_test = _svc.ui_manager.current_screen() == Screen::GpsTest;
  if (!is_gps_active() && !gps_test) {
    return; // GPS disabled in settings and not testing; ignore
  }
  const bool fix_changed = is_fix_valid(_latest_gps.fix) != is_fix_valid(data.fix);
  const bool time_acquired =
      !is_gps_timestamp_valid(_latest_gps.timestamp) && is_gps_timestamp_valid(data.timestamp);
  _latest_gps = data;

  AG_LOGI(TAG, "gps_fix: lat=%.6f lon=%.6f alt=%.1f fix=%d sat=%d hdop=%.1f",
          data.position.latitude, data.position.longitude, data.altitude_m,
          static_cast<int>(data.fix.fix_type), data.fix.satellite_count, data.fix.hdop);

  if (gps_test) {
    // Latch TTFF on the first valid fix; refresh the live screen every event.
    if (_gps_ttff_ms == GPS_TTFF_PENDING && is_fix_valid(data.fix)) {
      _gps_ttff_ms = static_cast<uint32_t>(RTOS::get_time_ms()) - _gps_test_entry_ms;
      AG_LOGI(TAG, "gps test: first fix, TTFF=%lu ms", static_cast<unsigned long>(_gps_ttff_ms));
      // Green breathing back LED as the operator cue that a fix was acquired.
      _svc.led_service.back_set_brightness(LedBrightness::Bright);
      _svc.led_service.back_breathe({0, 255, 0}, GPS_TEST_FIX_BREATHE_MS);
    }
    update_display();
  } else if (fix_changed || (time_acquired && is_utc_time_valid(time(nullptr)))) {
    // GPS can establish UTC without changing position-fix validity.
    request_background_display_update();
  }
}

void Orchestrator::on_shake_detected(uint32_t detected_ms) {
  const uint32_t now_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  // Unsigned subtraction keeps event age correct across uptime wraparound.
  const uint32_t age_ms = now_ms - detected_ms;
  if (age_ms > MAX_SHAKE_EVENT_AGE_MS || _refresh_pending) {
    return;
  }
  if (!_provisioning_sensitive_services_paused && !_ota_committed && !_periph.active &&
      _svc.ui_manager.current_screen() != Screen::AccelTest) {
    AG_LOGI(TAG, "shake accepted; buzzer=%s", _settings.buzzer_enabled ? "on" : "off");
    _refresh_pending = true;
    _svc.buzzer_service.acknowledge_refresh();
    try_refresh();
    update_refresh_display();
  }
}

void Orchestrator::prepare_pm() {
  if (_pm_state != PmState::Asleep) {
    return;
  }
  _svc.power_service.set_pm_power(true);
  _pm_state = PmState::Preparing;
  _svc.sensor_producer.request_prepare();
}

void Orchestrator::start_measurement(MeasurementOrigin origin) {
  AG_LOGI(TAG, "measurement requested: %s",
          origin == MeasurementOrigin::Refresh ? "refresh" : "scheduled");
  _measurement_pending = true;
  _svc.sensor_producer.request_measurement(1, SensorGroup::All, origin);
}

void Orchestrator::try_refresh() {
  if (!_refresh_pending) {
    return;
  }
  // Wait for an outstanding read. Normal measurements satisfy the refresh;
  // a peripheral sweep leaves it pending until on_sensor_test_done().
  if (!_measurement_pending) {
    if (_pm_state == PmState::Ready) {
      start_measurement(MeasurementOrigin::Refresh);
    } else {
      prepare_pm(); // Preparing/Sleeping wait for the producer's completion event.
    }
  }

  const char *text = "Waiting...";
  if (_pm_state == PmState::Preparing) {
    text = "Preparing...";
  } else if (_measurement_pending) {
    text = "Measuring...";
  }
  _svc.ui_manager.show_snackbar(text, /*persistent=*/true);
  _snackbar_refresh_deadline_ms = 0;
}

void Orchestrator::on_pm_event(EventType type) {
  if (_provisioning_sensitive_services_paused) {
    return;
  }
  if (type == EventType::PmPreparationStarted) {
    _pm_state = PmState::Preparing;
  } else if (type == EventType::PmPrepared) {
    _pm_state = PmState::Ready;
  } else {
    _pm_state = PmState::Asleep;
    _svc.power_service.set_pm_power(false);
    const uint32_t interval =
        static_cast<uint32_t>(_settings.active_measure_interval_seconds(_tracking_state)) * 1000;
    if (_periph.active || !_svc.power_service.should_sleep_pm_sensor(interval)) {
      prepare_pm();
    }
  }
  try_refresh();
  try_start_peripheral_sensor_test();
  if (_refresh_pending) {
    update_refresh_display();
  }
}

void Orchestrator::clear_refresh() {
  if (!_refresh_pending) {
    return;
  }
  _refresh_pending = false;
  if (_svc.ui_manager.snackbar_persistent()) {
    _svc.ui_manager.show_snackbar(nullptr, /*persistent=*/true);
  }
}

void Orchestrator::update_refresh_display() {
  if (_setup_session_active || _svc.ui_manager.is_focus_screen()) {
    return;
  }
  // Refresh progress must update and clear on menus as well as Home.
  update_display(/*wait=*/true);
}

static const char *input_source_str(InputSource s) {
  switch (s) {
  case InputSource::TouchUp:
    return "TouchUp";
  case InputSource::TouchDown:
    return "TouchDown";
  case InputSource::TouchEnter:
    return "TouchEnter";
  case InputSource::ButtonPower:
    return "BtnPower";
  case InputSource::ButtonBoot:
    return "BtnBoot";
  default:
    return "Unknown";
  }
}

static const char *input_type_str(InputType t) {
  switch (t) {
  case InputType::ShortPress:
    return "short";
  case InputType::LongPress:
    return "long";
  case InputType::DoublePress:
    return "double";
  default:
    return "unknown";
  }
}

void Orchestrator::on_input(const InputEventData &input) {
  AG_LOGI(TAG, "input: source=%s type=%s lock=%s", input_source_str(input.source),
          input_type_str(input.type), _lock_state == LockState::Locked ? "locked" : "unlocked");

  _last_input_ms = static_cast<uint32_t>(RTOS::get_time_ms());

  // Touch LED flash — fires for any accepted touch event regardless of
  // lock state.  ButtonPower and ButtonBoot do not trigger flashes.
  switch (input.source) {
  case InputSource::TouchEnter:
    _svc.led_service.touch_flash(TouchPad::Select);
    break;
  case InputSource::TouchUp:
    _svc.led_service.touch_flash(TouchPad::Left);
    break;
  case InputSource::TouchDown:
    _svc.led_service.touch_flash(TouchPad::Right);
    break;
  default:
    break;
  }

  // TouchEnter long-press (exit to Home) and double-press (back one level) are
  // handled in UIManager::handle_input below, gated by the lock check.

  // Shutdown: long press on power button (any lock state)
  if (input.source == InputSource::ButtonPower && input.type == InputType::LongPress) {
    shutdown();
    return;
  }

  // Factory reset: long press on boot button
  if (input.source == InputSource::ButtonBoot && input.type == InputType::LongPress) {
    if (factory_reset()) {
      AG_LOGI(TAG, "Rebooting in 2s");
      RTOS::delay_ms(2000);
      reboot();
    }
    return;
  }

  // Manufacturing: boot short-press before onboarding skips the guide and
  // enables Wi-Fi ephemerally. Repeated presses leave the session alone.
  if (input.source == InputSource::ButtonBoot && input.type == InputType::ShortPress &&
      !_settings.onboarding_done) {
    if (!_manufacturing_mode) {
      enter_manufacturing_mode();
    }
    return;
  }

  // Power short-press: lock toggle is suppressed on session screens so a
  // mid-setup press cannot lock the device and hide the on-phone
  // instructions the user is following.  Power long-press shutdown (above)
  // and Boot long-press factory-reset (above) remain functional as
  // recovery paths.
  if (input.source == InputSource::ButtonPower && input.type == InputType::ShortPress) {
    if (_setup_session_active || _boot_splash_active) {
      return; // suppressed on setup-session screens and during cold-boot splash
    }
    if (_lock_state == LockState::Locked) {
      unlock();
    } else {
      lock();
    }
    return;
  }

  // Locked: show hint on touch input, ignore otherwise
  if (_lock_state == LockState::Locked) {
    if (input.source == InputSource::TouchUp || input.source == InputSource::TouchDown ||
        input.source == InputSource::TouchEnter) {
      _svc.ui_manager.show_snackbar("Unlock First");
      update_display();
    }
    return;
  }

  // Unlocked: forward to UI Manager
  const Screen screen_before = _svc.ui_manager.current_screen();
  UIActionResult result = _svc.ui_manager.handle_input(input.source, input.type);

  switch (result.action) {
  case UIAction::StartTracking:
    start_tracking(result.duration_minutes);
    break;
  case UIAction::PauseTracking:
    pause_tracking();
    break;
  case UIAction::ResumeTracking:
    resume_tracking();
    break;
  case UIAction::StopTracking:
    stop_tracking();
    break;
  case UIAction::SetTrackingDuration:
    (void)set_tracking_duration(result.duration_minutes);
    break;
  case UIAction::SettingsChanged:
    apply_settings_change();
    break;
  case UIAction::ClearData:
    clear_data();
    break;
  case UIAction::CalibrateCo2:
    _co2_calibration_pending = true;
    _svc.sensor_producer.request_co2_calibration();
    _svc.ui_manager.show_snackbar("Calibrating CO2...");
    break;
  case UIAction::SaveTag:
    save_tag(result.tag_index, result.tag_label);
    break;
  case UIAction::PlayMelody: {
    // Suppress input during blocking synced play so accumulated
    // touch/button events don't fire after the melody returns.
    // Temporarily force buzzer on so the preview always plays.
    _svc.input_service.pause();
    _svc.buzzer_service.set_enabled(true);
    play_synced(_svc.buzzer_service, _svc.led_service, result.melody);
    _svc.buzzer_service.set_enabled(_settings.buzzer_enabled);
    _svc.input_service.resume();
    // Restore back-LED brightness and the selected indicator.
    _svc.led_service.back_set_brightness(_settings.back_led_brightness);
    update_back_led_indicator();
    break;
  }
  case UIAction::AckOnboarding:
    // Menu held on the first-boot guide: persist the flag and leave to Home.
    if (mark_onboarding_done()) {
      leave_session_to_home();
      reconcile_connectivity();
    } else {
      AG_LOGW(TAG, "onboarding acknowledgement rejected: settings save failed");
    }
    return;
  case UIAction::ArmFgLearning:
    // Hardware Test → FG Learning confirmed: write factory state and reboot
    // into the existing FgLearningRunner boot path. Never returns on hardware.
    arm_fg_learning();
    return;
  case UIAction::RunPeripheralTest:
    start_peripheral_test();
    break;
  case UIAction::PeripheralStepPass:
    peripheral_step_result(true);
    break;
  case UIAction::PeripheralStepFail:
    peripheral_step_result(false);
    break;
  case UIAction::PeripheralTestExit:
    finish_peripheral_test();
    break;
  case UIAction::OpenGpsTest:
    start_gps_test();
    break;
  case UIAction::OpenAccelTest:
    start_accel_test();
    break;
  case UIAction::ConfirmCancelProvisioning:
    // Cancel-setup confirmed — disable Wi-Fi via the session
    // leave path so battery / clocks / snackbar state are all restored
    // cleanly.  The helper does its own update_display + flush, so we
    // return before the catch-all tail render below.
    cancel_wifi_setup();
    return;
  case UIAction::ConfirmSwitchProvisioningTransport:
    // Latch the transient "Switching to ..." state on the page first so
    // the user sees an ack before switch_provisioning_transport()'s
    // back-to-back stop()+start() fires further status events that
    // would overwrite the transient frame.  wait=true + flush() guarantee
    // the ack is painted before the transport flips.  Returns early to
    // bypass the catch-all tail render.
    _svc.ui_manager.set_provisioning_ui_state(ProvisioningUiState::SwitchingTransport);
    update_display(/*wait=*/true);
    _svc.display_service.flush();
    if (_svc.wifi.ble_provisioning_attached()) {
      stop_ble();
      _connectivity = ConnectivityState::Wifi;
      _svc.wifi.start_provisioning(ProvisioningTransport::WifiOnly);
    } else {
      _svc.wifi.switch_provisioning_transport();
    }
    return;
  case UIAction::None:
    break;
  }

  // Catch flow exits that bypass PeripheralTestExit (double-press Back,
  // long-press Home): if the peripheral test is active but we've left its
  // screen, restore the LED/buzzer hardware to normal settings.
  if (_periph.active && _svc.ui_manager.current_screen() != Screen::PeripheralTest) {
    finish_peripheral_test();
  }

  // GPS test exits via any tap / double-press-back / long-press-Home, all of
  // which leave Screen::GpsTest. Detect the screen transition and restore the
  // GPS posting cadence + receiver state (no dedicated exit action needed).
  if (screen_before == Screen::GpsTest && _svc.ui_manager.current_screen() != Screen::GpsTest) {
    finish_gps_test();
  }

  // Accelerometer test exits the same way (any tap / double-press-back /
  // long-press-Home leave Screen::AccelTest). Restore the back LED on exit.
  if (screen_before == Screen::AccelTest && _svc.ui_manager.current_screen() != Screen::AccelTest) {
    finish_accel_test();
  }

  // wait=true: handle_input() already advanced the model, so a dropped paint
  // (worker mid-refresh) leaves the screen stale until the next input. Queue
  // drop-free instead.
  update_display(/*wait=*/true);
}

// ---------------------------------------------------------------------------
// State transitions
// ---------------------------------------------------------------------------

void Orchestrator::lock(bool automatic) {
  AG_LOGI(TAG, "lock");
  _svc.ui_manager.show_snackbar("Locked");
  if (automatic && _lock_state == LockState::Unlocked) {
    _ble_window = BleWindow::Pending;
  }
  _lock_state = LockState::Locked;
  if (!automatic && !_svc.ble_service.is_connected()) {
    _ble_window = BleWindow::Closed;
    if (_connectivity == ConnectivityState::DelayToBle) {
      _connectivity = ConnectivityState::Wifi;
    }
  }
  reconcile_connectivity();
  _svc.ui_manager.reset_to_home();
  update_display(/*wait=*/true);
}

void Orchestrator::unlock() {
  AG_LOGI(TAG, "unlock");
  _svc.ui_manager.show_snackbar("Unlocked");
  _lock_state = LockState::Unlocked;
  _ble_window = BleWindow::Closed;
  if (_connectivity == ConnectivityState::DelayToBle) {
    _connectivity = ConnectivityState::Wifi;
  } else if (_connectivity == ConnectivityState::DelayToWifi || releasing_ble()) {
    _connectivity = ConnectivityState::Ble;
  }
  reconcile_connectivity();
  _last_input_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  // Preserve the lock-icon change even if persistent progress owns the snackbar.
  _display_feedback_pending = true;
  update_display();
}

bool Orchestrator::restart_for_tracking_if_needed(uint16_t duration_minutes) {
  // The caller stops the GPS worker before inspecting the receiver deadline.
  const uint32_t remaining_ms = _svc.gps_service.sleep_remaining_ms();
  if (remaining_ms <= GPS_RESET_THRESHOLD_MS) {
    return true;
  }

  _svc.ui_manager.reset_to_home();
  _svc.ui_manager.show_snackbar("Starting tracking...", /*persistent=*/true);
  update_display(/*wait=*/true);
  _svc.display_service.flush();

  const TrackingStartSnapshot snapshot{
      .co2_ppm = _corrected_measures.co2.co2,
      .pm25_ugm3 = _corrected_measures.pm_a.pm_25,
      .temperature_c = _corrected_measures.temp_hum_a.temperature,
      .humidity_pct = _corrected_measures.temp_hum_a.humidity,
      .tvoc_index = _corrected_measures.tvoc_nox.tvoc_index,
      .nox_index = _corrected_measures.tvoc_nox.nox_index,
      .pressure_hpa = _corrected_measures.pressure.pressure,
      .altitude_m = _corrected_measures.pressure.altitude,
      .duration_minutes = duration_minutes,
  };
  if (!_svc.storage_service.close_measurements()) {
    AG_LOGE(TAG, "measurement log tracking-start sync failed");
  }
  if (save_pending_tracking_start(_config_store, true, snapshot)) {
    AG_LOGI(TAG, "GPS wake in %lu ms: requesting silent tracking restart",
            static_cast<unsigned long>(remaining_ms));
    if (_svc.power_service.request_system_power_reset()) {
      RTOS::delay_ms(GPS_RESET_CONFIRM_MS);
    }
  }

  // A successful power cycle never reaches here.
  AG_LOGW(TAG, "System still running; starting tracking and waiting for GPS");
  if (!save_pending_tracking_start(_config_store, false)) {
    _svc.ui_manager.show_snackbar("Tracking start could not be saved");
    update_display();
    return false;
  }
  return true;
}

bool Orchestrator::begin_tracking_session(uint16_t duration_minutes) {
  if (!_svc.storage_service.close_measurements()) {
    AG_LOGE(TAG, "measurement log tracking-start sync failed");
  }
  const uint32_t session_id = generate_tracking_session_id(_svc.storage_service);
  if (session_id == 0 || !_svc.storage_service.create_route(session_id)) {
    AG_LOGE(TAG, "begin_tracking_session: failed to open route (session=%" PRIu32 ")", session_id);
    _svc.ui_manager.show_snackbar("Storage error — can't track");
    update_display();
    _svc.ble_service.notify_tracking_status(_latest_power, _latest_gps,
                                            _svc.storage_service.current_route_session_id(),
                                            _tracking_state);
    return false;
  }

  if (releasing_ble()) {
    _connectivity = ConnectivityState::Ble;
  }
  _tracking_session_id = session_id;
  _tracking_state = TrackingState::Recording;
  (void)set_tracking_duration(duration_minutes);
  _svc.ble_service.set_tracking_stop_reason(TrackingStopReason::None);
  _behavior = Behavior::Tracking;
  if (!tracking_timing_start(_tracking_timing,
                             tracking_seconds_from_ms(RTOS::get_retained_time_ms()))) {
    _tracking_timing = TrackingTiming{};
  }
  char msg[48];
  (void)snprintf(msg, sizeof(msg), "Tracking start = %05" PRIu32, _tracking_session_id);
  _svc.ui_manager.show_snackbar(msg);
  return true;
}

bool Orchestrator::start_tracking(uint16_t duration_minutes) {
  if (duration_minutes > TRACKING_DURATION_MAX_MINUTES) {
    return false;
  }
  if (_setup_session_active || _svc.wifi.is_provisioning() || _svc.ota.is_ble_active() ||
      _ota_committed) {
    return false;
  }
  if (tracking_session_active(_tracking_state)) {
    return false; // caller treats as "already tracking"
  }

  AG_LOGI(TAG, "start_tracking");
  const bool starting_gps = !is_gps_active() && _settings.gps_mode != GpsMode::AlwaysOff;
  const bool gps_stopped = starting_gps && !_provisioning_sensitive_services_paused;
  if (gps_stopped) {
    // Finish any in-flight sleep command before inspecting its deadline.
    _svc.gps_service.stop();
    if (!restart_for_tracking_if_needed(duration_minutes)) {
      if (_settings.onboarding_done && !_manufacturing_mode) {
        (void)_svc.gps_service.start(gps_sleep_interval_ms());
      }
      return false;
    }
  }

  if (!begin_tracking_session(duration_minutes)) {
    if (gps_stopped && _settings.onboarding_done && !_manufacturing_mode) {
      (void)_svc.gps_service.start(gps_sleep_interval_ms());
    }
    return false;
  }

  reconcile_runtime(true);
  if (starting_gps) {
    if (gps_stopped) {
      if (!_svc.gps_service.start()) {
        AG_LOGE(TAG, "Failed to restart GPS acquisition task");
      }
    } else {
      activate_gps();
    }
  }

  update_display();
  _svc.ble_service.notify_tracking_status(_latest_power, _latest_gps, _tracking_session_id,
                                          _tracking_state);
  return true;
}

bool Orchestrator::pause_tracking() {
  if (_tracking_state == TrackingState::Paused) {
    return true;
  }
  if (_tracking_state != TrackingState::Recording) {
    return false;
  }

  AG_LOGI(TAG, "pause_tracking: session %" PRIu32, _tracking_session_id);
  if (!tracking_timing_pause(_tracking_timing,
                             tracking_seconds_from_ms(RTOS::get_retained_time_ms()))) {
    _tracking_timing.recording_accumulated_s = TRACKING_TIME_INVALID_S;
    _tracking_timing.recording_started_s = TRACKING_TIME_INVALID_S;
  }
  _tracking_state = TrackingState::Paused;
  const bool saved = _svc.storage_service.end_route();
  _svc.ui_manager.show_snackbar(saved ? "Tracking paused" : "Paused - storage sync failed");
  update_display(/*wait=*/true);
  // Keep the legacy active-session fields while notifying the new state.
  _svc.ble_service.notify_tracking_status(_latest_power, _latest_gps, _tracking_session_id,
                                          _tracking_state);
  return saved;
}

bool Orchestrator::resume_tracking() {
  if (_setup_session_active || _svc.wifi.is_provisioning() || _svc.ota.is_ble_active() ||
      _ota_committed) {
    return false;
  }
  if (_tracking_state == TrackingState::Recording) {
    return true;
  }
  if (_tracking_state != TrackingState::Paused) {
    return false;
  }
  if (!_svc.storage_service.resume_route(_tracking_session_id)) {
    _svc.ui_manager.show_snackbar("Can't resume - storage error");
    update_display(/*wait=*/true);
    return false;
  }

  AG_LOGI(TAG, "resume_tracking: session %" PRIu32, _tracking_session_id);
  if (!tracking_timing_resume(_tracking_timing,
                              tracking_seconds_from_ms(RTOS::get_retained_time_ms()))) {
    _tracking_timing.recording_accumulated_s = TRACKING_TIME_INVALID_S;
    _tracking_timing.recording_started_s = TRACKING_TIME_INVALID_S;
  }
  _tracking_state = TrackingState::Recording;
  _svc.ui_manager.show_snackbar("Tracking resumed");
  update_display(/*wait=*/true);
  _svc.ble_service.notify_tracking_status(_latest_power, _latest_gps, _tracking_session_id,
                                          _tracking_state);
  return true;
}

void Orchestrator::stop_tracking(TrackingStopReason reason) {
  if (!tracking_session_active(_tracking_state)) {
    return;
  }

  AG_LOGI(TAG, "stop_tracking");
  _tracking_stop_ms = 0;
  _svc.ble_service.set_tracking_stop_reason(reason);
  const bool was_gps_active = is_gps_active();
  const uint32_t ended_session_id = _tracking_session_id;
  _svc.storage_service.finish_measurements();
  _svc.storage_service.end_route();
  _tracking_state = TrackingState::Idle;
  _tracking_session_id = 0;
  _tracking_timing = TrackingTiming{};
  _behavior = Behavior::Idle;
  reconcile_runtime(true);

  if (was_gps_active && !is_gps_active()) {
    deactivate_gps();
  }

  char msg[48];
  (void)snprintf(msg, sizeof(msg), "Tracking stop = %05" PRIu32, ended_session_id);
  _svc.ui_manager.show_snackbar(msg);
  update_display(/*wait=*/true);
  _svc.ble_service.notify_tracking_status(_latest_power, _latest_gps, _tracking_session_id,
                                          _tracking_state);
}

bool Orchestrator::set_tracking_duration(uint16_t minutes) {
  if (!tracking_session_active(_tracking_state) || minutes > TRACKING_DURATION_MAX_MINUTES) {
    return false;
  }
  const uint64_t deadline_ms = RTOS::get_retained_time_ms() + minutes * TRACKING_MINUTE_MS;
  _tracking_stop_ms = minutes == 0 ? 0 : deadline_ms;
  return true;
}

uint32_t Orchestrator::tracking_remaining_minutes() const {
  if (_tracking_stop_ms == 0) {
    return TRACKING_TIME_INVALID_S;
  }
  const uint64_t now = RTOS::get_retained_time_ms();
  return now >= _tracking_stop_ms
             ? 0
             : static_cast<uint32_t>((_tracking_stop_ms - now + TRACKING_MINUTE_MS - 1) /
                                     TRACKING_MINUTE_MS);
}

void Orchestrator::check_tracking_deadline() {
  if (_tracking_stop_ms != 0 && RTOS::get_retained_time_ms() >= _tracking_stop_ms) {
    stop_tracking(TrackingStopReason::Duration);
  }
}

bool Orchestrator::mark_onboarding_done() {
  if (_settings.onboarding_done) {
    return true;
  }
  AG_LOGI(TAG, "mark_onboarding_done");
  GoSettings candidate = _settings;
  candidate.onboarding_done = true;
  return activate_settings_candidate(candidate);
}

void Orchestrator::enter_manufacturing_mode() {
  AG_LOGI(TAG, "enter_manufacturing_mode: skip onboarding, Wi-Fi (ephemeral)");
  _manufacturing_mode = true;
  if (!is_gps_active()) {
    deactivate_gps();
  }
  if (!_svc.serial_command.start()) {
    AG_LOGE(TAG, "failed to start serial command service");
  }
  reconcile_runtime(false);
}

void Orchestrator::arm_fg_learning() {
  AG_LOGI(TAG, "arming fuel-gauge learning run -> reboot into factory path");
  save_factory_settings(_config_store, FactorySettings{FgLearningStage::Charge, 1, 0});
  RTOS::delay_ms(500);
  reboot();
}

// ---------------------------------------------------------------------------
// LED test
// ---------------------------------------------------------------------------

void Orchestrator::run_led_test() {
  if (_svc.ui_manager.is_hardware_test_screen()) {
    AG_LOGW(TAG, "LED test ignored: interactive hardware test owns LEDs");
    return;
  }

  static constexpr uint32_t COLOR_HOLD_MS = 1000;
  static constexpr BackStep LED_TEST_STEPS[] = {
      {BackStep::Effect::Solid, {255, 0, 0}, COLOR_HOLD_MS},
      {BackStep::Effect::Solid, {0, 255, 0}, COLOR_HOLD_MS},
      {BackStep::Effect::Solid, {0, 0, 255}, COLOR_HOLD_MS},
  };
  static constexpr uint8_t LED_TEST_STEP_COUNT =
      static_cast<uint8_t>(sizeof(LED_TEST_STEPS) / sizeof(LED_TEST_STEPS[0]));
  static constexpr uint32_t LED_TEST_DURATION_MS = LED_TEST_STEP_COUNT * COLOR_HOLD_MS;

  AG_LOGI(TAG, "LED test started");
  _svc.led_service.back_set_brightness(LedBrightness::Bright);
  _svc.led_service.touch_set_intensity(TouchLedIntensity::Bright);
  _svc.led_service.touch_set_all(true);
  _svc.led_service.back_play(LED_TEST_STEPS, LED_TEST_STEP_COUNT);
  RTOS::delay_ms(LED_TEST_DURATION_MS);

  _svc.led_service.touch_set_all(false);
  _svc.led_service.back_set_brightness(_settings.back_led_brightness);
  _svc.led_service.touch_set_intensity(_settings.touch_led_intensity);
  update_back_led_indicator();
  AG_LOGI(TAG, "LED test finished");
}

// ---------------------------------------------------------------------------
// Peripheral (hardware) test flow
// ---------------------------------------------------------------------------

void Orchestrator::start_peripheral_test() {
  AG_LOGI(TAG, "peripheral test: start");
  _periph = PeripheralTestState{};
  _periph.active = true;
  _periph.step = PeripheralTestState::Step::BackLed;
  prepare_pm();
  drive_peripheral_actuator();
}

void Orchestrator::drive_peripheral_actuator() {
  using Step = PeripheralTestState::Step;

  PeripheralTestView view{};
  view.kind = PeripheralTestView::Kind::Actuator;

  switch (_periph.step) {
  case Step::BackLed: {
    // Cycle red -> green -> blue so the operator sees the RGB channels.
    static constexpr BackStep BACK_LED_CYCLE[] = {
        {BackStep::Effect::Solid, {255, 0, 0}, 500},
        {BackStep::Effect::Solid, {0, 255, 0}, 500},
        {BackStep::Effect::Solid, {0, 0, 255}, 500},
    };
    _svc.led_service.back_set_brightness(LedBrightness::Bright);
    _svc.led_service.back_play(BACK_LED_CYCLE, 3);
    view.prompt = "Back LED cycling?";
    break;
  }
  case Step::TouchLed:
    // Steady all-on so the operator can visually confirm the touch LEDs.
    _svc.led_service.touch_set_intensity(TouchLedIntensity::Bright);
    _svc.led_service.touch_set_all(true);
    view.prompt = "Touch LEDs on?";
    break;
  case Step::Buzzer:
    _svc.buzzer_service.set_enabled(true);
    _svc.buzzer_service.play(PATTERN_BOOT, PATTERN_BOOT_COUNT);
    view.prompt = "Buzzer beeping?";
    break;
  default:
    return; // not an actuator step
  }

  _svc.ui_manager.set_peripheral_test_view(view);
}

void Orchestrator::peripheral_step_result(bool pass) {
  if (!_periph.active) {
    return;
  }
  using Step = PeripheralTestState::Step;

  switch (_periph.step) {
  case Step::BackLed:
    _periph.back_led = pass;
    _periph.step = _capabilities.supports(BoardFeature::TouchLed) ? Step::TouchLed : Step::Buzzer;
    drive_peripheral_actuator();
    break;
  case Step::TouchLed:
    _periph.touch_led = pass;
    _svc.led_service.touch_set_all(false); // clear the steady touch LEDs
    _periph.step = Step::Buzzer;
    drive_peripheral_actuator();
    break;
  case Step::Buzzer: {
    _periph.buzzer = pass;
    // Actuators done → run the automatic AQ sweep in the producer task.
    _periph.step = Step::WaitingForSensors;
    _svc.led_service.back_off(); // clear the cycle before the AQ phase
    PeripheralTestView view{};
    view.kind = PeripheralTestView::Kind::Testing;
    _svc.ui_manager.set_peripheral_test_view(view);
    try_start_peripheral_sensor_test();
    break;
  }
  default:
    break; // Waiting/Testing/Summary ignore actuator taps
  }
}

void Orchestrator::try_start_peripheral_sensor_test() {
  if (!_periph.active || _periph.step != PeripheralTestState::Step::WaitingForSensors ||
      _pm_state != PmState::Ready || _measurement_pending) {
    return;
  }

  _periph.step = PeripheralTestState::Step::Testing;
  _measurement_pending = true;
  _svc.sensor_producer.request_self_test();
}

void Orchestrator::on_sensor_test_done(const SensorTestResults &results) {
  _measurement_pending = false;

  // Only meaningful while the flow is waiting on the AQ sweep.
  if (!_periph.active || _periph.step != PeripheralTestState::Step::Testing) {
    try_start_peripheral_sensor_test();
    try_refresh();
    sleep_pm_if_idle();
    return;
  }

  _periph.sensors = results;
  _periph.step = PeripheralTestState::Step::Summary;

  const bool touch_led_pass = !_capabilities.supports(BoardFeature::TouchLed) || _periph.touch_led;
  const bool overall = _periph.back_led && touch_led_pass && _periph.buzzer && results.all_pass();
  AG_LOGI(TAG, "peripheral test: summary overall=%s", overall ? "PASS" : "FAIL");

  // Overall pass/fail cue (buzzer + back LED colour).
  _svc.buzzer_service.set_enabled(true);
  if (overall) {
    _svc.led_service.back_solid({0, 255, 0});
    _svc.buzzer_service.play(PATTERN_CHARGE_DONE, PATTERN_CHARGE_DONE_COUNT);
  } else {
    _svc.led_service.back_solid({255, 0, 0});
    _svc.buzzer_service.play(PATTERN_UNPLUG, PATTERN_UNPLUG_COUNT);
  }

  PeripheralTestView view{};
  view.kind = PeripheralTestView::Kind::Summary;
  view.back_led = _periph.back_led;
  view.touch_led = _periph.touch_led;
  view.buzzer = _periph.buzzer;
  view.temp_hum = results.temp_hum_pass;
  view.co2 = results.co2_pass;
  view.pm = results.pm_pass;
  view.tvoc_nox = results.tvoc_nox_pass;
  view.pressure = results.pressure_pass;
  view.overall = overall;
  _svc.ui_manager.set_peripheral_test_view(view);

  // Reached via the event queue (not on_input), so render here.
  update_display(/*wait=*/true);
}

void Orchestrator::finish_peripheral_test() {
  if (!_periph.active) {
    return;
  }
  AG_LOGI(TAG, "peripheral test: finish, restoring hardware");
  _periph.active = false;
  try_refresh();
  sleep_pm_if_idle();

  // Restore LED/buzzer to persisted settings and the selected indicator.
  _svc.led_service.touch_set_all(false); // clear any steady touch LEDs
  _svc.led_service.back_set_brightness(_settings.back_led_brightness);
  _svc.led_service.touch_set_intensity(_settings.touch_led_intensity);
  _svc.buzzer_service.set_enabled(_settings.buzzer_enabled);
  update_back_led_indicator();
}

// ---------------------------------------------------------------------------
// GPS (hardware) test flow
// ---------------------------------------------------------------------------

void Orchestrator::start_gps_test() {

  AG_LOGI(TAG, "gps test: start");
  _gps_test_entry_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  _gps_ttff_ms = GPS_TTFF_PENDING;

  // Ungate the receiver if settings leave GPS inactive; acquisition is idempotent
  // when the task is already running (active tracking).
  if (!is_gps_active()) {
    activate_gps();
  }
  _svc.gps_service.set_posting_interval_ms(static_cast<int>(GPS_TEST_POSTING_INTERVAL_MS));

  update_display();
}

void Orchestrator::trigger_gps_test() {

  const Screen current_screen = _svc.ui_manager.current_screen();
  if (current_screen == Screen::PeripheralTest || current_screen == Screen::AccelTest) {
    AG_LOGW(TAG, "GPS test trigger ignored: another hardware test is active");
    return;
  }
  if (current_screen == Screen::GpsTest) {
    return;
  }

  _svc.ui_manager.set_screen(Screen::GpsTest);
  start_gps_test();
}

void Orchestrator::finish_gps_test() {
  AG_LOGI(TAG, "gps test: finish");
  _svc.gps_service.set_posting_interval_ms(GPS_POSTING_INTERVAL_MS_DEFAULT);
  // Reconcile the receiver against settings: stop it if the test ungated it;
  // leave it running when settings keep GPS active.
  if (!is_gps_active()) {
    deactivate_gps();
  }
  // Restore the selected back LED indicator after the fix cue.
  _svc.led_service.back_set_brightness(_settings.back_led_brightness);
  update_back_led_indicator();
}

// ---------------------------------------------------------------------------
// Accelerometer (hardware) test flow
// ---------------------------------------------------------------------------

void Orchestrator::start_accel_test() {
  AG_LOGI(TAG, "accel test: start");
  AccelService::TestReading reading;
  const bool available = _svc.accel_service.begin_hardware_test(reading);
  _last_accel_poll_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  classify_accel(reading, available);

  // One-shot pass/fail cue on entry (buzzer + back LED), mirroring the
  // peripheral-test overall cue. Lives only here so it fires exactly once per
  // entry; the periodic poll refreshes the screen without re-cueing.
  AG_LOGI(TAG, "accel test: who_am_i=0x%02X read_ok=%d |a|=%u mg -> %s", _accel_who_am_i,
          _accel_read_ok, _accel_magnitude_mg, _accel_pass ? "PASS" : "FAIL");
  _svc.buzzer_service.set_enabled(true);
  if (_accel_pass) {
    _svc.led_service.back_solid({0, 255, 0});
    _svc.buzzer_service.play(PATTERN_CHARGE_DONE, PATTERN_CHARGE_DONE_COUNT);
  } else {
    _svc.led_service.back_solid({255, 0, 0});
    _svc.buzzer_service.play(PATTERN_UNPLUG, PATTERN_UNPLUG_COUNT);
  }

  update_display();
}

void Orchestrator::poll_accel_test() {
  AccelService::TestReading reading;
  const bool available = _svc.accel_service.read_hardware_test(reading);
  classify_accel(reading, available);
  update_display();
}

void Orchestrator::classify_accel(const AccelService::TestReading &reading, bool available) {
  _accel_who_am_i = reading.who_am_i;
  _accel_id_ok = reading.expected_who_am_i != 0 &&
                 accel_identity_ok(reading.who_am_i, reading.expected_who_am_i);
  _accel_reading = reading.sample;
  _accel_read_ok = available && reading.result == AccelReadResult::Ready &&
                   _accel_reading.is_valid() && !_accel_reading.clipped;

  bool magnitude_ok = false;
  if (_accel_read_ok) {
    const float x = _accel_reading.x_mg;
    const float y = _accel_reading.y_mg;
    const float z = _accel_reading.z_mg;
    _accel_magnitude_mg = static_cast<uint16_t>(lroundf(sqrtf(x * x + y * y + z * z)));
    magnitude_ok =
        accel_rest_magnitude_ok(_accel_reading.x_mg, _accel_reading.y_mg, _accel_reading.z_mg);
  } else {
    _accel_magnitude_mg = 0;
  }
  _accel_pass = _accel_id_ok && _accel_read_ok && magnitude_ok;
}

void Orchestrator::finish_accel_test() {
  AG_LOGI(TAG, "accel test: finish");
  // Restore the buzzer enable and the back LED (the cue overrode both).
  _svc.buzzer_service.set_enabled(_settings.buzzer_enabled);
  if (!_svc.accel_service.end_hardware_test()) {
    AG_LOGW(TAG, "failed to finish accelerometer test");
  }
  _svc.led_service.back_set_brightness(_settings.back_led_brightness);
  update_back_led_indicator();
}

void Orchestrator::apply_settings_change() {
  GoSettings candidate = _settings;
  _svc.ui_manager.apply_to_settings(candidate);
  if (!activate_settings_candidate(candidate)) {
    AG_LOGW(TAG, "UI settings update rejected: invalid candidate or settings save failed");
    _svc.ui_manager.sync_settings(_settings);
    request_background_display_update();
  }
}

bool Orchestrator::activate_settings_candidate(const GoSettings &candidate, bool persist,
                                               bool force_persist) {
  const bool settings_changed = !candidate.equals(_settings);
  if (!is_go_settings_valid(candidate)) {
    return false;
  }
  if (!settings_changed && !force_persist) {
    return true;
  }
  if (persist && (settings_changed || force_persist) &&
      !save_go_settings(_config_store, candidate)) {
    return false;
  }

  if (!settings_changed) {
    publish_local_snapshots();
    return true;
  }

  const GoSettings previous_settings = _settings;
  _settings = candidate;
  apply_settings_runtime_delta(previous_settings);
  publish_local_snapshots();
  return true;
}

void Orchestrator::apply_settings_runtime_delta(const GoSettings &previous_settings) {
  const bool was_wifi_fallback = _wifi_fallback;
  if (previous_settings.wifi_enabled != _settings.wifi_enabled) {
    _wifi_fallback = false;
    _wifi_setup_pending = _settings.wifi_enabled && (!tracking_session_active(_tracking_state) ||
                                                     !_svc.wifi.has_saved_networks());
  }
  // Rendering reads UI-owned display preferences.
  _svc.ui_manager.sync_settings(_settings);

  if (!previous_settings.onboarding_done && _settings.onboarding_done && !_manufacturing_mode) {
    _svc.serial_command.stop_receiving();
  }

  const bool was_gps_active = GoRuntimePolicy{previous_settings, _tracking_state}.gps_active();

  reschedule_sensor_timer(previous_settings);

  const bool is_gps_active_now = is_gps_active();
  if (!previous_settings.onboarding_done && _settings.onboarding_done && !_manufacturing_mode &&
      !was_gps_active && _svc.ui_manager.current_screen() != Screen::GpsTest) {
    // Inactive GPS had no worker before onboarding. Its initial job is enough;
    // existing workers use the normal job-change path below.
    if (!_svc.gps_service.start(is_gps_active_now ? 0 : gps_sleep_interval_ms())) {
      AG_LOGE(TAG, "Failed to start GPS task after onboarding");
    }
  } else if (!was_gps_active && is_gps_active_now) {
    activate_gps();
  } else if (!is_gps_active_now && _svc.ui_manager.current_screen() != Screen::GpsTest) {
    deactivate_gps();
  }
  _gps_enabled = _settings.gps_mode != GpsMode::AlwaysOff;

  // Recompute before runtime reconciliation renders, even without a new sensor sample.
  const bool corrected_measures_changed = !measurement_corrections_equal(
      effective_measurement_corrections(previous_settings, _tracking_state, was_wifi_fallback),
      effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback));
  if (corrected_measures_changed) {
    _corrected_measures = apply_measurement_corrections(
        _raw_measures,
        effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback));
  }
  const bool brightness_changed =
      previous_settings.back_led_brightness != _settings.back_led_brightness;
  // An explicit brightness change needs a color even before the first wake measurement.
  if ((corrected_measures_changed || brightness_changed ||
       previous_settings.back_led_indicator != _settings.back_led_indicator) &&
      !_periph.active && _svc.ui_manager.current_screen() != Screen::AccelTest) {
    update_back_led_indicator();
  }

  if (brightness_changed) {
    _svc.led_service.back_set_brightness(_settings.back_led_brightness);
  }
  if (previous_settings.touch_led_intensity != _settings.touch_led_intensity) {
    _svc.led_service.touch_set_intensity(_settings.touch_led_intensity);
  }
  if (previous_settings.buzzer_enabled != _settings.buzzer_enabled) {
    _svc.buzzer_service.set_enabled(_settings.buzzer_enabled);
  }
  if (previous_settings.disable_cloud != _settings.disable_cloud) {
    _svc.cloud.set_disable_cloud(_settings.disable_cloud);
  }
  if (wifi_services_allowed() &&
      previous_settings.local_server_enabled != _settings.local_server_enabled) {
    _svc.wifi.set_power_save_enabled(_manufacturing_mode || !_settings.local_server_enabled);
    (void)activate_local_endpoint();
  }
  if (previous_settings.configuration_control != _settings.configuration_control) {
    _svc.cloud.set_config_fetch_enabled(_settings.configuration_control !=
                                        ConfigurationControl::Local);
  }
  if (previous_settings.co2_abc_days != _settings.co2_abc_days) {
    _svc.sensor_producer.request_co2_abc_period(_settings.co2_abc_days);
  }
  if (previous_settings.tvoc_learning_offset != _settings.tvoc_learning_offset ||
      previous_settings.nox_learning_offset != _settings.nox_learning_offset) {
    _svc.sensor_producer.request_tvoc_nox_learning_offsets(_settings.tvoc_learning_offset,
                                                           _settings.nox_learning_offset);
  }

  if (previous_settings.log_measurements != _settings.log_measurements) {
    if (!_svc.storage_service.finish_measurements()) {
      AG_LOGE(TAG, "measurement log settings-change sync failed");
    }
  }

  if (_svc.ble_service.is_connected()) {
    _svc.ble_service.notify_config(previous_settings, _settings);
  }

  if (previous_settings.wifi_enabled && !_settings.wifi_enabled) {
    _svc.wifi.stop_provisioning();
    if (_bring_up_pending || _provisioning_sensitive_services_paused) {
      leave_session_to_home();
    }
  }
  reconcile_runtime(false);
  request_background_display_update();
}

bool Orchestrator::clear_data() {
  if (tracking_session_active(_tracking_state)) {
    stop_tracking();
  }
  _tracking_timing = TrackingTiming{};

  _svc.ble_service.handle_history_end();
  const bool logs_cleared = _svc.storage_service.clear_measurements();
  _svc.storage_service.clear_cache();
  const bool routes_cleared = _svc.storage_service.clear_routes();

  if (_svc.ble_service.is_connected()) {
    _svc.ble_service.update_status(_latest_power, _latest_gps, _tracking_session_id,
                                   _tracking_state);
  }

  if (routes_cleared && logs_cleared) {
    _svc.ui_manager.show_snackbar("Data cleared");
  } else {
    _svc.ui_manager.show_snackbar("Data clear failed");
  }
  update_display();

  return routes_cleared && logs_cleared;
}

bool Orchestrator::factory_reset(bool preserve_corrections) {
  const bool wait = _svc.ui_manager.current_screen() == Screen::TrackingStatus;
  const bool should_preserve_corrections = preserve_corrections || _manufacturing_mode;
  AG_LOGI(TAG, "factory_reset: preserve_corrections=%d", should_preserve_corrections);

  const MeasurementCorrections corrections = _settings.corrections;

  // Erase temporary cache data and delete all persisted route files.
  const bool data_cleared = clear_data();

  // Erase all saved networks and reset online latches.
  _svc.wifi.clear_credentials();
  _svc.local_api.publish_wifi_rssi(std::nullopt);

  // Delete all stored BLE bond information.
  const bool bonds_cleared = _svc.ble_service.delete_all_bonds();

  if (!data_cleared || !bonds_cleared) {
    _svc.ui_manager.show_snackbar("Factory reset failed");
    update_display();
    return false;
  }

  GoSettings defaults{};
  if (should_preserve_corrections) {
    defaults.corrections = corrections;
  }
  if (!save_pending_tracking_start(_config_store, false) ||
      !activate_settings_candidate(defaults, /*persist=*/true, /*force_persist=*/true)) {
    _svc.ui_manager.show_snackbar("Factory reset failed");
    update_display();
    return false;
  }

  AG_LOGI(TAG, "Factory reset success");

  _behavior = Behavior::Idle;
  _lock_state = LockState::Locked;
  _tracking_state = TrackingState::Idle;
  _tracking_session_id = 0;
  _tracking_timing = TrackingTiming{};
  _last_input_ms = static_cast<uint32_t>(RTOS::get_time_ms());

  _svc.ui_manager.reset_to_home();
  update_display(wait);

  return true;
}

void Orchestrator::save_tag(uint8_t tag_index, const char *tag_label) {
  (void)tag_index;
  (void)tag_label;
  // TODO: persist tag association with current route point via StorageService
  _svc.ui_manager.show_snackbar("Tag saved");
  update_display();
}

void Orchestrator::shutdown(ShipModeRequest reason) {
  AG_LOGI(TAG, "shutdown (reason=%d)", static_cast<int>(reason));
  _shutting_down = true;
  _svc.accel_service.stop();

  // Manufacturing units retain corrections but clear all other settings and
  // Wi-Fi state changed while testing.
  if (_manufacturing_mode) {
    AG_LOGI(TAG, "shutdown: manufacturing mode — reset before power off, preserving corrections");
    factory_reset();
  }

  // Tell a connected BLE client the link is about to drop (and why). Sent
  // early so the fire-and-forget notice drains before BMS ship mode cuts power.
  if (_svc.ble_service.is_connected()) {
    _svc.ble_service.notify_disconnect(disc_reason_for_shutdown(reason));
  }

  // 1. Map shutdown reason to the matching screen variant.
  Screen screen;
  switch (reason) {
  case ShipModeRequest::OverDischarge:
    screen = Screen::ShutdownDischarge;
    break;
  case ShipModeRequest::OverTemperature:
    screen = Screen::ShutdownTemperature;
    break;
  case ShipModeRequest::UnderTemperature:
    screen = Screen::ShutdownTemperatureLow;
    break;
  case ShipModeRequest::None:
  default:
    screen = Screen::ShutdownUser;
    break;
  }
  _svc.ui_manager.set_screen(screen);
  update_display(true); // queue shutdown frame without dropping it
  _svc.display_service.flush();

  // 2. Persist state.
  if (tracking_session_active(_tracking_state)) {
    stop_tracking();
  }
  _svc.storage_service.backup_cache();

  if (!_svc.storage_service.close_measurements()) {
    AG_LOGE(TAG, "measurement log shutdown sync failed");
  }

  // 3. Disable peripherals to reduce power draw before final shutdown.
  _svc.power_service.set_pm_power(false);
  _svc.gps_service.stop();
  if (_settings.back_led_brightness != LedBrightness::Off) {
    _svc.led_service.back_off();
  }

  // 4. Slow down before power cut so the painted reason screen is visible and
  // the BLE disconnect notice and LED-off command can drain.
  RTOS::delay_ms(SHUTDOWN_POWER_OFF_SETTLE_MS);

  // 5. User shutdown on USB reboots into the existing charging-only path.
  if (reason == ShipModeRequest::None &&
      bms_power_source_has_external_input(_latest_power.charger_status.power_source)) {
    RtcAppState state = snapshot_state();
    state.set_flag(RtcAppFlag::ChargingOnlyRequested, true);
    _svc.power_service.save_state(state);
    AG_LOGI(TAG, "shutdown: rebooting into charging-only mode");
    _svc.power_service.reboot();
    return;
  }
  _svc.power_service.shutdown(); // BMS QoN — does not return
}

// ---------------------------------------------------------------------------
// BLE event handlers
// ---------------------------------------------------------------------------

void Orchestrator::on_ble_connected() {
  if (!_svc.ble_service.is_initialized() || !_svc.ble_service.is_connected()) {
    return;
  }
  AG_LOGI(TAG, "BLE client connected");
  reset_ble_idle_timer();

  // Dismiss pairing passkey screen if it was showing
  _svc.ui_manager.dismiss_pairing_passkey();

  // Seed characteristics for the new client (Read is authoritative on connect).
  _svc.ble_service.notify_measures(_raw_measures, _latest_gps, time(nullptr));
  _svc.ble_service.update_status(_latest_power, _latest_gps, _tracking_session_id, _tracking_state);
  _svc.ble_service.update_config(_settings);

  reconcile_connectivity();
  request_background_display_update(/*wait=*/true);
}

void Orchestrator::on_ble_disconnected() {
  if (_svc.ble_service.is_connected()) {
    return;
  }
  AG_LOGI(TAG, "BLE client disconnected");
  _ble_idle_since_ms = 0;
  _svc.ble_service.handle_history_end();
  _svc.ui_manager.dismiss_pairing_passkey();
  if (_setup_session_active && _provisioning_sensitive_services_paused &&
      _svc.wifi.ble_provisioning_attached()) {
    _svc.ui_manager.open_provisioning(ProvisioningTransport::BleAttached);
    update_display(/*wait=*/true);
  }
  reconcile_connectivity();
  request_background_display_update(/*wait=*/true);
}

void Orchestrator::on_ble_auth_complete(bool success) {
  if (!_svc.ble_service.is_initialized() || !_svc.ble_service.is_connected()) {
    return;
  }
  AG_LOGI(TAG, "BLE auth complete: %s", success ? "OK" : "FAILED");

  // Only an encrypted pairing counts as engagement; a failed/empty-PIN attempt
  // leaves onboarding untouched so a retry re-shows a fresh PIN.
  // Short-circuit failures without writing NVS; successful auth proceeds only
  // after the onboarding latch is persisted and activated.
  const bool onboarding_saved = !success || mark_onboarding_done();

  if (_setup_session_active && _provisioning_sensitive_services_paused &&
      _svc.wifi.ble_provisioning_attached()) {
    _svc.ui_manager.open_provisioning(ProvisioningTransport::BleAttached);
    update_display(/*wait=*/true);
    return;
  }
  if (_setup_session_active) {
    if (success && onboarding_saved) {
      leave_session_to_home();
      reconcile_connectivity();
    } else {
      // Back to the first-boot guide (session is boot-originated); keep the
      // session so a retry can succeed or a Menu hold can dismiss.
      _svc.ui_manager.show_getting_started(/*from_boot=*/true);
      update_display(/*wait=*/true);
    }
    return;
  }

  _svc.ui_manager.dismiss_pairing_passkey();
  request_background_display_update(/*wait=*/true);
}

void Orchestrator::on_ble_config_write() {
  uint8_t buf[BLE_WRITE_BUF_SIZE];
  size_t len = _svc.ble_service.take_pending_config_write(buf, sizeof(buf));
  if (len == 0) {
    return;
  }

  // Decode into a copy of current settings (merge approach)
  GoSettings temp = _settings;
  BleConfigDecodeResult result = BleService::decode_config_write(buf, len, temp);

  // A GATT write stores the raw written bytes as the characteristic value, so a
  // READ would otherwise echo the write (a rejected "set", or an "op:cmd"
  // payload). Re-assert the config snapshot as the stored READ value. The "set"
  // success path refreshes it again via notify_config(); command and reject
  // paths rely on this call to keep READ returning the config snapshot.
  _svc.ble_service.update_config(_settings);

  if (releasing_ble()) {
    _svc.ble_service.notify_command_result(
        result.op == BleConfigOp::Set ? BleCommand::Set : result.cmd, false, BLE_VAL_ERR_BUSY);
    return;
  }

  // Reject before adopting any value: unknown key, invalid value, multiple
  // fields (NOTIFY deltas allow one field), then unsupported board hardware.
  if (result.op == BleConfigOp::Set && result.has_unknown_keys) {
    AG_LOGW(TAG, "BLE config set rejected: unknown config key");
    _svc.ble_service.notify_command_result(BleCommand::Set, false, BLE_VAL_ERR_UNKNOWN_CONFIG_KEY);
    return;
  }
  if (result.has_invalid_config_values) {
    AG_LOGW(TAG, "BLE write rejected: invalid config value");
    _svc.ble_service.notify_command_result(result.op == BleConfigOp::Set ? BleCommand::Set
                                                                         : result.cmd,
                                           false, BLE_VAL_ERR_INVALID_CONFIG_VALUE);
    return;
  }
  if (result.op == BleConfigOp::Set && result.recognized_config_key_count > 1) {
    AG_LOGW(TAG, "BLE config set rejected: single field only");
    _svc.ble_service.notify_command_result(BleCommand::Set, false, BLE_VAL_ERR_SINGLE_FIELD_ONLY);
    return;
  }

  bool accepted = false;
  switch (result.op) {
  case BleConfigOp::Set: {
    if (has_go_config_field(result.requested_fields, GoConfigField::TouchLedIntensity) &&
        !_capabilities.supports(BoardFeature::TouchLed)) {
      _svc.ble_service.notify_command_result(BleCommand::Set, false, BLE_VAL_ERR_UNSUPPORTED);
      return;
    }
    AG_LOGI(TAG, "BLE config set");
    if (!is_go_settings_valid(temp)) {
      AG_LOGW(TAG, "BLE config set rejected: invalid complete candidate");
      _svc.ble_service.notify_command_result(BleCommand::Set, false,
                                             BLE_VAL_ERR_INVALID_CONFIG_VALUE);
      return;
    }
    if (!activate_settings_candidate(temp)) {
      AG_LOGW(TAG, "BLE config set rejected: settings save failed");
      _svc.ble_service.notify_command_result(BleCommand::Set, false,
                                             BLE_VAL_ERR_CONFIG_SAVE_FAILED);
      return;
    }
    accepted = true;
    break;
  }
  case BleConfigOp::Command: {
    AG_LOGI(TAG, "BLE command: %d", static_cast<int>(result.cmd));

    switch (result.cmd) {
    case BleCommand::Co2Calibration:
      // Runs asynchronously on the SensorProducer task.
      // Result arrives via Co2CalibrationDone event.
      _svc.ble_service.notify_command_progress(result.cmd);
      _co2_calibration_pending = true;
      _svc.sensor_producer.request_co2_calibration();
      accepted = true;
      break;
    case BleCommand::ClearData: {
      _svc.ble_service.notify_command_progress(result.cmd);
      accepted = true;
      const bool cleared = clear_data();
      _svc.ble_service.notify_command_result(result.cmd, cleared,
                                             cleared ? nullptr : BLE_VAL_ERR_CLEAR_FAILED);
    } break;
    case BleCommand::FactoryReset: {
      _svc.ble_service.notify_command_progress(result.cmd);
      accepted = true;
      const bool reset = factory_reset();
      _svc.ble_service.notify_command_result(result.cmd, reset,
                                             reset ? nullptr : BLE_VAL_ERR_FACTORY_RESET_FAILED);
      if (reset) {
        AG_LOGI(TAG, "Rebooting in 2s");
        RTOS::delay_ms(2000);
        reboot();
      }
    } break;
    case BleCommand::StartTracking: {
      if (tracking_session_active(_tracking_state)) {
        _svc.ble_service.notify_command_result(result.cmd, false, BLE_VAL_ERR_ALREADY_TRACKING);
        break;
      }
      // start_tracking() already fired the inline snackbar + Status notify
      // on failure; just propagate the bool to the command result.
      accepted = true;
      const bool ok = start_tracking(result.duration_minutes);
      _svc.ble_service.notify_command_result(result.cmd, ok,
                                             ok ? nullptr : BLE_VAL_ERR_FLASH_ERROR);
    } break;
    case BleCommand::StopTracking: {
      const bool was_tracking = tracking_session_active(_tracking_state);
      accepted = was_tracking;
      stop_tracking();
      _svc.ble_service.notify_command_result(result.cmd, was_tracking,
                                             was_tracking ? nullptr : BLE_VAL_ERR_NOT_TRACKING);
    } break;
    case BleCommand::PauseTracking:
    case BleCommand::ResumeTracking: {
      if (!tracking_session_active(_tracking_state)) {
        _svc.ble_service.notify_command_result(result.cmd, false, BLE_VAL_ERR_NOT_TRACKING);
        break;
      }
      accepted = true;
      bool ok = false;
      if (result.cmd == BleCommand::PauseTracking) {
        ok = pause_tracking();
      } else {
        ok = resume_tracking();
      }
      _svc.ble_service.notify_command_result(result.cmd, ok,
                                             ok ? nullptr : BLE_VAL_ERR_FLASH_ERROR);
    } break;
    case BleCommand::SetTrackingDuration: {
      const bool ok = set_tracking_duration(result.duration_minutes);
      accepted = ok;
      _svc.ble_service.notify_command_result(result.cmd, ok,
                                             ok ? nullptr : BLE_VAL_ERR_NOT_TRACKING);
      if (ok) {
        update_display();
      }
    } break;
    case BleCommand::ReleaseBle:
      request_ble_release();
      break;
    case BleCommand::SetAiding: {
      const bool has_time = has_aiding_time(result.aiding);
      const bool has_data = has_aiding_position(result.aiding) || has_time;
      const bool time_was_valid = is_utc_time_valid(time(nullptr));
      accepted = has_data;
      if (has_data) {
        _svc.gps_service.set_aiding_data(result.aiding);
      }
      if (has_time) {
        // GPSService might delay the execution, hence if time available, still can sync it
        RTOS::set_system_time_from_epoch(result.aiding.epoch_s);
        if (time_was_valid != is_utc_time_valid(time(nullptr))) {
          request_background_display_update();
        }
      }
      _svc.ble_service.notify_command_result(result.cmd, has_data,
                                             has_data ? nullptr : BLE_VAL_ERR_NO_AIDING_DATA);
    } break;
    case BleCommand::Set:
      // Not reachable via Command op — handled above as config-set rejection
      break;
    case BleCommand::Unknown:
      AG_LOGW(TAG, "BLE unknown command");
      _svc.ble_service.notify_command_result(result.cmd, false, BLE_VAL_ERR_UNKNOWN_COMMAND);
      break;
    }
    break;
  }
  case BleConfigOp::Invalid:
    AG_LOGW(TAG, "BLE config write: invalid CBOR");
    break;
  }
  if (accepted) {
    reset_ble_idle_timer();
  }
}

void Orchestrator::on_ble_history_write() {
  uint8_t buf[BLE_WRITE_BUF_SIZE];
  size_t len = _svc.ble_service.take_pending_history_write(buf, sizeof(buf));
  if (len == 0) {
    return;
  }

  if (releasing_ble()) {
    _svc.ble_service.notify_history_error(BLE_VAL_ERR_BUSY);
    return;
  }
  BleHistoryDecodeResult result = BleService::decode_history_write(buf, len);

  // Reject the blocking export reads while the provisioning radio is active
  // so provisioning notifies aren't starved; control/cleanup ops still run.
  if ((_svc.wifi.is_provisioning() || _setup_session_active) &&
      (result.op == BleHistoryOp::List || result.op == BleHistoryOp::Start ||
       result.op == BleHistoryOp::Fill)) {
    AG_LOGW(TAG, "history export rejected — provisioning radio active");
    _svc.ble_service.notify_history_error(BLE_VAL_ERR_BUSY);
    return;
  }

  bool accepted = false;
  switch (result.op) {
  case BleHistoryOp::List:
    accepted = true;
    AG_LOGI(TAG, "BLE history: list");
    if (result.measurement_log) {
      _svc.ble_service.handle_measurement_list(result.after);
    } else {
      _svc.ble_service.handle_history_list();
    }
    break;
  case BleHistoryOp::Start:
    accepted = true;
    AG_LOGI(TAG, "BLE history: start session %" PRIu32, result.session_id);
    if (result.measurement_log) {
      _svc.ble_service.handle_measurement_start(result.session_id);
    } else {
      _svc.ble_service.handle_history_start(result.session_id);
    }
    break;
  case BleHistoryOp::Fill:
    accepted = true;
    AG_LOGI(TAG, "BLE history: fill %u points", static_cast<unsigned>(result.point_count));
    _svc.ble_service.handle_history_fill(result.point_indices, result.point_count);
    break;
  case BleHistoryOp::End:
    accepted = true;
    AG_LOGI(TAG, "BLE history: end");
    _svc.ble_service.handle_history_end();
    break;
  case BleHistoryOp::Delete:
    AG_LOGI(TAG, "BLE history: delete session %" PRIu32, result.session_id);
    if (result.measurement_log) {
      accepted = true;
      _svc.ble_service.handle_measurement_delete(result.session_id);
    } else if (tracking_session_active(_tracking_state) &&
               _tracking_session_id == result.session_id) {
      _svc.ble_service.notify_history_error(BLE_VAL_ERR_SESSION_ACTIVE);
    } else {
      accepted = true;
      _svc.ble_service.handle_history_delete(result.session_id);
      _svc.ble_service.update_status(_latest_power, _latest_gps, _tracking_session_id,
                                     _tracking_state);
    }
    break;
  case BleHistoryOp::Invalid:
    AG_LOGW(TAG, "BLE history write: invalid CBOR");
    break;
  }
  if (accepted) {
    reset_ble_idle_timer();
  }
  reconcile_connectivity();
}

void Orchestrator::on_ble_pairing_request(uint32_t passkey) {
  AG_LOGI(TAG, "BLE pairing request: passkey=%06" PRIu32, passkey);
  _svc.ui_manager.show_pairing_passkey(passkey);
  // Fire-once edge: block so a worker-busy drop can't leave the passkey
  // unpainted until touch.
  update_display(/*wait=*/true);
}

void Orchestrator::init_ble_if_available() {
  if (!ble_needed() || wifi_cleanup_pending() || wifi_active() || _svc.wifi.is_provisioning()) {
    return;
  }
  if (!_svc.ble_service.set_connectable(true)) {
    stop_ble();
    return;
  }
  if (_svc.ble_service.is_initialized()) {
    return; // already running
  }

  log_heap(TAG, "ble.init:pre");
  // Register data + Device Information, then OTA before advertising.
  if (!_svc.ble_service.init_stack_and_register(_serial, STATIONARY_AGO_MODEL_CODE,
                                                _svc.board.firmware_version())) {
    AG_LOGE(TAG, "BLE stack init/register failed");
    return;
  }
  if (!_svc.wifi.attach_ble_provisioning()) {
    AG_LOGE(TAG, "provisioning registration failed");
    _svc.ble_service.deinit();
    return;
  }

  // Co-register OTA between the register phase and advertising. Non-fatal on
  // failure: drop any partial registration, advertise without OTA.
  bool ota_ready = _svc.ota.setup_ble();
  if (!ota_ready) {
    AG_LOGW(TAG, "OTA setup failed — advertising without OTA");
    _svc.ota.teardown_ble(); // idempotent
  } else {
    // Forward central disconnects to OTA synchronously (host task) so an
    // in-flight transfer aborts before advertising restarts.
    _svc.ble_service.set_disconnect_observer(
        [this](uint16_t, int) { _svc.ota.handle_disconnect(); });
  }

  if (!_svc.ble_service.start_advertising()) {
    AG_LOGE(TAG, "BLE start_advertising failed");
    if (ota_ready) {
      // Roll back so neither the observer nor OTA outlives the released server.
      _svc.ble_service.set_disconnect_observer(nullptr);
      _svc.ota.teardown_ble();
    }
    _svc.wifi.detach_ble_provisioning();
    _svc.ble_service.deinit();
  }
  log_heap(TAG, "ble.init:post");
}

// ---------------------------------------------------------------------------
// Wi-Fi
// ---------------------------------------------------------------------------

void Orchestrator::enter_wifi() {
  if (tracking_session_active(_tracking_state) || wifi_cleanup_pending()) {
    return;
  }
  _wifi_setup_pending = false;
  if (_manufacturing_mode) {
    stop_ble();
  }
  const bool attached = _svc.ble_service.is_initialized();
  _connectivity = attached ? ConnectivityState::Ble : ConnectivityState::Wifi;
  log_heap(TAG, "wifi.enter:enter");
  // Initialize lazily when Wi-Fi is requested. Re-entry is idempotent.
  _svc.board.init_wifi_subsystem();
  _svc.wifi.set_power_save_enabled(_manufacturing_mode || !_settings.local_server_enabled);
  log_heap(TAG, "wifi.enter:after-init");

  // Silent unlock + snackbar clear.  Required so a cold-boot Locked
  // device can interact with the session screens (Info / Provisioning),
  // and so leftover snackbars cannot leak onto session screens or fire
  // when we eventually return to Home.  Idempotent — see
  // begin_session_if_needed().
  begin_session_if_needed();

  _bring_up_pending = true;
  _local_api_activation_retry_deadline_ms = 0;
  _svc.local_api.set_access(ConfigAccess::Disabled);

  // Configure cloud state now; defer start() to the first-online callback
  // so the heap-heavy task doesn't exist during provisioning.
  _cloud_first_post_pending = true;
  _svc.cloud.set_disable_cloud(_settings.disable_cloud);
  _svc.cloud.set_config_fetch_enabled(_settings.configuration_control !=
                                      ConfigurationControl::Local);

  if (_manufacturing_mode) {
    AG_LOGI(TAG, "wifi: manufacturing — trying default Wi-Fi");
    _svc.ui_manager.show_info("Trying default Wi-Fi...");
    _svc.wifi.try_default_fallback_credentials();
  } else if (_svc.wifi.has_saved_networks()) {
    const WifiStaticIpConfig *ip = _settings.static_ip.ip != 0 ? &_settings.static_ip : nullptr;
    AG_LOGI(TAG, "wifi: saved credentials %s static IP", ip != nullptr ? "with" : "without");
    _svc.ui_manager.show_info("Connecting to saved Wi-Fi...");
    _svc.wifi.connect_with_saved_credentials(ip, /*retain_for_ble=*/attached);
  } else {
    AG_LOGI(TAG, "wifi: no credentials — opening provisioning");
    enter_provisioning_page(attached ? ProvisioningTransport::BleAttached
                                     : ProvisioningTransport::BleOnly);
    return;
  }

  // Full refresh — entering the setup session boundary.  wait=true so
  // the Info frame is queued even if the worker is still painting a
  // prior frame.
  update_display(/*wait=*/true);
}

void Orchestrator::begin_session_if_needed() {
  if (_setup_session_active) {
    return; // Already inside the session (Info -> Provisioning transition).
  }
  _setup_session_active = true;

  // Silent unlock — no snackbar, no display side effect.  Guarantees a
  // cold-boot Locked device can interact with the session screens, and
  // prevents the leave-to-Home transition from firing the "Unlocked"
  // snackbar on success.
  _lock_state = LockState::Unlocked;
  _last_input_ms = static_cast<uint32_t>(RTOS::get_time_ms());

  // Clear any pending snackbar so a leftover "Locked", "Unlocked",
  // or stale "Wi-Fi connected" cannot leak onto the session
  // screens or fire when the device eventually returns to Home.
  _svc.ui_manager.show_snackbar(nullptr);
  _snackbar_refresh_deadline_ms = 0;
  _display_feedback_pending = false;
}

void Orchestrator::enter_provisioning_page(ProvisioningTransport transport) {
  if (tracking_session_active(_tracking_state) || wifi_cleanup_pending() || releasing_ble() ||
      _svc.ota.is_ble_active() || _ota_committed) {
    return;
  }
  if (transport == ProvisioningTransport::BleAttached) {
    _connectivity = ConnectivityState::Ble;
  } else {
    stop_ble();
    _connectivity = ConnectivityState::Wifi;
  }
  _wifi_setup_pending = false;
  AG_LOGI(TAG, "enter_provisioning_page: transport=%u", static_cast<unsigned>(transport));
  _local_api_activation_retry_deadline_ms = 0;
  _svc.local_api.set_access(ConfigAccess::Disabled);
  discard_local_requests("entering provisioning");
  // Idempotent — no-op if Info already set up the session; otherwise
  // performs silent unlock + snackbar clear for direct entry without credentials.
  begin_session_if_needed();

  // Stop the on-Info bring-up arm from acting on any further events
  // (a late WifiConnected post-handoff would otherwise try to render
  // "Connected!" on the wrong screen).
  _bring_up_pending = false;

  pause_provisioning_sensitive_services();
  _svc.ui_manager.open_provisioning(transport);
  log_heap(TAG, "prov.enter-page:pre");
  _svc.wifi.start_provisioning(transport);
  log_heap(TAG, "prov.enter-page:post");
  // Full refresh — session boundary, or Info -> Provisioning jump (the
  // refresh policy in DisplayService::update() picks Full in both cases).
  update_display(/*wait=*/true);
}

void Orchestrator::rebase_periodic_clocks() {
  const uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  _last_measurement_ms = now;
  _last_bms_poll_ms = now;
  _last_bms_status_poll_ms = now;
  // _last_ext_wdt_ms is deliberately not rebased — ext WDT was not paused.
  // _last_input_ms is set by lock()/unlock() and on_input(); not touched here.
}

void Orchestrator::leave_session_to_home() {
  AG_LOGI(TAG, "leave_session_to_home");
  _svc.ui_manager.set_provisioning_connected(0);
  _svc.ui_manager.reset_to_home();
  _bring_up_pending = false;

  // Fresh battery snapshot before resume requests an immediate measurement.
  _latest_power =
      _svc.power_service.poll_bms(_first_measurement_done && !_raw_measures.pm_a.is_pm_25_valid());

  // Keep _setup_session_active = true through resume so any background
  // render path (e.g. the immediate measurement that resume requests, a
  // stray BLE-status event) still no-ops through the suppression gate.
  // Cleared just before the final blocking render below.
  resume_provisioning_sensitive_services(); // no-op if not paused (Info exit)
  rebase_periodic_clocks();

  // Silent unlock — page already showed success; no "Unlocked" snackbar.
  _lock_state = LockState::Unlocked;
  _last_input_ms = static_cast<uint32_t>(RTOS::get_time_ms());

  _setup_session_active = false; // gate cleared after teardown completes
  update_display(true);
  _svc.display_service.flush(); // paint completes before caller returns
}

void Orchestrator::cancel_wifi_setup() {
  AG_LOGI(TAG, "cancel_wifi_setup");
  _svc.ui_manager.set_provisioning_connected(0);
  // Render Home after the setup transport has been released.
  _svc.ui_manager.reset_to_home();
  _bring_up_pending = false;
  _latest_power =
      _svc.power_service.poll_bms(_first_measurement_done && !_raw_measures.pm_a.is_pm_25_valid());

  // Keep _setup_session_active = true through runtime reconciliation so any
  // background-render path that fires mid-teardown (resume's immediate
  // measurement, a stray BLE event during init_ble_if_available()) still
  // no-ops through the suppression gate.
  GoSettings candidate = _settings;
  candidate.wifi_enabled = false;
  if (!activate_settings_candidate(candidate)) {
    _svc.ui_manager.show_snackbar("Settings save failed");
    return;
  }
  if (_setup_session_active) {
    _svc.wifi.stop_provisioning();
    leave_session_to_home();
  }
  reconcile_connectivity();
  update_display(/*wait=*/true); // Ensure the Home frame is painted.
  _svc.display_service.flush();  // paint completes before caller returns
}

void Orchestrator::on_wifi_connected(uint32_t ip) {
  AG_LOGI(TAG, "wifi connected: ip=0x%08x", static_cast<unsigned>(ip));
  if (!wifi_connection_allowed()) {
    return; // Ignore stale events after the station is stopped or no longer wanted.
  }
  if (_svc.wifi.is_provisioning()) {
    return; // provisioning owns the shared listener until its Connected handoff
  }

  _wifi_fallback = false;
  _corrected_measures = apply_measurement_corrections(
      _raw_measures, effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback));
  _svc.local_api.publish_measurement_snapshot(_corrected_measures);

  if (_bring_up_pending) {
    // Initial Wi-Fi bring-up STA success: show "Connected!\n<ip>"
    // on Screen::Info, hold STA_RESULT_HOLD_MS post-paint, then leave
    // the session to Home unlocked.  No snackbar — the on-page text
    // already conveys success.
    _bring_up_pending = false;

    char ip_str[16];
    format_ipv4_be(ip, ip_str);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "Connected!\n%s", ip_str);
    _svc.ui_manager.show_info(buf);
    update_display(/*wait=*/true); // queue the success frame, no drop
    _svc.display_service.flush();  // wait until paint completes
    RTOS::delay_ms(STA_RESULT_HOLD_MS);

    leave_session_to_home();
  } else if (wifi_services_allowed() && !_setup_session_active &&
             _svc.ui_manager.current_screen() == Screen::Home) {
    // Post-online reconnect on Home — keep the existing snackbar.
    AG_LOGI(TAG, "wifi reconnected");
    _svc.ui_manager.show_snackbar("Wi-Fi connected");
    update_display();
  }
  reconcile_connectivity();
  if (!wifi_services_allowed()) {
    return;
  }
  start_wifi_services();
}

void Orchestrator::start_wifi_services() {
  activate_local_endpoint();
  // Arm after IP acquisition or return from BLE ownership with a retained station.
  // start() is idempotent (no-op on reconnect, heap-claim on first call).
  _svc.cloud.set_disable_cloud(_settings.disable_cloud);
  _svc.cloud.set_config_fetch_enabled(_settings.configuration_control !=
                                      ConfigurationControl::Local);
  if (!_svc.cloud.start()) {
    AG_LOGE(TAG, "cloud.start() failed; cloud transport offline");
    return;
  }
  _svc.cloud.arm(_cloud_first_post_pending);
  _cloud_first_post_pending = false;
  log_heap(TAG, "wifi.services:after-cloud-start");
}

void Orchestrator::on_wifi_disconnected(WifiDisconnectReason reason) {
  AG_LOGI(TAG, "wifi disconnected: %s", wifi_disconnect_reason_to_string(reason));
  log_heap(TAG, "wifi.disconnected:enter");
  if (!wifi_connection_allowed()) {
    return;
  }
  _local_api_activation_retry_deadline_ms = 0;
  _svc.local_api.publish_wifi_rssi(std::nullopt);

  // Disarm before policy routing; skip requested_by_user (own teardown).
  if (reason != WifiDisconnectReason::requested_by_user) {
    _svc.cloud.disarm();
  }

  if (!_manufacturing_mode) {
    if (reason == WifiDisconnectReason::requested_by_user) {
      return;
    }
    if (_bring_up_pending && _setup_session_active) {
      enter_provisioning_page(_svc.ble_service.is_initialized() ? ProvisioningTransport::BleAttached
                                                                : ProvisioningTransport::BleOnly);
      return;
    }
    // Spend an armed connection window regardless of failure reason or wake cause.
    if (!_svc.wifi.is_connecting() && (_wifi_fallback || !_svc.wifi.has_been_online())) {
      enter_wifi_fallback();
    } else {
      const WifiStaticIpConfig *ip = _settings.static_ip.ip != 0 ? &_settings.static_ip : nullptr;
      _svc.wifi.schedule_reconnect(ip);
      update_display();
    }
    return;
  }

  if (_svc.wifi.has_been_online()) {
    if (reason != WifiDisconnectReason::requested_by_user) {
      const WifiStaticIpConfig *ip = _settings.static_ip.ip != 0 ? &_settings.static_ip : nullptr;
      _svc.wifi.schedule_reconnect(ip);
      update_display();
    }
    return;
  }

  // Early failures leave the bounded factory attempt armed. Only its expiry
  // ends the session; a successful IP routes through runtime policy above.
  if (reason == WifiDisconnectReason::requested_by_user || _svc.wifi.is_connecting()) {
    return;
  }
  AG_LOGW(TAG, "manufacturing Wi-Fi timed out; showing failure before reboot");
  _bring_up_pending = false;
  _svc.wifi.shutdown();
  _svc.ui_manager.show_info("Wi-Fi connection failed");
  update_display(/*wait=*/true);
  _svc.display_service.flush();
  RTOS::delay_ms(STA_RESULT_HOLD_MS);
  reboot();
}

void Orchestrator::on_provisioning_state_changed(const ProvisioningEventPayload &payload) {
  const auto event = static_cast<ProvisioningEvent>(payload.event);
  AG_LOGI(TAG, "provisioning event=%u transport=%u", static_cast<unsigned>(event),
          payload.transport);

  const bool attached =
      static_cast<ProvisioningTransport>(payload.transport) == ProvisioningTransport::BleAttached;
  if (attached && !_svc.wifi.ble_provisioning_attached()) {
    return;
  }
  if (attached && event == ProvisioningEvent::Stopped) {
    return; // GATT teardown is not cancellation of an on-device setup session.
  }
  // Onboarding also owns a setup session, but only Wi-Fi setup pauses services.
  if (attached && (!_setup_session_active || !_provisioning_sensitive_services_paused)) {
    if (event == ProvisioningEvent::Connected) {
      GoSettings candidate = _settings;
      candidate.disable_cloud = payload.disable_cloud;
      candidate.static_ip = payload.static_ip;
      if (payload.disable_cloud && _settings.configuration_control == ConfigurationControl::Cloud) {
        candidate.configuration_control = ConfigurationControl::Local;
      }
      if (!activate_settings_candidate(candidate)) {
        AG_LOGW(TAG, "attached provisioning metadata save failed");
      }
      _wifi_fallback = false;
      _svc.wifi.finish_ble_provisioning();
      reset_ble_idle_timer();
      on_wifi_connected(payload.ip);
      reconcile_connectivity();
    } else if (event == ProvisioningEvent::ConnectFailed) {
      _svc.wifi.finish_ble_provisioning();
      reset_ble_idle_timer();
      on_wifi_disconnected(WifiDisconnectReason::connection_lost);
      reconcile_connectivity();
    }
    return;
  }

  switch (event) {
  case ProvisioningEvent::Started:
    // Transport up; payload carries which one (post-switch update).
    _svc.ui_manager.set_provisioning_transport(
        static_cast<ProvisioningTransport>(payload.transport));
    _svc.ui_manager.set_provisioning_ui_state(ProvisioningUiState::WaitingForCredentials);
    update_display();
    break;

  case ProvisioningEvent::Connecting:
    _svc.ui_manager.set_provisioning_ui_state(ProvisioningUiState::Connecting);
    update_display();
    break;

  case ProvisioningEvent::ConnectFailed:
    if (attached) {
      _svc.wifi.finish_ble_provisioning();
    }
    _svc.ui_manager.set_provisioning_ui_state(ProvisioningUiState::ConnectFailed);
    update_display();
    break;

  case ProvisioningEvent::Connected: {
    _wifi_fallback = false;
    _corrected_measures = apply_measurement_corrections(
        _raw_measures,
        effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback));
    GoSettings candidate = _settings;
    candidate.disable_cloud = payload.disable_cloud;
    candidate.static_ip = payload.static_ip;
    if (payload.disable_cloud && _settings.configuration_control == ConfigurationControl::Cloud) {
      candidate.configuration_control = ConfigurationControl::Local;
    }
    const bool settings_saved = activate_settings_candidate(candidate);
    if (!settings_saved) {
      AG_LOGW(TAG, "stationary provisioning metadata save failed");
    }

    // Render "Connected! a.b.c.d" on the Provisioning page first.  The
    // wait=true + flush() pair guarantees the success frame is painted
    // before stop_provisioning()'s internal POST_CONNECT_HOLD_MS (~1.5 s)
    // starts running against the prior frame.
    _svc.ui_manager.set_provisioning_connected(payload.ip);
    _svc.ui_manager.set_provisioning_ui_state(ProvisioningUiState::Connected);
    update_display(/*wait=*/true);
    _svc.display_service.flush();

    // Tear down the provisioning transport.  ProvisioningManager::stop()
    // blocks for POST_CONNECT_HOLD_MS (~1.5 s) when called after
    // Connected, which doubles as the on-page hold now that the success
    // page is actually visible.  No snackbar — the page already shows it.
    if (attached) {
      RTOS::delay_ms(STA_RESULT_HOLD_MS);
    }
    _svc.wifi.stop_provisioning();
    leave_session_to_home();
    if (!attached) {
      _connectivity = ConnectivityState::DelayToBle;
      _connectivity_deadline_ms = static_cast<uint32_t>(RTOS::get_time_ms());
    }
    reconcile_connectivity();
    break;
  }

  case ProvisioningEvent::Stopped:
    // User abort, timeout, or transport-switch start failure. With no
    // prior online state, disable Wi-Fi so the device is never
    // stranded on the Provisioning screen with no active transport.
    if (!_svc.wifi.has_been_online()) {
      cancel_wifi_setup();
    }
    break;
  }
}

bool Orchestrator::activate_local_endpoint() {
  if (!wifi_services_allowed() || _svc.wifi.is_provisioning()) {
    _local_api_activation_retry_deadline_ms = 0;
    return false;
  }
  if (_manufacturing_mode || !_settings.local_server_enabled) {
    _local_api_activation_retry_deadline_ms = 0;
    _svc.local_api.set_access(ConfigAccess::Disabled);
    discard_local_requests("local server disabled");
    // Also release any listener retained by the provisioning handoff.
    _svc.wifi.stop_local_endpoint();
    return false;
  }
  if (!_svc.wifi.is_online()) {
    _local_api_activation_retry_deadline_ms = 0;
    return false;
  }

  if (!_svc.wifi.ensure_local_http()) {
    _svc.local_api.set_access(ConfigAccess::Disabled);
    _local_api_activation_retry_deadline_ms =
        static_cast<uint32_t>(RTOS::get_time_ms()) + LOCAL_API_ACTIVATION_RETRY_MS;
    return false;
  }

  publish_local_wifi_snapshot();
  _svc.local_api.set_access(ConfigAccess::ReadWrite);

  if (!_svc.wifi.ensure_local_mdns()) {
    _local_api_activation_retry_deadline_ms =
        static_cast<uint32_t>(RTOS::get_time_ms()) + LOCAL_API_ACTIVATION_RETRY_MS;
    return false;
  }

  _local_api_activation_retry_deadline_ms = 0;
  return true;
}

void Orchestrator::publish_local_snapshots() {
  _svc.local_api.publish_config_snapshot(_settings);
  _svc.local_api.publish_measurement_snapshot(_corrected_measures);
}

void Orchestrator::publish_local_wifi_snapshot() {
  if (!_svc.wifi.is_online()) {
    _svc.local_api.publish_wifi_rssi(std::nullopt);
    return;
  }

  const int rssi = _svc.wifi.rssi();
  _svc.local_api.publish_wifi_rssi(rssi == WIFI_RSSI_INVALID ? std::nullopt
                                                             : std::optional<int>{rssi});
}

void Orchestrator::discard_local_requests(const char *reason) {
  const size_t discarded = _svc.local_api.clear_requests();
  if (discarded != 0) {
    AG_LOGW(TAG, "discarded %u local API requests: %s", static_cast<unsigned>(discarded), reason);
  }
}

void Orchestrator::pause_provisioning_sensitive_services() {
  if (_provisioning_sensitive_services_paused) {
    return;
  }
  AG_LOGI(TAG, "pausing network-sensitive services");
  clear_refresh();
  _svc.sensor_producer.stop(/*sleep_pm=*/true);
  _co2_calibration_pending = false; // Stopping the worker also cancels calibration work.
  _measurement_pending = false;
  _pm_state = PmState::Asleep;
  finish_peripheral_test();
  _svc.gps_service.stop(); // Leave receiver state unchanged during provisioning.
  _svc.power_service.set_pm_power(false);
  _provisioning_sensitive_services_paused = true;
  log_heap(TAG, "prov.pause-sensitive:exit");
}

void Orchestrator::resume_provisioning_sensitive_services() {
  if (!_provisioning_sensitive_services_paused) {
    return;
  }
  AG_LOGI(TAG, "resuming network-sensitive services");
  _svc.power_service.set_pm_power(true);
  _svc.sensor_producer.start();
  _pm_state = PmState::Preparing;
  const bool gps_active = is_gps_active() || (_manufacturing_mode &&
                                              _svc.ui_manager.current_screen() == Screen::GpsTest);
  if (!_manufacturing_mode || gps_active) {
    const uint32_t initial_gps_sleep_ms = gps_active ? 0 : gps_sleep_interval_ms();
    if (!_svc.gps_service.start(initial_gps_sleep_ms)) {
      AG_LOGE(TAG, "Failed to restart GPS task after provisioning");
    }
  }
  _provisioning_sensitive_services_paused = false;
  // One immediate measurement so the display refreshes promptly after
  // the resume rather than waiting for the next scheduled tick.
  start_measurement(MeasurementOrigin::Scheduled);
  log_heap(TAG, "prov.resume-sensitive:exit");
}

// ---------------------------------------------------------------------------
// OTA
// ---------------------------------------------------------------------------

bool Orchestrator::wifi_ota_allowed() const {
  return !tracking_session_active(_tracking_state) && wifi_services_allowed() &&
         _svc.wifi.is_online() && !_setup_session_active && !_settings.disable_cloud;
}

void Orchestrator::on_wifi_ota_available() {
  if (!wifi_ota_allowed()) {
    if (wifi_services_allowed() && _svc.wifi.is_online()) {
      _svc.cloud.arm(/*fire_now=*/false);
    }
    return;
  }

  // Cloud disarmed itself after the probe. Keep the existing blocking transfer.
  _ota_committed = false;
  _svc.power_service.reset_ext_watchdog();
  log_heap(TAG, "ota.wifi-download:enter");
  const OtaStatus status = _svc.ota.run_wifi_check([this] { on_ota_download_started(); });
  log_heap(TAG, "ota.wifi-download:return");
  finish_ota(status);
}

void Orchestrator::enter_ota() {
  AG_LOGI(TAG, "enter_ota: quiescing services for OTA");
  log_heap(TAG, "ota.commit:enter");
  if (wifi_active()) {
    _local_api_access_before_ota = _svc.local_api.access();
    _local_api_access_gated_for_ota = true;
    if (_local_api_access_before_ota == ConfigAccess::ReadWrite) {
      _svc.local_api.set_access(ConfigAccess::ReadOnly);
    }
    discard_local_requests("entering committed OTA");
  }
  pause_provisioning_sensitive_services(); // pause sensor/GPS tasks, drop PM rail

  // Disarm cloud (parks the task, heap kept; resume is a plain arm()). Not
  // stop() — avoids heap churn for no real gain. See docs/cloud_service.md.
  if (wifi_active()) {
    _svc.cloud.disarm();
  }
  // BLE traffic is suppressed implicitly (loop blocked).

  _svc.power_service.reset_ext_watchdog(); // cover the gap to the first tick
  log_heap(TAG, "ota.commit:exit");
}

void Orchestrator::paint_updating_firmware() {
  _svc.ui_manager.show_info("Updating firmware...");
  update_display(/*wait=*/true);
  _svc.display_service.flush();
}

void Orchestrator::on_ota_download_started() {
  // First WiFi Downloading tick (real image): commit the deferred quiesce + paint.
  log_heap(TAG, "ota.download-start:enter");
  enter_ota();
  paint_updating_firmware();
  _ota_committed = true;
  log_heap(TAG, "ota.download-start:exit");
}

void Orchestrator::finish_ota(OtaStatus status) {
  AG_LOGI(TAG, "finish_ota: status=%u", static_cast<unsigned>(status));
  log_heap(TAG, "ota.finish:enter");
  switch (status) {
  case OtaStatus::Ok:
    // Render "Restarting…" before the reboot tears the panel worker down.
    _svc.ui_manager.show_info("Restarting...");
    update_display(/*wait=*/true);
    _svc.display_service.flush();
    reboot(); // does not return
    return;
  case OtaStatus::UpToDate:
  case OtaStatus::Declined:
    exit_ota(nullptr); // silent resume
    break;
  case OtaStatus::Aborted:
    exit_ota("Update cancelled"); // explicit phone ABORT only
    break;
  case OtaStatus::TransportError:
  case OtaStatus::FlashError:
  case OtaStatus::InvalidImage:
  case OtaStatus::ServerError:
  case OtaStatus::InvalidArgument:
    exit_ota("Update failed");
    break;
  }
}

void Orchestrator::exit_ota(const char *snackbar) {
  if (_ota_committed) {
    // Drain first — events buffered during the blocked transfer are obsolete,
    // and draining before resume keeps the resume's own events.
    Event drop{};
    while (RTOS::queue_receive(_event_queue, &drop, 0)) {
    }

    resume_provisioning_sensitive_services(); // restart PM/sensor/GPS + 1 measurement
    rebase_periodic_clocks();

    if (_local_api_access_gated_for_ota) {
      _svc.local_api.set_access(_local_api_access_before_ota);
      _local_api_access_gated_for_ota = false;
    }

    // Cloud was only disarmed; re-arm when still online (no start() needed).
    if (wifi_services_allowed() && _svc.wifi.is_online()) {
      _svc.cloud.arm(/*fire_now=*/false);
    }

    // Snackbar before render (update_display reads it); replace the stuck frame.
    _svc.ui_manager.show_snackbar(snackbar); // nullptr = silent
    _svc.ui_manager.reset_to_home();
    update_display(/*wait=*/true);
    _ota_committed = false;
  } else {
    // Lightweight resume (speculative check, never quiesced): no drain —
    // buffered events are real user intent, not OTA debris.
    resume_provisioning_sensitive_services(); // guarded no-op

    if (wifi_services_allowed() && _svc.wifi.is_online()) {
      _svc.cloud.arm(/*fire_now=*/false); // re-arm (only disarmed)
    }

    // Render over the current screen only if a check failure set a snackbar.
    if (snackbar != nullptr) {
      _svc.ui_manager.show_snackbar(snackbar);
      update_display(/*wait=*/true);
    }
  }
  reconcile_connectivity();
  log_heap(TAG, "ota.finish:exit");
}

// ---------------------------------------------------------------------------
// Display
// ---------------------------------------------------------------------------

bool Orchestrator::update_display() { return update_display(false); }

bool Orchestrator::update_display(bool wait) {
  _svc.ui_manager.sync_tracking_state(_tracking_state);
  uint32_t now_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  _svc.ui_manager.clear_expired_snackbar(now_ms);
  BuildContext ctx = build_context();
  DisplayValues values = _svc.ui_manager.build_values(ctx);
  const bool has_snackbar = values.snackbar_text != nullptr;
  const bool snackbar_pending = _svc.ui_manager.snackbar_pending();
  if (!has_snackbar || snackbar_pending || _svc.ui_manager.snackbar_persistent()) {
    // A replaced or dismissed message must not inherit the old expiry refresh.
    _snackbar_refresh_deadline_ms = 0;
  }
  const bool accepted = _svc.display_service.update(values, wait);
  const uint32_t submitted_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  if (accepted) {
    _display_feedback_pending = false;
    _display_has_snackbar = has_snackbar;
    if (has_snackbar && _svc.ui_manager.mark_snackbar_submitted(submitted_ms)) {
      _snackbar_refresh_deadline_ms = submitted_ms + SNACKBAR_DURATION_MS + SNACKBAR_CLEAR_GRACE_MS;
      if (_snackbar_refresh_deadline_ms == 0) {
        _snackbar_refresh_deadline_ms = 1; // Zero is reserved for inactive.
      }
    }
    AG_LOGI(TAG, "display update done");
  } else {
    // Retry current state, never a saved frame or snackbar pointer. An accepted
    // input/background render also satisfies this request without another paint.
    _display_feedback_pending = true;
    _display_feedback_retry_ms = submitted_ms + DISPLAY_FEEDBACK_RETRY_MS;
  }
  return accepted;
}

bool Orchestrator::background_display_update_allowed() const {
  if (_setup_session_active) {
    // Session screens (Info / Provisioning / ProvisioningConfirm) only
    // re-render on explicit setup state transitions.  Suppressing the
    // background path here prevents sensor / BMS / BLE-status events from
    // racing the orchestrator's deliberate wait=true renders.
    return false;
  }
  if (_svc.ui_manager.is_focus_screen()) {
    // Focus screens (PairingPasskey) render constant content while the
    // user is acting on it.  Sensor / BMS events would cause Fast
    // refreshes of an identical frame and eventually trigger the
    // anti-ghost Full refresh.
    return false;
  }
  return !_svc.ui_manager.is_on_menu_screen();
}

void Orchestrator::request_background_display_update(bool wait) {
  if (background_display_update_allowed()) {
    update_display(wait);
  }
}

BuildContext Orchestrator::build_context() const {
  // Convert MeasuresAGo to Measures for the BuildContext reference
  _display_measures = Measures{};
  _display_measures.temp_hum_a = _corrected_measures.temp_hum_a;
  _display_measures.pm_a = _corrected_measures.pm_a;
  _display_measures.co2 = _corrected_measures.co2;
  _display_measures.tvoc_nox = _corrected_measures.tvoc_nox;
  _display_measures.power = _corrected_measures.power;
  _display_measures.pressure = _corrected_measures.pressure;

  // Read chart data cache
  uint16_t cache_count = _svc.storage_service.read_cache(_cache_buf, UI_CHART_BUF_SIZE);
  const auto corrections =
      effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback);
  for (uint16_t i = 0; i < cache_count; ++i) {
    _cache_buf[i] = apply_measurement_corrections(_cache_buf[i], corrections);
  }

  // Extract battery data
  uint8_t battery_pct = 0xFF;
  if (_latest_power.battery_percentage >= 0.0f) {
    battery_pct = static_cast<uint8_t>(_latest_power.battery_percentage);
  }

  bool is_charging = is_bms_charging(_latest_power.charging_status);

  const uint32_t now_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  const bool gps_ttff_fixed = (_gps_ttff_ms != GPS_TTFF_PENDING);
  const uint32_t gps_ttff_secs =
      (gps_ttff_fixed ? _gps_ttff_ms : (now_ms - _gps_test_entry_ms)) / 1000;

  TrackingStatusSnapshot tracking_status{};
  if (tracking_status_refresh_allowed()) {
    const uint32_t now_s = tracking_seconds_from_ms(RTOS::get_retained_time_ms());
    tracking_status.recording_s = tracking_recording_s(_tracking_timing, now_s);
    tracking_status.elapsed_s = tracking_elapsed_s(_tracking_timing, now_s);
    tracking_status.last_record_age_s = tracking_last_record_age_s(_tracking_timing, now_s);
    tracking_status.point_count_known = _svc.storage_service.try_get_session_point_count(
        _tracking_session_id, tracking_status.point_count);
  }

  return BuildContext{
      .sensor_data = _display_measures,
      .battery =
          {
              .pct = battery_pct,
              .is_charging = is_charging,
              .is_plugged_in =
                  bms_power_source_has_external_input(_latest_power.charger_status.power_source),
          },
      .connectivity =
          {
              .ble_enabled = _svc.ble_service.is_connectable() || _svc.ble_service.is_connected(),
              // "connected" icon = usable (encrypted) link, not merely GAP-linked.
              .ble_connected = _svc.ble_service.is_authenticated(),
              // Icon reflects the saved preference; glyph reflects link state.
              .wifi_enabled = (_settings.wifi_enabled || _manufacturing_mode),
              .wifi_connected =
                  (_settings.wifi_enabled || _manufacturing_mode) && _svc.wifi.is_online(),
              .gps_enabled = is_gps_active(),
              .gps_fix = is_fix_valid(_latest_gps.fix),
          },
      .locked = (_lock_state == LockState::Locked),
      .tracking_state = _tracking_state,
      .datetime_valid = is_utc_time_valid(time(nullptr)),
      .logging_active = _settings.log_measurements && _tracking_state == TrackingState::Idle,
      .display_off = false,
      .history =
          {
              .samples = _cache_buf,
              .count = static_cast<uint8_t>(cache_count),
          },
      .gps_data = &_latest_gps,
      .gps_test =
          {
              .ttff_secs = gps_ttff_secs,
              .ttff_fixed = gps_ttff_fixed,
          },
      .accel_test =
          {
              .who_am_i = _accel_who_am_i,
              .id_ok = _accel_id_ok,
              .x_mg = _accel_reading.x_mg,
              .y_mg = _accel_reading.y_mg,
              .z_mg = _accel_reading.z_mg,
              .magnitude_mg = _accel_magnitude_mg,
              .read_ok = _accel_read_ok,
              .pass = _accel_pass,
          },
      .tracking_status = tracking_status,
      .tracking_remaining_minutes = tracking_remaining_minutes(),
  };
}

// ---------------------------------------------------------------------------
// Sleep
// ---------------------------------------------------------------------------

void Orchestrator::try_enter_sleep() {
  uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  uint32_t awake_ms = now - _last_measurement_ms;

  if (wifi_cleanup_pending() || connectivity_timer_active() || ble_needed() || wifi_active() ||
      _measurement_pending || _pm_state == PmState::Sleeping || _pm_state == PmState::Preparing ||
      _setup_session_active || _boot_splash_active || _manufacturing_mode ||
      _svc.ble_service.is_connected() || _svc.ota.is_ble_active() || _ota_committed ||
      _svc.ui_manager.is_hardware_test_screen()) {
    return;
  }
  auto decision = _svc.power_service.decide_sleep(_settings, _lock_state, _tracking_state, awake_ms,
                                                  _wifi_fallback);

  if (decision.type == PowerService::SleepType::None) {
    return;
  }

  // decision.type == Deep
  uint64_t wake_at = RTOS::get_retained_time_ms() + decision.duration_ms;
  prepare_for_sleep(decision.duration_ms);
  const uint64_t now_retained = RTOS::get_retained_time_ms();
  decision.duration_ms = wake_at > now_retained ? static_cast<uint32_t>(wake_at - now_retained) : 1;
  AG_LOGI(TAG, "entering deep sleep (%lu ms)", static_cast<unsigned long>(decision.duration_ms));
  _svc.power_service.enter_sleep(decision.duration_ms);
  // Never returns — CPU reboots on wake.
}

void Orchestrator::prepare_for_sleep(uint32_t sleep_duration_ms) {
  AG_LOGI(TAG, "prepare_for_sleep");
  _tracking_status_refresh_armed = false;
  _svc.accel_service.stop();
  clear_refresh();
  log_heap(TAG, "sleep.prepare:enter");

  // Ensure pending display refresh completes before stopping worker
  _svc.ui_manager.sync_tracking_state(_tracking_state);
  // The e-paper retains this frame throughout sleep, when expiry cannot run.
  _svc.ui_manager.show_snackbar(nullptr, /*persistent=*/true);
  _snackbar_refresh_deadline_ms = 0;
  _display_feedback_pending = false;
  BuildContext ctx = build_context();
  DisplayValues values = _svc.ui_manager.build_values(ctx);
  _svc.display_service.update(values, true); // wait = true

  // Save RTC display snapshot so the next button wake can render immediately
  // without NVS or sensor reads.
  save_rtc_display_snapshot(values);

  const bool hold_pm_sensor =
      _pm_state == PmState::Ready && _svc.power_service.should_hold_pm_sensor(sleep_duration_ms);

  stop_ble();
  // Already-asleep PM has an isolated bus and must not receive another command.
  _svc.sensor_producer.stop(/*sleep_pm=*/!hold_pm_sensor && _pm_state != PmState::Asleep);

  // Stop UART ownership first. Active receivers stay powered through MCU sleep.
  _svc.gps_service.stop();

  _svc.input_service.stop();
  _svc.display_service.stop();

  // Put SSD1680 into deep sleep mode 1 after stopping the worker task.
  // Reduces quiescent current from ~100 µA to <1 µA during ESP deep sleep.
  // driver_hw_init_full() exits deep sleep on next init() via hardware reset.
  _svc.display_service.deep_sleep();

  // Flush and close storage before the CPU reboots.
  if (!_svc.storage_service.close_measurements()) {
    AG_LOGE(TAG, "measurement log sleep sync failed");
  }
  _svc.storage_service.end_route();

  _svc.storage_service.backup_cache();

  if (_settings.onboarding_done && !is_gps_active()) {
    (void)_svc.gps_service.request_sleep(gps_sleep_interval_ms());
  }

  // Persist RTC state with the warm-sensor flag for the next wake cycle.
  RtcAppState state = snapshot_state();
  state.set_flag(RtcAppFlag::SensorsWarm, hold_pm_sensor);
  _svc.power_service.save_state(state);

  // Reset external watchdog last — gives it the full timeout window during sleep.
  _svc.power_service.reset_ext_watchdog();

  // Start LP Core to keep pulsing the external watchdog during deep sleep.
  ulp_wdt_start();
  log_heap(TAG, "sleep.prepare:before-sleep");
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

void Orchestrator::activate_gps() {
  if (_shutting_down || _provisioning_sensitive_services_paused) {
    return; // Resume explicitly creates the task with the current GPS policy.
  }
  // Before onboarding and in manufacturing, inactive GPS has no worker.
  if ((!_settings.onboarding_done || _manufacturing_mode) && !_svc.gps_service.start()) {
    AG_LOGE(TAG, "Failed to start GPS acquisition task");
    return;
  }
  if (!_svc.gps_service.acquire()) {
    AG_LOGE(TAG, "GPS acquisition request rejected: task is stopped");
  }
}

void Orchestrator::deactivate_gps() {
  if (_shutting_down || !_settings.onboarding_done || _manufacturing_mode) {
    _svc.gps_service.stop();
    _latest_gps = GpsData{};
    return;
  }
  if (!_provisioning_sensitive_services_paused &&
      !_svc.gps_service.maintain_sleep(gps_sleep_interval_ms())) {
    AG_LOGE(TAG, "GPS sleep maintenance request rejected: task is stopped");
  }
  _latest_gps = GpsData{};
}

bool Orchestrator::is_gps_active() const { return runtime_policy().gps_active(); }

bool Orchestrator::is_recording() const {
  return _tracking_state == TrackingState::Recording && _svc.storage_service.is_route_active();
}

RtcAppState Orchestrator::snapshot_state() const {
  RtcAppState state{
      .behavior = _behavior,
      .lock_state = _lock_state,
      .tracking_state = _tracking_state,
      .tracking_timing =
          tracking_session_active(_tracking_state) ? _tracking_timing : TrackingTiming{},
      .tracking_session_id = _tracking_session_id,
      .measurement_log_sequence =
          _settings.log_measurements ? _svc.storage_service.current_measurement_log() : 0,
      .gps_wake_deadline_ms = _svc.gps_service.sleep_deadline_ms(),
  };
  state.set_flag(RtcAppFlag::GpsEnabled, _gps_enabled);
  return state;
}

GoRuntimePolicy Orchestrator::runtime_policy() const {
  return {_settings, _tracking_state, _wifi_fallback};
}

uint32_t Orchestrator::gps_sleep_interval_ms() const {
  return static_cast<uint32_t>(runtime_policy().interval_seconds()) * 1000;
}

void Orchestrator::stop_ble() {
  _ble_idle_since_ms = 0;
  _svc.ble_service.set_disconnect_observer(nullptr);
  _svc.ota.teardown_ble();
  _svc.wifi.detach_ble_provisioning();
  _svc.ble_service.deinit();
}

void Orchestrator::reconcile_runtime(bool reset_cadence) {
  _svc.ui_manager.sync_tracking_state(_tracking_state);
  if (reset_cadence) {
    _corrected_measures = apply_measurement_corrections(
        _raw_measures,
        effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback));
    _last_measurement_ms = static_cast<uint32_t>(RTOS::get_time_ms());
    prepare_pm();
    start_measurement(MeasurementOrigin::Scheduled);
  }

  if (_manufacturing_mode && !wifi_active()) {
    enter_wifi();
  } else {
    reconcile_connectivity();
  }
}

bool Orchestrator::wifi_active() const {
  return _connectivity == ConnectivityState::Wifi || _connectivity == ConnectivityState::DelayToBle;
}

bool Orchestrator::wifi_cleanup_pending() const {
  return _connectivity == ConnectivityState::PreparingForBle ||
         _connectivity == ConnectivityState::PreparingForOff ||
         _connectivity == ConnectivityState::RetryCleanupForBle ||
         _connectivity == ConnectivityState::RetryCleanupForOff;
}

bool Orchestrator::connectivity_timer_active() const {
  switch (_connectivity) {
  case ConnectivityState::DelayToBle:
  case ConnectivityState::DelayToWifi:
  case ConnectivityState::ReleaseBle:
  case ConnectivityState::RetryCleanupForBle:
  case ConnectivityState::RetryCleanupForOff:
  case ConnectivityState::RetryBle:
    return true;
  default:
    return false;
  }
}

bool Orchestrator::releasing_ble() const { return _connectivity == ConnectivityState::ReleaseBle; }

bool Orchestrator::ble_needed() const {
  if (tracking_session_active(_tracking_state)) {
    return true;
  }
  if (_lock_state == LockState::Unlocked) {
    return true;
  }
  if (_ble_window != BleWindow::Closed) {
    return true;
  }
  if (_svc.ble_service.is_authenticated() || _svc.ble_service.is_connected()) {
    return true;
  }
  if (_svc.ble_service.export_active()) {
    return true;
  }
  return _svc.ota.is_ble_active();
}

bool Orchestrator::wifi_connection_allowed() const {
  if (_shutting_down) {
    return false;
  }
  if (_svc.wifi.is_suspended()) {
    return false;
  }
  if (!wifi_active() && !wifi_cleanup_pending() && !_svc.wifi.station_retained()) {
    return false;
  }
  if (_manufacturing_mode) {
    return true;
  }
  if (!_settings.wifi_enabled) {
    return false;
  }
  if (tracking_session_active(_tracking_state)) {
    return false;
  }
  // A wake-selected connection can clear fallback once it obtains an IP.
  if (_wifi_fallback && !wifi_active()) {
    return false;
  }
  return true;
}

bool Orchestrator::wifi_services_allowed() const {
  if (!wifi_active()) {
    return false;
  }
  if (_svc.wifi.is_provisioning()) {
    return false;
  }
  if (_manufacturing_mode) {
    return true;
  }
  if (!_settings.wifi_enabled) {
    return false;
  }
  if (tracking_session_active(_tracking_state)) {
    return false;
  }
  if (_bring_up_pending) {
    return true;
  }
  if (_connectivity == ConnectivityState::DelayToBle) {
    return true;
  }
  return !ble_needed();
}

bool Orchestrator::ble_provisioning_allowed() const {
  if (!_settings.wifi_enabled || tracking_session_active(_tracking_state)) {
    return false;
  }
  if (!_svc.ble_service.is_authenticated() || releasing_ble()) {
    return false;
  }
  if (wifi_cleanup_pending() || _bring_up_pending || _svc.wifi.is_connecting()) {
    return false;
  }
  if (_svc.ble_service.export_active()) {
    return false;
  }
  if (_svc.ota.is_ble_active() || _ota_committed) {
    return false;
  }
  return true;
}

bool Orchestrator::connectivity_paused() const {
  if (_connectivity == ConnectivityState::Uninitialized) {
    return true;
  }
  if (_shutting_down) {
    return true;
  }
  if (_ota_committed) {
    return true;
  }
  if (_svc.wifi.is_provisioning()) {
    return true;
  }
  if (_bring_up_pending || _provisioning_sensitive_services_paused) {
    return true;
  }
  if (_manufacturing_mode) {
    return true;
  }
  return _svc.ota.is_ble_active();
}

void Orchestrator::reconcile_ble_window() {
  if (_lock_state == LockState::Unlocked || _svc.ble_service.is_connected() ||
      tracking_session_active(_tracking_state)) {
    _ble_window = BleWindow::Closed;
    return;
  }

  const uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  if (_ble_window == BleWindow::Pending && _connectivity == ConnectivityState::Ble &&
      _svc.ble_service.is_initialized()) {
    _ble_window = BleWindow::Open;
    _ble_window_deadline_ms = now + BLE_CONNECTION_WINDOW_MS;
  }
  if (_ble_window == BleWindow::Open && static_cast<int32_t>(now - _ble_window_deadline_ms) >= 0) {
    _ble_window = BleWindow::Closed;
  }
}

void Orchestrator::reconcile_connectivity(const char *saved_ssid) {
  // Window bookkeeping continues while provisioning or OTA pauses handoffs.
  reconcile_ble_window();
  if (connectivity_paused()) {
    return;
  }

  if (_wifi_setup_pending && !tracking_session_active(_tracking_state) &&
      (_connectivity == ConnectivityState::Off || ble_needed()) && !wifi_cleanup_pending() &&
      !releasing_ble() && !_svc.ble_service.export_active()) {
    prepare_pm();
    enter_wifi();
    return;
  }

  const uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  const auto due = [now](uint32_t deadline) { return static_cast<int32_t>(now - deadline) >= 0; };
  // BLE takes priority over the saved Wi-Fi preference.
  const bool need_ble = ble_needed();
  const bool tracking = tracking_session_active(_tracking_state);
  switch (_connectivity) {
  case ConnectivityState::Uninitialized:
    return;

  case ConnectivityState::Wifi:
    if (!need_ble && _settings.wifi_enabled) {
      return;
    }
    if (need_ble && !tracking && _settings.wifi_enabled) {
      _connectivity = ConnectivityState::DelayToBle;
      _connectivity_deadline_ms = now + CONNECTIVITY_HANDOFF_DELAY_MS;
      return;
    }
    start_wifi_cleanup(need_ble || _svc.ble_service.is_initialized());
    return;

  case ConnectivityState::DelayToBle:
    if (!need_ble && _settings.wifi_enabled) {
      _connectivity = ConnectivityState::Wifi;
      return;
    }
    if (need_ble && !tracking && _settings.wifi_enabled && !due(_connectivity_deadline_ms)) {
      return;
    }
    start_wifi_cleanup(need_ble || _svc.ble_service.is_initialized());
    return;

  case ConnectivityState::PreparingForOff:
    if (need_ble) {
      _connectivity = ConnectivityState::PreparingForBle;
    }
    return; // CloudStopped and WifiSuspendComplete advance cleanup.

  case ConnectivityState::PreparingForBle:
    return;

  case ConnectivityState::RetryCleanupForOff:
  case ConnectivityState::RetryCleanupForBle:
    continue_wifi_cleanup();
    return;

  case ConnectivityState::Off:
    break;

  case ConnectivityState::Ble:
  case ConnectivityState::RetryBle:
    if (!need_ble) {
      begin_ble_return();
      return;
    }
    if (_connectivity == ConnectivityState::RetryBle && !due(_connectivity_deadline_ms) &&
        !(tracking && !_svc.wifi.driver_released())) {
      return;
    }
    activate_ble();
    return;

  case ConnectivityState::DelayToWifi:
    if (need_ble) {
      activate_ble();
      return;
    }
    if (!due(_connectivity_deadline_ms)) {
      return;
    }
    stop_ble();
    _connectivity = ConnectivityState::Off;
    break;

  case ConnectivityState::ReleaseBle:
    if (!due(_connectivity_deadline_ms)) {
      return;
    }
    stop_ble();
    _connectivity = ConnectivityState::Off;
    break;
  }

  // Ownership is now Off; a station retained during BLE may still be connected.
  if (_svc.wifi.station_retained() && (!_settings.wifi_enabled || _wifi_fallback)) {
    start_wifi_cleanup(ble_needed());
    return;
  }
  // Reevaluate BLE after any explicit release.
  if (ble_needed()) {
    activate_ble();
    return;
  }
  if (_svc.ble_service.is_initialized()) {
    begin_ble_return();
    return;
  }
  // Giving up remains in effect until Wi-Fi is explicitly re-enabled or boot
  // supplies a visible saved network. Measurements never restart connectivity.
  if (!_settings.wifi_enabled || (_wifi_fallback && saved_ssid == nullptr)) {
    return;
  }
  prepare_pm();
  if (_wifi_setup_pending) {
    enter_wifi();
    return;
  }
  if (!_svc.wifi.has_saved_networks()) {
    enter_wifi_fallback();
    return;
  }
  resume_wifi(saved_ssid);
}

void Orchestrator::start_wifi_cleanup(bool for_ble) {
  _connectivity = for_ble ? ConnectivityState::PreparingForBle : ConnectivityState::PreparingForOff;
  _local_api_activation_retry_deadline_ms = 0;
  _svc.local_api.set_access(ConfigAccess::Disabled);
  // Keep already accepted local requests queued while Cloud drains HTTP.
  _svc.cloud.request_stop();
  continue_wifi_cleanup();
}

void Orchestrator::continue_wifi_cleanup() {
  if (connectivity_paused()) {
    return;
  }
  // Once BLE claims cleanup, retain its return delay even if the user locks.
  if (ble_needed()) {
    if (_connectivity == ConnectivityState::PreparingForOff) {
      _connectivity = ConnectivityState::PreparingForBle;
    } else if (_connectivity == ConnectivityState::RetryCleanupForOff) {
      _connectivity = ConnectivityState::RetryCleanupForBle;
    }
  }
  if (_svc.cloud.stop_pending() || _svc.wifi.suspension_pending()) {
    return;
  }
  const uint32_t now = static_cast<uint32_t>(RTOS::get_time_ms());
  if (connectivity_timer_active() && static_cast<int32_t>(now - _connectivity_deadline_ms) < 0) {
    return;
  }
  const bool for_ble = _connectivity == ConnectivityState::PreparingForBle ||
                       _connectivity == ConnectivityState::RetryCleanupForBle;
  _connectivity = for_ble ? ConnectivityState::PreparingForBle : ConnectivityState::PreparingForOff;
  WifiService::SuspendMode mode = WifiService::SuspendMode::StopWifi;
  if (tracking_session_active(_tracking_state)) {
    mode = WifiService::SuspendMode::ReleaseDriver;
  } else if (for_ble && _settings.wifi_enabled && !_wifi_fallback) {
    mode = WifiService::SuspendMode::Services;
  }
  if (!_svc.wifi.request_suspend(mode)) {
    _connectivity =
        for_ble ? ConnectivityState::RetryCleanupForBle : ConnectivityState::RetryCleanupForOff;
    _connectivity_deadline_ms = now + CONNECTIVITY_RETRY_MS;
  }
}

void Orchestrator::activate_ble() {
  if (_svc.wifi.station_retained() && (!_settings.wifi_enabled || _wifi_fallback)) {
    start_wifi_cleanup(true);
    return;
  }
  if (tracking_session_active(_tracking_state) && !_svc.wifi.driver_released()) {
    start_wifi_cleanup(true);
    return;
  }
  const bool was_connectable = _svc.ble_service.is_connectable();
  _connectivity = ConnectivityState::Ble;
  init_ble_if_available();
  if (!_svc.ble_service.is_initialized()) {
    _connectivity = ConnectivityState::RetryBle;
    _connectivity_deadline_ms = static_cast<uint32_t>(RTOS::get_time_ms()) + CONNECTIVITY_RETRY_MS;
    return;
  }
  reconcile_ble_window();
  if (!was_connectable) {
    // Handoff completion and successful retries have no BLE connection event.
    // Let a caller's next frame satisfy this, or retry on Home from check_timers().
    _display_feedback_pending = true;
    _display_feedback_retry_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  }
}

void Orchestrator::begin_ble_return() {
  if (!_svc.ble_service.set_connectable(false)) {
    stop_ble();
  }
  _connectivity = ConnectivityState::DelayToWifi;
  _connectivity_deadline_ms =
      static_cast<uint32_t>(RTOS::get_time_ms()) + CONNECTIVITY_HANDOFF_DELAY_MS;
  // Advertising has stopped, even though the stack stays initialized until teardown.
  _display_feedback_pending = true;
  _display_feedback_retry_ms = static_cast<uint32_t>(RTOS::get_time_ms());
}

void Orchestrator::resume_wifi(const char *saved_ssid) {
  _connectivity = ConnectivityState::Wifi;
  _svc.wifi.set_power_save_enabled(!_settings.local_server_enabled);
  const WifiStaticIpConfig *ip = _settings.static_ip.ip != 0 ? &_settings.static_ip : nullptr;
  if (!_svc.wifi.resume_station(ip, saved_ssid)) {
    enter_wifi_fallback();
    return;
  }
  _cloud_first_post_pending = true;
  if (_svc.wifi.is_online()) {
    start_wifi_services();
  }
}

void Orchestrator::enter_wifi_fallback() {
  _wifi_fallback = _settings.wifi_enabled;
  _bring_up_pending = false;
  _corrected_measures = apply_measurement_corrections(
      _raw_measures, effective_measurement_corrections(_settings, _tracking_state, _wifi_fallback));
  if (!wifi_cleanup_pending() && !releasing_ble() &&
      (wifi_active() || _svc.wifi.station_retained())) {
    start_wifi_cleanup(ble_needed());
  }
  request_background_display_update();
}

void Orchestrator::on_cloud_stopped() {
  if (!_svc.cloud.stop_pending()) {
    return;
  }
  _svc.cloud.complete_stop();
  if (wifi_cleanup_pending()) {
    continue_wifi_cleanup();
  }
}

void Orchestrator::on_wifi_suspend_complete(bool success) {
  if (!_svc.wifi.suspension_pending()) {
    return;
  }
  _svc.wifi.complete_suspend(success);
  if (!wifi_cleanup_pending()) {
    return;
  }
  const bool to_ble = _connectivity == ConnectivityState::PreparingForBle;
  if (!success) {
    _connectivity =
        to_ble ? ConnectivityState::RetryCleanupForBle : ConnectivityState::RetryCleanupForOff;
    _connectivity_deadline_ms = static_cast<uint32_t>(RTOS::get_time_ms()) + CONNECTIVITY_RETRY_MS;
    return;
  }
  _connectivity = to_ble ? ConnectivityState::Ble : ConnectivityState::Off;
  publish_local_wifi_snapshot();
  // Reevaluate current intent, including a tracking start during ordinary suspension.
  reconcile_connectivity();
}

void Orchestrator::request_ble_release() {
  if (!_svc.ble_service.is_authenticated() || tracking_session_active(_tracking_state) ||
      _svc.ble_service.export_active() || _svc.ota.is_ble_active() || _ota_committed ||
      _setup_session_active || _svc.wifi.is_provisioning() || releasing_ble()) {
    _svc.ble_service.notify_command_result(BleCommand::ReleaseBle, false, BLE_VAL_ERR_BUSY);
    return;
  }
  _svc.ble_service.notify_command_result(BleCommand::ReleaseBle, true);
  _connectivity = ConnectivityState::ReleaseBle;
  _connectivity_deadline_ms = static_cast<uint32_t>(RTOS::get_time_ms()) + BLE_RELEASE_DRAIN_MS;
  _ble_window = BleWindow::Closed;
  _svc.ble_service.set_connectable(false);
  _lock_state = LockState::Locked;
  _svc.ui_manager.show_snackbar("Locked");
  _svc.ui_manager.reset_to_home();
  update_display(/*wait=*/true);
}

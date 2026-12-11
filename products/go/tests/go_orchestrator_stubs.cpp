/**
 * AirGradient Go — Orchestrator test stubs
 *
 * Provides observable stub implementations for all services the orchestrator
 * calls.  Each stub records its calls into the test_spy namespace so tests
 * can assert on orchestrator–service interactions without constructing real
 * hardware-backed service objects.
 *
 * The stubs replace the real .cpp files at link time — only the orchestrator
 * .cpp (the code under test) and UIManager .cpp (real, pure-logic) are
 * compiled from production sources.
 */

#include "go_ble.h"
#include "go_cloud.h"
#include "go_display.h"
#include "gps/gps_service.h"
#include "go_input.h"
#include "led/go_led.h"
#include "go_ota.h"
#include "go_power.h"
#include "go_sensor_producer.h"
#include "go_storage.h"
#include "go_type_helpers.hpp"
#include "go_ulp.h"
#include "services/ag_client.h"
#include "go_wifi.h"
#include "services/local_server.h"

#include <functional>
#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <vector>

// ============================================================================
// test_spy — observable state written by stubs, read by test assertions
// ============================================================================

namespace test_spy {
std::function<void()> during_melody;
uint32_t buzzer_refresh_ack_count = 0;
uint32_t buzzer_play_count = 0;
uint32_t retained_time_read_count = 0;

// --- SensorProducer ---
bool sensor_started = false;
bool sensor_stopped = false;
bool sensor_stop_sleep_pm = false;
bool measurement_requested = false;
uint32_t measurement_request_count = 0;
MeasurementOrigin last_measurement_origin = MeasurementOrigin::Scheduled;
uint8_t last_iterations = 0;
SensorGroup last_groups = SensorGroup::None;
bool co2_calibration_requested = false;
bool prepare_requested = false;
uint32_t co2_abc_period_request_count = 0;
int last_co2_abc_period_days = 0;
uint32_t tvoc_nox_learning_offset_request_count = 0;
int last_tvoc_learning_offset = 0;
int last_nox_learning_offset = 0;

// --- GpsService ---
bool gps_started = false;
uint32_t gps_start_count = 0;
uint32_t gps_sleeping_start_count = 0;
uint32_t gps_task_start_count = 0;
uint32_t gps_task_stop_count = 0;
bool gps_stopped = false;
bool gps_sleep_requested = false;
bool gps_sleeping_started = false;
uint32_t gps_sleep_interval_ms = 0;
uint32_t gps_sleep_request_count = 0;
uint32_t gps_remaining_ms = 0;
uint32_t gps_sleep_duration_ms = 0;
bool gps_sleep_ok = true;
int gps_posting_interval_ms = 0;
bool gps_aiding_set = false;
GpsAidingData gps_aiding_data{};

// --- InputService ---
bool input_started = false;
bool input_stopped = false;

// --- LedService ---
uint32_t led_back_solid_count = 0;
uint32_t led_back_restore_brightness_count = 0;
uint32_t led_back_brightness_count = 0;
LedBrightness led_last_back_brightness = LedBrightness::Off;
bool led_back_bright_seen = false;
uint32_t led_back_play_count = 0;
BackStep led_last_back_steps[LedService::MAX_SEQUENCE_STEPS]{};
uint8_t led_last_back_step_count = 0;
uint32_t led_back_update_aqi_count = 0;
uint32_t led_back_update_co2_count = 0;
int led_last_co2_ppm = MeasuresInvalid::CO2;
uint32_t led_back_off_count = 0;
float led_last_aqi_pm25 = MeasuresInvalid::PM;
uint32_t led_back_clear_aqi_count = 0;
uint32_t led_touch_set_all_count = 0;
bool led_last_touch_all_on = false;
bool led_touch_all_on_seen = false;
uint32_t led_touch_intensity_count = 0;
TouchLedIntensity led_last_touch_intensity = TouchLedIntensity::Off;
bool led_touch_bright_seen = false;

// --- StorageService ---
int measurement_appends = 0;
int measurement_closes = 0;
int measurement_resumes = 0;
bool measurement_sync_ok = true;
bool measurements_cleared = false;
MeasurementLogRecord last_measurement{};
bool cache_measurement_called = false;
uint32_t cache_measurement_count = 0;
MeasuresAGo last_cached_measurement{};
std::vector<MeasuresAGo> cached_measurements;
bool route_started = false; ///< set when create_route() runs successfully
bool route_resumed = false; ///< set when resume_route() runs successfully
uint32_t route_session_id = 0;
bool route_point_appended = false;
RoutePoint last_route_point{};
RouteTimeMetadata route_metadata{};
uint32_t metadata_session_id = 0;
unsigned metadata_attempts = 0;
unsigned metadata_init_attempts = 0;
bool metadata_write_ok = true;
bool route_ended = false;
// Models the real is_route_active() state.  Survives reset() so that
// end_route() after reset() still behaves like the real implementation.
bool route_file_open = false;
bool cache_backed_up = false;
bool cache_restored = false;
bool cache_cleared = false;
bool routes_cleared = false;
bool clear_routes_result = true;

// Controls for failure-injection in start_tracking / resume / append flows.
// Default = success; tests set these false to exercise the inline failure
// surfaces (storage-error snackbar, BLE notify_tracking_status with tracking=false,
// BLE command-result with flash_error).
bool create_route_result = true;
bool resume_route_result = true;
bool append_route_point_result = true;
bool append_accepts_before_error = false;
std::map<uint32_t, uint32_t> route_point_counts;
uint32_t session_point_count_query_count = 0;
uint32_t session_point_count_query_id = 0;
bool session_point_count_query_success = true;
bool end_route_result = true;

// Session IDs that should appear "already on NAND" to the orchestrator's
// session-ID collision retry probe. Tests pre-populate this set to force
// generate_tracking_session_id() to retry; the shared helper's bounded loop then
// either lands on a free slot or exhausts the budget.
std::set<uint32_t> existing_route_session_ids;

// --- BleService ---
bool ble_init_called = false;
bool ble_start_advertising_result = true;
bool ble_deinit_called = false;
bool ble_initialized = false;
bool ble_connected = false;
bool ble_authenticated = false;
bool ble_notify_measures_called = false;
uint32_t ble_notify_measures_count = 0;
MeasuresAGo ble_last_measures{};
TrackingState ble_tracking_state = TrackingState::Idle;
bool ble_update_status_called = false;
bool ble_notify_tracking_status_called = false;
uint32_t ble_notify_tracking_status_count = 0;
bool ble_notify_charging_status_called = false;
uint32_t ble_notify_charging_status_count = 0;
bool ble_notify_disconnect_called = false;
uint32_t ble_notify_disconnect_count = 0;
BleDiscReason ble_last_disc_reason = BleDiscReason::User;
TrackingStopReason ble_stop_reason = TrackingStopReason::None;
bool ble_last_status_tracking = false;
uint32_t ble_last_status_session = 0;
uint32_t ble_remaining_minutes = TRACKING_TIME_INVALID_S;
bool ble_update_config_called = false;
bool ble_notify_config_called = false;
bool ble_notify_command_progress_called = false;
BleCommand ble_progress_command = BleCommand::Unknown;
bool ble_notify_command_result_called = false;
BleCommand ble_last_command = BleCommand::Unknown;
bool ble_last_command_success = false;
const char *ble_last_command_error = nullptr;
bool ble_delete_all_bonds_called = false;
bool ble_delete_all_bonds_result = true;
bool ble_disconnect_observer_set = false; ///< last set_disconnect_observer() arg was non-null
uint32_t ble_disconnect_observer_set_count = 0;
uint32_t ble_measurement_list_after = UINT32_MAX;
uint32_t ble_measurement_start = 0;
uint32_t ble_measurement_delete = 0;
bool ble_history_list_called = false;
bool ble_history_start_called = false;
uint32_t ble_history_start_session = 0;
bool ble_history_fill_called = false;
bool ble_history_end_called = false;
bool ble_history_delete_called = false;
uint32_t ble_history_delete_session = 0;
uint32_t ble_named_session = 0;
std::string ble_session_name;
bool ble_notify_history_error_called = false;
const char *ble_last_history_error = nullptr;
size_t ble_pending_config_len = 0;
size_t ble_pending_history_len = 0;
BleConfigDecodeResult ble_config_decode_result{};
bool ble_decode_updates_settings = false;
GoSettings ble_decoded_settings{};
BleHistoryDecodeResult ble_history_decode_result{};

// --- CloudService ---
uint32_t cloud_start_count = 0;
bool cloud_start_result = true;
uint32_t cloud_stop_count = 0;
uint32_t cloud_arm_count = 0;
bool cloud_last_arm_fire_now = false;
uint32_t cloud_disarm_count = 0;
uint32_t cloud_set_disable_count = 0;
bool cloud_last_disable_cloud = false;
uint32_t cloud_set_fetch_enabled_count = 0;
bool cloud_last_config_fetch_enabled = true;
uint32_t cloud_snapshot_count = 0;
MeasuresAGo cloud_last_snapshot{};

// --- WifiService ---
bool wifi_has_saved_networks = false;
bool wifi_connect_saved_called = false;
WifiStaticIpConfig wifi_last_static_ip{};
bool wifi_static_ip_was_null = false;
bool wifi_try_fallback_called = false;
bool wifi_shutdown_called = false;
bool wifi_clear_credentials_called = false;
bool wifi_start_provisioning_called = false;
ProvisioningTransport wifi_start_provisioning_transport = ProvisioningTransport::BleOnly;
bool wifi_provisioning_active = false;
bool wifi_switch_transport_called = false;
bool wifi_stop_provisioning_called = false;
bool wifi_stop_provisioning_stop_http = true;
bool wifi_ensure_local_http_result = true;
bool wifi_ensure_local_mdns_result = true;
uint32_t wifi_ensure_local_http_count = 0;
uint32_t wifi_ensure_local_mdns_count = 0;
uint32_t wifi_stop_local_endpoint_count = 0;
bool wifi_power_save_enabled = false;
uint32_t wifi_set_power_save_count = 0;
bool wifi_tick_called = false;
uint32_t wifi_next_deadline_ms = 0;
bool wifi_is_online = false;
bool wifi_is_connecting = false;
bool wifi_has_been_online = false;
int wifi_rssi = WIFI_RSSI_INVALID;
bool wifi_schedule_reconnect_called = false;
int wifi_schedule_reconnect_count = 0;

// --- OtaService ---
bool ota_setup_ble_called = false;
bool ota_setup_ble_result = true;
bool ota_teardown_ble_called = false;
uint32_t ota_teardown_ble_count = 0;
bool ota_handle_disconnect_called = false;
bool ota_is_ble_active = false;
uint32_t ota_discard_ble_start_count = 0;
uint32_t ota_run_ble_count = 0;
OtaStatus ota_run_ble_result = OtaStatus::Ok;
uint32_t ota_run_wifi_count = 0;
OtaStatus ota_run_wifi_result = OtaStatus::UpToDate;
// When true, run_wifi_check() invokes the passed on_download_started callback
// (simulating the first Downloading tick on a real image pull).
bool ota_run_wifi_invoke_download_started = false;

// --- PowerService ---
bool bms_polled = false;
uint32_t bms_poll_count = 0;
bool shutdown_called = false;
bool power_reboot_called = false;
bool state_saved = false;
RtcAppState last_saved_state{};
RtcAppState state_to_load{};        // tests set this before init(Button)
PowerSnapshot snapshot_to_return{}; // tests set this before poll_bms
PowerService::SleepType sleep_type_to_return = PowerService::SleepType::None;
bool pm_power_set = false;
bool pm_power_on = false;
uint32_t pm_power_set_count = 0;
bool pm_sleep_requested = false;
bool hold_pm_sensor_to_return = false;
bool self_test_requested = false;
bool ensure_pmid_healthy_called = false;
uint32_t ensure_pmid_healthy_count = 0;
bool recover_pm_sensor_called = false;
uint32_t recover_pm_sensor_count = 0;

bool cloud_stop_ready = true;
uint32_t cloud_request_stop_count = 0;
bool wifi_suspend_ready = true;
bool wifi_suspend_ok = true;
uint32_t wifi_suspend_count = 0;
uint32_t wifi_resume_count = 0;
std::string wifi_resume_ssid;
uint32_t wifi_deinit_count = 0;
WifiService::SuspendMode wifi_suspend_mode = WifiService::SuspendMode::StopWifi;
bool ble_connectable = true;
std::vector<std::string> connectivity_calls;

void reset() {
  measurement_appends = measurement_closes = measurement_resumes = 0;
  measurement_sync_ok = true;
  measurements_cleared = false;
  last_measurement = {};
  cloud_stop_ready = true;
  cloud_request_stop_count = 0;
  wifi_suspend_ready = true;
  wifi_suspend_ok = true;
  wifi_suspend_count = 0;
  wifi_resume_count = 0;
  wifi_resume_ssid.clear();
  wifi_deinit_count = 0;
  wifi_suspend_mode = WifiService::SuspendMode::StopWifi;
  ble_connectable = true;
  connectivity_calls.clear();
  during_melody = nullptr;
  buzzer_refresh_ack_count = 0;
  buzzer_play_count = 0;
  retained_time_read_count = 0;
  sensor_started = false;
  sensor_stopped = false;
  sensor_stop_sleep_pm = false;
  measurement_requested = false;
  measurement_request_count = 0;
  last_measurement_origin = MeasurementOrigin::Scheduled;
  last_iterations = 0;
  co2_calibration_requested = false;
  prepare_requested = false;
  co2_abc_period_request_count = 0;
  last_co2_abc_period_days = 0;
  tvoc_nox_learning_offset_request_count = 0;
  last_tvoc_learning_offset = 0;
  last_nox_learning_offset = 0;
  self_test_requested = false;

  gps_started = false;
  gps_start_count = 0;
  gps_sleeping_start_count = 0;
  gps_task_start_count = 0;
  gps_task_stop_count = 0;
  gps_stopped = false;
  gps_sleep_requested = false;
  gps_sleeping_started = false;
  gps_sleep_interval_ms = 0;
  gps_sleep_request_count = 0;
  gps_remaining_ms = 0;
  gps_sleep_duration_ms = 0;
  gps_sleep_ok = true;
  gps_posting_interval_ms = 0;
  gps_aiding_set = false;
  gps_aiding_data = GpsAidingData{};

  input_started = false;
  input_stopped = false;

  led_back_solid_count = 0;
  led_back_restore_brightness_count = 0;
  led_back_brightness_count = 0;
  led_last_back_brightness = LedBrightness::Off;
  led_back_bright_seen = false;
  led_back_play_count = 0;
  std::fill(led_last_back_steps, led_last_back_steps + LedService::MAX_SEQUENCE_STEPS, BackStep{});
  led_last_back_step_count = 0;
  led_back_update_aqi_count = 0;
  led_back_update_co2_count = 0;
  led_last_co2_ppm = MeasuresInvalid::CO2;
  led_back_off_count = 0;
  led_last_aqi_pm25 = MeasuresInvalid::PM;
  led_back_clear_aqi_count = 0;
  led_touch_set_all_count = 0;
  led_last_touch_all_on = false;
  led_touch_all_on_seen = false;
  led_touch_intensity_count = 0;
  led_last_touch_intensity = TouchLedIntensity::Off;
  led_touch_bright_seen = false;

  cache_measurement_called = false;
  cache_measurement_count = 0;
  cached_measurements.clear();
  last_cached_measurement = MeasuresAGo{};
  route_started = false;
  route_resumed = false;
  route_session_id = 0;
  route_point_appended = false;
  last_route_point = RoutePoint{};
  route_metadata = {};
  metadata_session_id = 0;
  metadata_attempts = 0;
  metadata_init_attempts = 0;
  metadata_write_ok = true;
  route_ended = false;
  cache_backed_up = false;
  cache_restored = false;
  cache_cleared = false;
  routes_cleared = false;
  clear_routes_result = true;
  create_route_result = true;
  resume_route_result = true;
  append_route_point_result = true;
  append_accepts_before_error = false;
  route_point_counts.clear();
  session_point_count_query_count = 0;
  session_point_count_query_id = 0;
  session_point_count_query_success = true;
  end_route_result = true;
  existing_route_session_ids.clear();

  ble_init_called = false;
  ble_start_advertising_result = true;
  ble_deinit_called = false;
  ble_initialized = false;
  ble_connected = false;
  ble_authenticated = false;
  ble_notify_measures_called = false;
  ble_notify_measures_count = 0;
  ble_last_measures = MeasuresAGo{};
  ble_tracking_state = TrackingState::Idle;
  ble_update_status_called = false;
  ble_notify_tracking_status_called = false;
  ble_notify_tracking_status_count = 0;
  ble_notify_charging_status_called = false;
  ble_notify_charging_status_count = 0;
  ble_notify_disconnect_called = false;
  ble_notify_disconnect_count = 0;
  ble_last_disc_reason = BleDiscReason::User;
  ble_last_status_tracking = false;
  ble_last_status_session = 0;
  ble_remaining_minutes = TRACKING_TIME_INVALID_S;
  ble_update_config_called = false;
  ble_notify_config_called = false;
  ble_notify_command_progress_called = false;
  ble_progress_command = BleCommand::Unknown;
  ble_notify_command_result_called = false;
  ble_last_command = BleCommand::Unknown;
  ble_last_command_success = false;
  ble_last_command_error = nullptr;
  ble_delete_all_bonds_called = false;
  ble_delete_all_bonds_result = true;
  ble_disconnect_observer_set = false;
  ble_disconnect_observer_set_count = 0;
  ble_measurement_list_after = UINT32_MAX;
  ble_measurement_start = ble_measurement_delete = 0;
  ble_history_list_called = false;
  ble_history_start_called = false;
  ble_history_start_session = 0;
  ble_history_fill_called = false;
  ble_history_end_called = false;
  ble_history_delete_called = false;
  ble_history_delete_session = 0;
  ble_named_session = 0;
  ble_session_name.clear();
  ble_notify_history_error_called = false;
  ble_last_history_error = nullptr;
  ble_pending_config_len = 0;
  ble_pending_history_len = 0;
  ble_config_decode_result = BleConfigDecodeResult{};
  ble_decode_updates_settings = false;
  ble_decoded_settings = GoSettings{};
  ble_history_decode_result = BleHistoryDecodeResult{};

  cloud_start_count = 0;
  cloud_start_result = true;
  cloud_stop_count = 0;
  cloud_arm_count = 0;
  cloud_last_arm_fire_now = false;
  cloud_disarm_count = 0;
  cloud_set_disable_count = 0;
  cloud_last_disable_cloud = false;
  cloud_set_fetch_enabled_count = 0;
  cloud_last_config_fetch_enabled = true;
  cloud_snapshot_count = 0;
  cloud_last_snapshot = MeasuresAGo{};

  wifi_has_saved_networks = false;
  wifi_connect_saved_called = false;
  wifi_last_static_ip = WifiStaticIpConfig{};
  wifi_static_ip_was_null = false;
  wifi_try_fallback_called = false;
  wifi_shutdown_called = false;
  wifi_clear_credentials_called = false;
  wifi_start_provisioning_called = false;
  wifi_start_provisioning_transport = ProvisioningTransport::BleOnly;
  wifi_provisioning_active = false;
  wifi_switch_transport_called = false;
  wifi_stop_provisioning_called = false;
  wifi_stop_provisioning_stop_http = true;
  wifi_ensure_local_http_result = true;
  wifi_ensure_local_mdns_result = true;
  wifi_ensure_local_http_count = 0;
  wifi_ensure_local_mdns_count = 0;
  wifi_stop_local_endpoint_count = 0;
  wifi_power_save_enabled = false;
  wifi_set_power_save_count = 0;
  wifi_tick_called = false;
  wifi_next_deadline_ms = 0;
  wifi_is_online = false;
  wifi_is_connecting = false;
  wifi_has_been_online = false;
  wifi_rssi = WIFI_RSSI_INVALID;
  wifi_schedule_reconnect_called = false;
  wifi_schedule_reconnect_count = 0;

  ota_setup_ble_called = false;
  ota_setup_ble_result = true;
  ota_teardown_ble_called = false;
  ota_teardown_ble_count = 0;
  ota_handle_disconnect_called = false;
  ota_is_ble_active = false;
  ota_discard_ble_start_count = 0;
  ota_run_ble_count = 0;
  ota_run_ble_result = OtaStatus::Ok;
  ota_run_wifi_count = 0;
  ota_run_wifi_result = OtaStatus::UpToDate;
  ota_run_wifi_invoke_download_started = false;

  bms_polled = false;
  bms_poll_count = 0;
  shutdown_called = false;
  power_reboot_called = false;
  state_saved = false;
  last_saved_state = RtcAppState{};
  state_to_load = RtcAppState{};
  snapshot_to_return = PowerSnapshot{};
  sleep_type_to_return = PowerService::SleepType::None;
  pm_power_set = false;
  pm_power_on = false;
  pm_power_set_count = 0;
  pm_sleep_requested = false;
  hold_pm_sensor_to_return = false;
  ensure_pmid_healthy_called = false;
  ensure_pmid_healthy_count = 0;
  recover_pm_sensor_called = false;
  recover_pm_sensor_count = 0;

  DisplayService::spy_deep_sleep_called = false;
  DisplayService::spy_init_count = 0;
  DisplayService::spy_update_count = 0;
  DisplayService::spy_sync_update_count = 0;
  DisplayService::spy_flush_count = 0;
  DisplayService::spy_last_screen = Screen::Home;
  DisplayService::spy_last_update_wait = false;
  DisplayService::spy_last_update_has_snackbar = false;
  DisplayService::spy_last_update_locked = true;
  DisplayService::spy_last_update_connectivity = {};
  DisplayService::spy_last_update_readings = {};
  DisplayService::spy_last_update_battery = {};
  DisplayService::spy_worker_busy = false;
}

} // namespace test_spy

// ============================================================================
// SensorProducer stubs
// ============================================================================

SensorProducer::SensorProducer(SensorManager &manager, RtosQueueHandle event_queue,
                               const Config &config)
    : _manager(manager), _event_queue(event_queue), _config(config) {}

bool SensorProducer::start() {
  test_spy::sensor_started = true;
  return true;
}

void SensorProducer::stop(bool sleep_pm) {
  test_spy::sensor_stopped = true;
  test_spy::sensor_stop_sleep_pm = sleep_pm;
}

void SensorProducer::request_measurement(uint8_t iterations, SensorGroup groups,
                                         MeasurementOrigin origin) {
  test_spy::measurement_requested = true;
  ++test_spy::measurement_request_count;
  test_spy::last_measurement_origin = origin;
  test_spy::last_iterations = iterations;
  test_spy::last_groups = groups;
}

void SensorProducer::request_co2_calibration() { test_spy::co2_calibration_requested = true; }

void SensorProducer::request_prepare() { test_spy::prepare_requested = true; }

void SensorProducer::request_pm_sleep() { test_spy::pm_sleep_requested = true; }

void SensorProducer::request_self_test() { test_spy::self_test_requested = true; }

void SensorProducer::request_co2_abc_period(int days) {
  ++test_spy::co2_abc_period_request_count;
  test_spy::last_co2_abc_period_days = days;
}

void SensorProducer::request_tvoc_nox_learning_offsets(int tvoc_learning_offset,
                                                       int nox_learning_offset) {
  ++test_spy::tvoc_nox_learning_offset_request_count;
  test_spy::last_tvoc_learning_offset = tvoc_learning_offset;
  test_spy::last_nox_learning_offset = nox_learning_offset;
}

// ============================================================================
// GpsService stubs
// ============================================================================

GpsService::GpsService(GpsDriver &driver, RtosQueueHandle event_queue, const Config &config)
    : _driver(driver), _event_queue(event_queue), _config(config), _baud_rate(config.expected_baud),
      _wake_deadline_ms(config.wake_deadline_ms) {}

GpsService::~GpsService() = default;

bool GpsService::start(uint32_t initial_sleep_interval_ms) {
  ++test_spy::gps_task_start_count;
  return initial_sleep_interval_ms == 0 ? acquire() : maintain_sleep(initial_sleep_interval_ms);
}

bool GpsService::acquire() {
  test_spy::gps_started = true;
  ++test_spy::gps_start_count;
  return true;
}

bool GpsService::maintain_sleep(uint32_t interval_ms) {
  test_spy::gps_sleeping_started = true;
  ++test_spy::gps_sleeping_start_count;
  test_spy::gps_sleep_interval_ms = interval_ms;
  return interval_ms != 0;
}

void GpsService::stop() {
  ++test_spy::gps_task_stop_count;
  test_spy::gps_stopped = true;
  _driver.end();
}

bool GpsService::request_sleep(uint32_t duration_ms) {
  test_spy::gps_sleep_requested = true;
  ++test_spy::gps_sleep_request_count;
  test_spy::gps_sleep_duration_ms = duration_ms;
  if (duration_ms == 0 || test_spy::gps_remaining_ms != 0 || !test_spy::gps_sleep_ok) {
    return false;
  }
  test_spy::gps_remaining_ms = duration_ms;
  _wake_deadline_ms = RTOS::get_retained_time_ms() + duration_ms;
  return true;
}
uint32_t GpsService::sleep_remaining_ms() const { return test_spy::gps_remaining_ms; }
uint64_t GpsService::sleep_deadline_ms() const { return _wake_deadline_ms; }

GpsData GpsService::get_latest_fix() const { return GpsData{}; }

void GpsService::set_posting_interval_ms(int interval_ms) {
  test_spy::gps_posting_interval_ms = interval_ms;
}

void GpsService::set_aiding_data(const GpsAidingData &data) {
  test_spy::gps_aiding_set = true;
  test_spy::gps_aiding_data = data;
}

// ============================================================================
// InputService stubs
// ============================================================================

InputService::InputService(CapTouchSensor &touch, const gpio::Hal &gpio,
                           RtosQueueHandle event_queue, const Config &config)
    : _touch(touch), _gpio(gpio), _event_queue(event_queue), _config(config) {}

InputService::~InputService() = default;

bool InputService::start() {
  test_spy::input_started = true;
  return true;
}

void InputService::stop() { test_spy::input_stopped = true; }

void InputService::pause() {}
void InputService::resume() {}

// ============================================================================
// StorageService stubs
// ============================================================================

StorageService::StorageService(PayloadCache &cache, NandStorage &nand)
    : _cache(cache), _nand(nand) {}

bool StorageService::init() { return true; }

void StorageService::cache_measurement(const MeasuresAGo &m) {
  test_spy::cache_measurement_called = true;
  ++test_spy::cache_measurement_count;
  test_spy::last_cached_measurement = m;
}

uint16_t StorageService::read_cached_field(CacheField /*field*/, float * /*out*/,
                                           uint16_t /*max_count*/) const {
  return 0;
}

uint16_t StorageService::read_cache(MeasuresAGo *out, uint16_t max_count) const {
  const auto count = std::min<size_t>(max_count, test_spy::cached_measurements.size());
  std::copy_n(test_spy::cached_measurements.begin(), count, out);
  return static_cast<uint16_t>(count);
}

uint16_t StorageService::cached_count() const { return 0; }

bool StorageService::read_latest_cached_measurement(MeasuresAGo &out) const {
  if (test_spy::cached_measurements.empty()) {
    return false;
  }
  out = test_spy::cached_measurements.back();
  return true;
}

void StorageService::backup_cache() const { test_spy::cache_backed_up = true; }

void StorageService::restore_cache() { test_spy::cache_restored = true; }

void StorageService::clear_cache() { test_spy::cache_cleared = true; }

bool StorageService::create_route(uint32_t session_id) {
  if (!test_spy::create_route_result) {
    return false;
  }
  test_spy::route_started = true;
  test_spy::route_file_open = true;
  test_spy::route_session_id = session_id;
  _current_session_id = session_id;
  _current_point_count = 0;
  test_spy::route_point_counts[session_id] = 0;
  return true;
}

bool StorageService::resume_route(uint32_t session_id) {
  if (!test_spy::resume_route_result) {
    return false;
  }
  test_spy::route_resumed = true;
  test_spy::route_file_open = true;
  test_spy::route_session_id = session_id;
  _current_session_id = session_id;
  _current_point_count = test_spy::route_point_counts[session_id];
  return true;
}

bool StorageService::route_file_exists(uint32_t session_id) const {
  return test_spy::existing_route_session_ids.count(session_id) > 0;
}

bool StorageService::try_get_session_point_count(uint32_t session_id, uint32_t &count) const {
  ++test_spy::session_point_count_query_count;
  test_spy::session_point_count_query_id = session_id;
  if (!test_spy::session_point_count_query_success || session_id == 0) {
    return false;
  }
  if (test_spy::route_file_open && _current_session_id == session_id) {
    count = _current_point_count;
    return true;
  }
  const auto it = test_spy::route_point_counts.find(session_id);
  if (it == test_spy::route_point_counts.end()) {
    return false;
  }
  count = it->second;
  return true;
}

bool StorageService::ensure_route_metadata(uint32_t session_id) {
  ++test_spy::metadata_init_attempts;
  test_spy::metadata_session_id = session_id;
  return test_spy::route_point_counts.count(session_id) != 0 && test_spy::metadata_write_ok;
}

bool StorageService::write_route_time_metadata(uint32_t session_id,
                                               const RouteTimeMetadata &metadata) {
  ++test_spy::metadata_attempts;
  test_spy::metadata_session_id = session_id;
  test_spy::route_metadata = metadata;
  return test_spy::metadata_write_ok;
}

bool StorageService::append_route_point(const RoutePoint &point) {
  test_spy::route_point_appended = true;
  test_spy::last_route_point = point;
  if (test_spy::append_route_point_result || test_spy::append_accepts_before_error) {
    ++_current_point_count;
    test_spy::route_point_counts[_current_session_id] = _current_point_count;
  }
  return test_spy::append_route_point_result;
}

bool StorageService::end_route() {
  if (!test_spy::route_file_open) {
    return true; // no-op, same as real end_route() when no route writer is active
  }
  test_spy::route_file_open = false;
  test_spy::route_ended = true;
  _current_point_count = 0;
  _current_session_id = 0;
  return test_spy::end_route_result;
}

bool StorageService::is_route_active() const { return test_spy::route_file_open; }

uint32_t StorageService::current_route_point_count() const { return _current_point_count; }

bool StorageService::delete_route(uint32_t /*session_id*/) { return true; }

uint32_t StorageService::current_route_session_id() const { return test_spy::route_session_id; }

bool StorageService::clear_routes() {
  test_spy::routes_cleared = true;
  return test_spy::clear_routes_result;
}

// ============================================================================
// PowerService stubs
// ============================================================================

PowerService::PowerService(BmsDevice *bms, const gpio::Hal &gpio, const Config &config)
    : _bms(bms), _gpio(gpio), _config(config) {}

void PowerService::set_bms(BmsDevice *bms) { _bms = bms; }

void PowerService::set_fuel_gauge(FuelGaugeDevice * /*fg*/) {}

PowerSnapshot PowerService::poll_bms(bool /*pm_invalid_hint*/) {
  test_spy::bms_polled = true;
  ++test_spy::bms_poll_count;
  return test_spy::snapshot_to_return;
}

bool PowerService::poll_charging_status(BmsChargingState &state) {
  state = test_spy::snapshot_to_return.charging_status;
  return true;
}

bool PowerService::poll_status(BmsStatus &status) {
  status = BmsStatus{};
  return _bms != nullptr && _bms->read_status(status);
}

bool PowerService::request_system_power_reset() {
  return _bms != nullptr && _bms->request_system_power_reset();
}

bool PowerService::rekick_pmid_if_collapsed(const BmsTelemetry & /*t*/, BmsPowerSource /*src*/) {
  return false;
}

bool PowerService::ensure_pmid_healthy() {
  test_spy::ensure_pmid_healthy_called = true;
  ++test_spy::ensure_pmid_healthy_count;
  return false;
}

void PowerService::recover_pm_sensor() {
  test_spy::recover_pm_sensor_called = true;
  ++test_spy::recover_pm_sensor_count;
}

bool PowerService::reset_watchdog() { return true; }

void PowerService::shutdown() { test_spy::shutdown_called = true; }

void PowerService::reboot() { test_spy::power_reboot_called = true; }

bool PowerService::set_watchdog_timeout_ms(uint32_t /*timeout_ms*/) { return true; }

void PowerService::save_state(const RtcAppState &state) {
  test_spy::state_saved = true;
  test_spy::last_saved_state = state;
}

RtcAppState PowerService::load_state() const { return test_spy::state_to_load; }

PowerService::SleepDecision PowerService::decide_sleep(const GoSettings & /*settings*/,
                                                       LockState /*lock_state*/,
                                                       TrackingState /*tracking*/,
                                                       uint32_t /*awake_ms*/,
                                                       bool /*wifi_fallback*/) const {
  return {test_spy::sleep_type_to_return, 10000};
}

bool PowerService::should_hold_pm_sensor(uint32_t sleep_duration_ms) const {
  (void)sleep_duration_ms;
  return test_spy::hold_pm_sensor_to_return;
}

bool PowerService::should_sleep_pm_sensor(uint32_t measure_interval_ms) const {
  return _config.pin_pm_power >= 0 && measure_interval_ms >= _config.pm_sleep_threshold_ms;
}

void PowerService::set_pm_power(bool on) {
  test_spy::pm_power_set = true;
  test_spy::pm_power_on = on;
  ++test_spy::pm_power_set_count;
}

void PowerService::enter_sleep(uint32_t /*sleep_duration_ms*/) {}

WakeCause PowerService::get_wake_cause() { return WakeCause::PowerOn; }

bool PowerService::is_fast_path_wake(WakeCause /*cause*/, const RtcAppState & /*state*/) {
  return false;
}

void PowerService::release_sleep_gpio_holds(int /*pin_pm_power*/) {}

void PowerService::init_ext_watchdog() {}

void PowerService::reset_ext_watchdog() {}

// ============================================================================
// Free functions from go_power.h
// ============================================================================

RtcAppState load_rtc_app_state() { return test_spy::state_to_load; }

// ============================================================================
// Private stubs that are never called but must link
// ============================================================================

void PowerService::configure_wake_sources(uint32_t /*timer_ms*/) {}

bool StorageService::ensure_route_dir() const { return true; }

// SensorProducer private methods
void SensorProducer::task_entry(void * /*arg*/) {}
void SensorProducer::run() {}
void SensorProducer::handle_calibration() {}
void SensorProducer::handle_prepare() {}
void SensorProducer::handle_pm_sleep() {}
void SensorProducer::handle_self_test() {}
void SensorProducer::handle_co2_abc_period() {}
void SensorProducer::handle_tvoc_nox_learning_offsets() {}
void SensorProducer::handle_measurement(uint32_t /*notify_value*/) {}
void SensorProducer::handle_sampler_tick() {}

// GpsService private methods
void GpsService::task_entry(void * /*arg*/) {}
void GpsService::run() {}
void GpsService::update_latest_fix(const GpsData & /*data*/) {}
void GpsService::post_fix_event() {}

// InputService private methods
void InputService::process_touch_interrupt() {}
void InputService::process_button_event(InputSource /*source*/, uint64_t /*timestamp_ms*/) {}
void InputService::check_pending_long_press() {}
uint32_t InputService::compute_queue_timeout_ms() const { return UINT32_MAX; }
void InputService::post_input_event(InputSource /*source*/, InputType /*type*/) {}
void InputService::cap_int_isr(void * /*arg*/) {}
void InputService::button_power_isr(void * /*arg*/) {}
void InputService::button_boot_isr(void * /*arg*/) {}
void InputService::task_entry(void * /*arg*/) {}
void InputService::run() {}
int InputService::pin_for_button_index(int /*idx*/) const { return -1; }

// ============================================================================
// BleService stubs
// ============================================================================

BleService::BleService(RtosQueueHandle /*event_queue*/, StorageService &storage,
                       AgBleServer & /*ble_server*/)
    : _event_queue(nullptr), _storage(storage), _server(nullptr) {}

bool BleService::init(const char * /*serial*/, const char *, const char *) {
  test_spy::ble_init_called = true;
  test_spy::ble_initialized = true;
  return true;
}

bool BleService::init_stack_and_register(const char * /*serial*/, const char *, const char *) {
  test_spy::ble_init_called = true;
  return true;
}

bool BleService::start_advertising() {
  test_spy::connectivity_calls.push_back("ble_start");
  if (!test_spy::ble_start_advertising_result) {
    return false;
  }
  test_spy::ble_initialized = true;
  return true;
}

void BleService::deinit() {
  test_spy::connectivity_calls.push_back("ble_stop");
  _export_active = false;
  test_spy::ble_deinit_called = true;
  test_spy::ble_initialized = false;
  test_spy::ble_connectable = false;
  test_spy::ble_connected = false;
  test_spy::ble_authenticated = false;
}

void BleService::set_disconnect_observer(AgBleDisconnectCallback cb) {
  test_spy::ble_disconnect_observer_set = static_cast<bool>(cb);
  ++test_spy::ble_disconnect_observer_set_count;
}

bool BleService::is_initialized() const { return test_spy::ble_initialized; }

bool BleService::is_connectable() const {
  return test_spy::ble_initialized && test_spy::ble_connectable;
}

bool BleService::is_connected() const { return test_spy::ble_connected; }

bool BleService::is_authenticated() const { return test_spy::ble_authenticated; }

void BleService::notify_measures(const MeasuresAGo &m, const GpsData & /*gps*/, time_t /*ts*/) {
  test_spy::ble_notify_measures_called = true;
  ++test_spy::ble_notify_measures_count;
  test_spy::ble_last_measures = m;
}
void BleService::update_status(const PowerSnapshot & /*power*/, const GpsData & /*gps*/,
                               uint32_t session_id, TrackingState tracking_state,
                               uint32_t remaining_minutes) {
  test_spy::ble_tracking_state = tracking_state;
  test_spy::ble_update_status_called = true;
  test_spy::ble_stop_reason = _stop_reason;
  test_spy::ble_last_status_tracking = tracking_session_active(tracking_state);
  test_spy::ble_last_status_session = session_id;
  test_spy::ble_remaining_minutes = remaining_minutes;
}

void BleService::notify_tracking_status(const PowerSnapshot & /*power*/, const GpsData & /*gps*/,
                                        uint32_t session_id, TrackingState tracking_state,
                                        uint32_t remaining_minutes) {
  test_spy::ble_tracking_state = tracking_state;
  test_spy::ble_notify_tracking_status_called = true;
  ++test_spy::ble_notify_tracking_status_count;
  test_spy::ble_stop_reason = _stop_reason;
  test_spy::ble_last_status_tracking = tracking_session_active(tracking_state);
  test_spy::ble_last_status_session = session_id;
  test_spy::ble_remaining_minutes = remaining_minutes;
}

void BleService::notify_charging_status(const PowerSnapshot & /*power*/, const GpsData & /*gps*/,
                                        uint32_t session_id, TrackingState tracking_state,
                                        uint32_t remaining_minutes) {
  test_spy::ble_tracking_state = tracking_state;
  test_spy::ble_notify_charging_status_called = true;
  ++test_spy::ble_notify_charging_status_count;
  test_spy::ble_last_status_tracking = tracking_session_active(tracking_state);
  test_spy::ble_last_status_session = session_id;
  test_spy::ble_remaining_minutes = remaining_minutes;
}

void BleService::notify_disconnect(BleDiscReason reason) {
  test_spy::ble_notify_disconnect_called = true;
  ++test_spy::ble_notify_disconnect_count;
  test_spy::ble_last_disc_reason = reason;
}

void BleService::update_config(const GoSettings & /*settings*/) {
  test_spy::ble_update_config_called = true;
}

void BleService::notify_config(const GoSettings & /*prev*/, const GoSettings & /*cur*/) {
  test_spy::ble_notify_config_called = true;
}

void BleService::notify_command_progress(BleCommand cmd) {
  test_spy::ble_notify_command_progress_called = true;
  test_spy::ble_progress_command = cmd;
}

void BleService::notify_command_result(BleCommand cmd, bool success, const char *error) {
  test_spy::ble_notify_command_result_called = true;
  test_spy::ble_last_command = cmd;
  test_spy::ble_last_command_success = success;
  test_spy::ble_last_command_error = error;
}

bool BleService::delete_all_bonds() {
  test_spy::ble_delete_all_bonds_called = true;
  return test_spy::ble_delete_all_bonds_result;
}

size_t BleService::take_pending_config_write(uint8_t * /*buf*/, size_t /*buf_size*/) {
  const auto len = test_spy::ble_pending_config_len;
  test_spy::ble_pending_config_len = 0;
  return len;
}

size_t BleService::take_pending_history_write(uint8_t * /*buf*/, size_t /*buf_size*/) {
  const auto len = test_spy::ble_pending_history_len;
  test_spy::ble_pending_history_len = 0;
  return len;
}

bool BleService::has_pending_writes() {
  return test_spy::ble_pending_config_len != 0 || test_spy::ble_pending_history_len != 0;
}

void BleService::handle_history_list() { test_spy::ble_history_list_called = true; }

void BleService::handle_history_start(uint32_t session_id) {
  test_spy::ble_history_start_called = true;
  test_spy::ble_history_start_session = session_id;
}

void BleService::handle_history_fill(const uint32_t * /*indices*/, size_t /*count*/) {
  test_spy::ble_history_fill_called = true;
}

void BleService::handle_history_end() {
  test_spy::ble_history_end_called = true;
  _export_active = false;
  _storage.release_measurement_log();
}

void BleService::handle_history_set_name(uint32_t session_id, const char *name) {
  test_spy::ble_named_session = session_id;
  test_spy::ble_session_name = name;
}

void BleService::handle_history_delete(uint32_t session_id) {
  test_spy::ble_history_delete_called = true;
  test_spy::ble_history_delete_session = session_id;
}

void BleService::notify_history_error(const char *err) {
  test_spy::ble_notify_history_error_called = true;
  test_spy::ble_last_history_error = err;
}

BleConfigDecodeResult BleService::decode_config_write(const uint8_t * /*buf*/, size_t /*len*/,
                                                      GoSettings &settings) {
  if (test_spy::ble_decode_updates_settings) {
    settings = test_spy::ble_decoded_settings;
  }
  return test_spy::ble_config_decode_result;
}

BleHistoryDecodeResult BleService::decode_history_write(const uint8_t * /*buf*/, size_t /*len*/) {
  return test_spy::ble_history_decode_result;
}

// BleService private methods (never called in orchestrator tests)
void BleService::on_connect(uint16_t /*handle*/) {}
void BleService::on_disconnect(uint16_t /*handle*/, int /*reason*/) {}
void BleService::on_config_write(const uint8_t * /*data*/, size_t /*len*/) {}
void BleService::on_history_write(const uint8_t * /*data*/, size_t /*len*/) {}
void BleService::on_passkey_request(uint32_t /*passkey*/) {}
bool BleService::send_history_cbor(const uint8_t * /*data*/, size_t /*len*/) { return false; }
bool BleService::send_history_binary(uint16_t /*idx*/, const uint8_t * /*data*/, size_t /*len*/) {
  return false;
}
void BleService::route_point_to_wire(const RoutePoint & /*point*/, uint8_t * /*out*/) {}
size_t BleService::encode_measures(uint8_t * /*buf*/, size_t /*sz*/, const MeasuresAGo & /*m*/,
                                   const GpsData & /*gps*/, time_t /*ts*/) {
  return 0;
}
size_t BleService::encode_status(uint8_t * /*buf*/, size_t /*sz*/, const PowerSnapshot & /*p*/,
                                 const GpsData & /*g*/, uint32_t /*s*/, TrackingState /*state*/,
                                 uint32_t /*remaining_minutes*/) {
  return 0;
}
size_t BleService::encode_config(uint8_t * /*buf*/, size_t /*sz*/, const GoSettings & /*s*/) {
  return 0;
}
const char *BleService::charging_state_to_str(BmsChargingState /*s*/) { return "unknown"; }
const char *BleService::gps_mode_to_str(GpsMode /*m*/) { return "tracking"; }

// ============================================================================
// ULP stubs (go_ulp.h — LP Core not available on host)
// ============================================================================

void ulp_wdt_start() {}
void ulp_wdt_stop() {}

// StorageService read methods (declared in go_storage.h, stubbed for linker)
uint16_t StorageService::session_count() const { return 0; }
uint16_t StorageService::list_sessions(uint32_t * /*out*/, uint16_t /*max*/) const { return 0; }
uint32_t StorageService::get_session_point_count(uint32_t /*id*/) const { return 0; }
uint16_t StorageService::read_route_points(uint32_t /*id*/, uint32_t /*off*/, RoutePoint * /*out*/,
                                           uint16_t /*cnt*/) const {
  return 0;
}
time_t StorageService::get_session_start_time(uint32_t /*id*/) const { return 0; }
uint32_t StorageService::total_capacity_kb() const { return 0; }
uint32_t StorageService::used_kb() const { return 0; }

// ============================================================================
// WifiService stubs
// ============================================================================

WifiService::WifiService(RtosQueueHandle event_queue, const Deps &deps, const Config &cfg)
    : _event_queue(event_queue), _wifi(deps.wifi), _ble(deps.ble), _http(deps.http),
      _local_server(deps.local_server), _cfg(cfg) {}

WifiService::~WifiService() = default;

bool WifiService::has_saved_networks() const { return test_spy::wifi_has_saved_networks; }

void WifiService::set_power_save_enabled(bool enabled) {
  _power_save_enabled = enabled;
  test_spy::wifi_power_save_enabled = enabled;
  ++test_spy::wifi_set_power_save_count;
}

void WifiService::connect_with_saved_credentials(const WifiStaticIpConfig *static_ip,
                                                 bool retain_for_ble) {
  _state.store(retain_for_ble ? WifiState::ServicesSuspended : WifiState::Active);
  test_spy::wifi_connect_saved_called = true;
  if (static_ip != nullptr) {
    test_spy::wifi_last_static_ip = *static_ip;
    test_spy::wifi_static_ip_was_null = false;
  } else {
    test_spy::wifi_last_static_ip = WifiStaticIpConfig{};
    test_spy::wifi_static_ip_was_null = true;
  }
}

void WifiService::schedule_reconnect(const WifiStaticIpConfig *static_ip) {
  test_spy::wifi_schedule_reconnect_called = true;
  test_spy::wifi_schedule_reconnect_count += 1;
  if (static_ip != nullptr) {
    test_spy::wifi_last_static_ip = *static_ip;
    test_spy::wifi_static_ip_was_null = false;
  } else {
    test_spy::wifi_last_static_ip = WifiStaticIpConfig{};
    test_spy::wifi_static_ip_was_null = true;
  }
}

void WifiService::try_default_fallback_credentials() { test_spy::wifi_try_fallback_called = true; }

bool WifiService::attach_ble_provisioning() {
  _provisioning_attached = true;
  return true;
}
void WifiService::detach_ble_provisioning() { _provisioning_attached = false; }
bool WifiService::ble_provisioning_attached() const { return _provisioning_attached; }
void WifiService::finish_ble_provisioning() { test_spy::wifi_provisioning_active = false; }
bool WifiService::has_pending_ble_provisioning_request() { return _provisioning_request_pending; }
bool WifiService::handle_ble_provisioning_request(bool allowed) {
  _provisioning_request_pending = false;
  if (allowed) {
    test_spy::wifi_provisioning_active = true;
  }
  return allowed;
}

void WifiService::start_provisioning(ProvisioningTransport t) {
  test_spy::wifi_start_provisioning_called = true;
  test_spy::wifi_start_provisioning_transport = t;
  test_spy::wifi_provisioning_active = t != ProvisioningTransport::BleAttached;
  _transport = t;
  stop_local_endpoint();
}

void WifiService::switch_provisioning_transport() { test_spy::wifi_switch_transport_called = true; }

void WifiService::stop_provisioning(bool stop_http_server) {
  test_spy::wifi_stop_provisioning_called = true;
  test_spy::wifi_stop_provisioning_stop_http = stop_http_server;
  test_spy::wifi_provisioning_active = false;
}

bool WifiService::ensure_local_http() {
  ++test_spy::wifi_ensure_local_http_count;
  return test_spy::wifi_ensure_local_http_result;
}

bool WifiService::ensure_local_mdns() {
  ++test_spy::wifi_ensure_local_mdns_count;
  return test_spy::wifi_ensure_local_mdns_result;
}

void WifiService::stop_local_endpoint() { ++test_spy::wifi_stop_local_endpoint_count; }

void WifiService::shutdown() {
  test_spy::wifi_shutdown_called = true;
  test_spy::wifi_provisioning_active = false;
  stop_local_endpoint();
}

void WifiService::clear_credentials() { test_spy::wifi_clear_credentials_called = true; }

bool WifiService::is_online() const { return test_spy::wifi_is_online; }
bool WifiService::is_connecting() const { return test_spy::wifi_is_connecting; }
bool WifiService::is_provisioning() const { return test_spy::wifi_provisioning_active; }
ProvisioningTransport WifiService::current_transport() const { return _transport; }
uint32_t WifiService::ip() const { return 0; }
int WifiService::rssi() const { return test_spy::wifi_rssi; }
WifiDisconnectReason WifiService::last_disconnect_reason() const {
  return WifiDisconnectReason::unknown;
}
bool WifiService::has_been_online() const { return test_spy::wifi_has_been_online; }
uint32_t WifiService::next_deadline_ms() const { return test_spy::wifi_next_deadline_ms; }
void WifiService::tick(uint32_t /*now_ms*/) { test_spy::wifi_tick_called = true; }

// Private — never called via orchestrator stubs
void WifiService::_install_wifi_callbacks() {}
void WifiService::_detach_wifi_callbacks() {}
void WifiService::_on_got_ip(uint32_t /*ip*/) {}
void WifiService::_on_disconnected(WifiDisconnectReason /*r*/) {}
void WifiService::_reset_deadline() {}
void WifiService::_arm_deadline(uint32_t /*window_ms*/) {}
void WifiService::_reset_online_latches() {}
bool WifiService::_post_wifi_disconnected(WifiDisconnectReason /*r*/) { return true; }

// ============================================================================
// AgClient stubs (concrete class — no virtuals; link-time replacement)
// ============================================================================

bool AgClient::begin(const char * /*serial_number*/, NetworkType /*network*/,
                     CellularModem * /*modem*/) {
  return true;
}

AgClientResult AgClient::http_fetch_config(char * /*config_out*/, size_t /*config_size*/,
                                           size_t *bytes_written) {
  if (bytes_written != nullptr) {
    *bytes_written = 0;
  }
  return AgClientResult::Ok;
}

AgClientResult AgClient::http_post_measures(const Measures & /*measures*/, int /*signal*/,
                                            uint32_t /*boot*/) {
  return AgClientResult::Ok;
}

AgClientResult AgClient::http_post_measures(const MeasuresBasic & /*measures*/, int /*signal*/,
                                            uint32_t /*boot*/) {
  return AgClientResult::Ok;
}

AgClientResult AgClient::http_post_measures(const MeasuresAGo & /*measures*/, int /*signal*/,
                                            uint32_t /*boot*/) {
  return AgClientResult::Ok;
}

// ============================================================================
// CloudService stubs — orchestrator wiring only.  The real cloud-task logic
// is exercised in go_cloud.tests.cpp against a separate test_support library.
// ============================================================================

CloudService::CloudService(RtosQueueHandle event_queue, const Deps &deps, const Config &cfg)
    : _event_queue(event_queue), _client(deps.client), _wifi(deps.wifi), _ota(deps.ota), _cfg(cfg),
      _disable_cloud(cfg.disable_cloud), _config_fetch_enabled(cfg.config_fetch_enabled) {}

CloudService::~CloudService() = default;

bool CloudService::start() {
  ++test_spy::cloud_start_count;
  if (test_spy::cloud_start_result) {
    _task_handle = reinterpret_cast<RtosTaskHandle>(1);
  }
  return test_spy::cloud_start_result;
}

void CloudService::stop() {
  ++test_spy::cloud_stop_count;
  _task_handle = nullptr;
  _shutdown_pending = false;
}

void CloudService::arm(bool fire_now) {
  ++test_spy::cloud_arm_count;
  test_spy::cloud_last_arm_fire_now = fire_now;
}

void CloudService::disarm() { ++test_spy::cloud_disarm_count; }

void CloudService::set_disable_cloud(bool disable) {
  _disable_cloud.store(disable);
  ++test_spy::cloud_set_disable_count;
  test_spy::cloud_last_disable_cloud = disable;
}

void CloudService::set_config_fetch_enabled(bool enabled) {
  _config_fetch_enabled.store(enabled);
  ++test_spy::cloud_set_fetch_enabled_count;
  test_spy::cloud_last_config_fetch_enabled = enabled;
}

void CloudService::update_measures_snapshot(const MeasuresAGo &m) {
  ++test_spy::cloud_snapshot_count;
  test_spy::cloud_last_snapshot = m;
}

// CloudService private methods — never reached through orchestrator stubs.
void CloudService::_run() {}
void CloudService::_task_entry(void * /*arg*/) {}
uint32_t CloudService::_run_iteration(uint32_t /*now*/) { return 0; }
void CloudService::_wake() {}
void CloudService::_do_post(uint32_t /*now_ms*/) {}
void CloudService::_do_fetch(uint32_t /*now_ms*/) {}
MeasuresAGo CloudService::_snapshot_copy() { return _latest_snapshot; }

// ============================================================================
// OtaService stubs — orchestrator wiring only.  The real run_ble() /
// run_wifi_check() are thin shells over NimBLE / ESP-IDF (compiled out under
// TEST_HOST) and are HIL-verified.  The by-value EspOtaImageWriter +
// OtaBleService members construct from their host shells (linked into the
// orchestrator test target) but are never driven here.
// ============================================================================

OtaService::OtaService(AgBleServer &server, PowerService &power, const Config &cfg)
    : _server(server), _power(power), _config(cfg), _writer(), _ble_ota(_server, _writer) {}

bool OtaService::setup_ble() {
  test_spy::ota_setup_ble_called = true;
  return test_spy::ota_setup_ble_result;
}

void OtaService::handle_disconnect() { test_spy::ota_handle_disconnect_called = true; }

bool OtaService::is_ble_active() const { return test_spy::ota_is_ble_active; }

void OtaService::discard_ble_start() {
  ++test_spy::ota_discard_ble_start_count;
  test_spy::ota_is_ble_active = false;
}

OtaStatus OtaService::run_ble() {
  ++test_spy::ota_run_ble_count;
  return test_spy::ota_run_ble_result;
}

OtaStatus OtaService::check_wifi_update() const { return OtaStatus::UpToDate; }

OtaStatus OtaService::run_wifi_check(const std::function<void()> &on_download_started) {
  ++test_spy::ota_run_wifi_count;
  if (test_spy::ota_run_wifi_invoke_download_started && on_download_started) {
    on_download_started(); // simulate the first Downloading tick (real image pull)
  }
  return test_spy::ota_run_wifi_result;
}

void OtaService::teardown_ble() {
  test_spy::ota_teardown_ble_called = true;
  ++test_spy::ota_teardown_ble_count;
}

// ============================================================================
// LedService stubs
// ============================================================================

LedService::LedService(const Config & /*config*/) {}
LedService::~LedService() = default;

bool LedService::init(bool) { return true; }
bool LedService::start() { return true; }

void LedService::back_solid(Rgb /*color*/) { ++test_spy::led_back_solid_count; }
void LedService::back_blink(Rgb /*color*/, uint32_t /*period_ms*/) {}
void LedService::back_breathe(Rgb /*color*/, uint32_t /*period_ms*/) {}
void LedService::back_fade_to(Rgb /*color*/, uint32_t /*duration_ms*/) {}
void LedService::back_chase(Rgb /*color*/, uint32_t /*step_ms*/) {}
void LedService::back_off() { ++test_spy::led_back_off_count; }
void LedService::back_restore_brightness(LedBrightness brightness) {
  ++test_spy::led_back_restore_brightness_count;
  test_spy::led_last_back_brightness = brightness;
}
void LedService::back_set_brightness(LedBrightness brightness) {
  ++test_spy::led_back_brightness_count;
  test_spy::led_last_back_brightness = brightness;
  test_spy::led_back_bright_seen |= brightness == LedBrightness::Bright;
}
void LedService::back_play(const BackStep *steps, uint8_t count) {
  ++test_spy::led_back_play_count;
  test_spy::led_last_back_step_count = std::min(count, MAX_SEQUENCE_STEPS);
  for (uint8_t i = 0; i < test_spy::led_last_back_step_count; ++i) {
    test_spy::led_last_back_steps[i] = steps[i];
  }
}
void LedService::back_animate(BackAnimation /*animation*/) {}
void LedService::back_update_aqi(float pm25_ugm3) {
  ++test_spy::led_back_update_aqi_count;
  test_spy::led_last_aqi_pm25 = pm25_ugm3;
}
void LedService::back_update_co2(int ppm) {
  ++test_spy::led_back_update_co2_count;
  test_spy::led_last_co2_ppm = ppm;
}
void LedService::back_clear_aqi() { ++test_spy::led_back_clear_aqi_count; }

void LedService::touch_flash(TouchPad /*pad*/) {}
void LedService::touch_set_all(bool on) {
  ++test_spy::led_touch_set_all_count;
  test_spy::led_last_touch_all_on = on;
  test_spy::led_touch_all_on_seen |= on;
}
void LedService::touch_set_intensity(TouchLedIntensity intensity) {
  ++test_spy::led_touch_intensity_count;
  test_spy::led_last_touch_intensity = intensity;
  test_spy::led_touch_bright_seen |= intensity == TouchLedIntensity::Bright;
}

bool LedService::_is_inert() const { return true; }
void LedService::_enqueue(const Cmd & /*cmd*/) {}
void LedService::_process_cmd(const Cmd & /*cmd*/, uint32_t /*now_ms*/) {}
void LedService::_tick_back(uint32_t /*now_ms*/) {}
void LedService::_tick_touch(uint32_t /*now_ms*/) {}
void LedService::_render_back() {}
void LedService::_render_touch() {}
bool LedService::_is_back_static() const { return true; }
Rgb LedService::_compute_back_frame(uint32_t /*now_ms*/) { return {}; }
Rgb LedService::_compute_primitive_frame(BackEffectState::Type /*type*/, Rgb /*color*/,
                                         uint32_t /*param_ms*/, Rgb /*fade_from*/,
                                         uint32_t /*elapsed_ms*/) const {
  return {};
}
bool LedService::_is_primitive_done(BackEffectState::Type /*type*/, uint32_t /*param_ms*/,
                                    uint32_t /*elapsed_ms*/) const {
  return true;
}
uint32_t LedService::_sequence_step_duration(const BackStep & /*step*/) const { return 0; }
void LedService::_advance_sequence(uint32_t /*now_ms*/) {}
void LedService::_apply_auto_restore(uint32_t /*now_ms*/) {}
void LedService::_start_back_effect(BackEffectState::Type /*type*/, Rgb /*color*/,
                                    uint32_t /*param_ms*/, uint32_t /*now_ms*/) {}
void LedService::_clear_saved_effect() {}
LedService::BackEffectState::Type LedService::_step_to_type(BackStep::Effect /*e*/) {
  return BackEffectState::Type::Off;
}

void LedService::_task_entry(void * /*arg*/) {}
void LedService::_run() {}

#ifdef TEST_HOST
void LedService::pump_for_test(uint32_t /*now_ms*/) {}
#endif

// ============================================================================
// BuzzerService stubs
// ============================================================================

#include "buzzer/go_buzzer.h"

BuzzerService::BuzzerService(const Config & /*config*/) {}
BuzzerService::~BuzzerService() = default;

bool BuzzerService::init() { return true; }
bool BuzzerService::start() { return true; }

void BuzzerService::play(const Note * /*notes*/, uint8_t /*count*/) {
  ++test_spy::buzzer_play_count;
}
void BuzzerService::beep(uint32_t /*freq_hz*/, uint32_t /*duration_ms*/) {}
void BuzzerService::acknowledge_refresh() { ++test_spy::buzzer_refresh_ack_count; }
void BuzzerService::set_enabled(bool /*enabled*/) {}
void BuzzerService::stop() {}
bool BuzzerService::is_playing() const { return false; }
bool BuzzerService::enabled() const { return false; }

bool BuzzerService::_is_inert() const { return true; }
void BuzzerService::_enqueue(const Cmd & /*cmd*/) {}
void BuzzerService::_process_cmd(const Cmd & /*cmd*/, uint32_t /*now_ms*/) {}
void BuzzerService::_tick_playback(uint32_t /*now_ms*/) {}
void BuzzerService::_start_note(uint32_t /*now_ms*/) {}
void BuzzerService::_stop_playback(uint32_t /*now_ms*/) {}
void BuzzerService::_drain_queue() {}

void BuzzerService::_task_entry(void * /*arg*/) {}
void BuzzerService::_run() {}

#ifdef TEST_HOST
void BuzzerService::pump_for_test(uint32_t /*now_ms*/) {}
#endif

// ============================================================================
// play_synced stub
// ============================================================================

#include "go_melody_sync.h"

uint32_t play_synced(BuzzerService & /*buzzer*/, LedService & /*led*/, MelodySelect /*melody*/) {
  if (test_spy::during_melody) {
    test_spy::during_melody();
  }
  return 0;
}

bool BleService::set_connectable(bool allowed) {
  test_spy::ble_connectable = allowed;
  return true;
}
void CloudService::request_stop() {
  ++test_spy::cloud_request_stop_count;
  test_spy::connectivity_calls.push_back("cloud_stop_requested");
  if (_task_handle != nullptr || !test_spy::cloud_stop_ready) {
    _shutdown_pending = true;
  }
}
bool CloudService::stop_pending() const { return _shutdown_pending.load(); }
void CloudService::complete_stop() {
  test_spy::connectivity_calls.push_back("cloud_stopped");
  stop();
}
bool WifiService::request_suspend(SuspendMode mode) {
  if (suspension_pending()) {
    return true;
  }
  if (driver_released()) {
    mode = SuspendMode::ReleaseDriver;
  }
  switch (mode) {
  case SuspendMode::Services:
    _state.store(WifiState::SuspendingServices);
    break;
  case SuspendMode::StopWifi:
    _state.store(WifiState::Suspending);
    break;
  case SuspendMode::ReleaseDriver:
    _state.store(WifiState::Releasing);
    break;
  }
  ++test_spy::wifi_suspend_count;
  test_spy::wifi_suspend_mode = mode;
  test_spy::connectivity_calls.push_back("wifi_suspend_requested");
  return true;
}
void WifiService::complete_suspend(bool success) {
  const auto state = _state.load();
  if (!suspension_pending()) {
    return;
  }
  if (state == WifiState::SuspendingServices) {
    _state.store(success ? WifiState::ServicesSuspended : WifiState::ServicesCleanupFailed);
    return;
  }
  if (!success) {
    _state.store(WifiState::CleanupFailed);
    return;
  }
  _state.store(state == WifiState::Releasing ? WifiState::Released : WifiState::Suspended);
}

bool WifiService::suspension_pending() const {
  const auto state = _state.load();
  return state == WifiState::SuspendingServices || state == WifiState::Suspending ||
         state == WifiState::Releasing;
}
bool WifiService::station_retained() const {
  const auto state = _state.load();
  return state == WifiState::SuspendingServices || state == WifiState::ServicesSuspended ||
         state == WifiState::ServicesCleanupFailed;
}
bool WifiService::is_suspended() const {
  return _state.load() != WifiState::Active && !station_retained();
}
bool WifiService::driver_released() const { return _state.load() == WifiState::Released; }

bool WifiService::resume_station(const WifiStaticIpConfig *ip, const char *saved_ssid) {
  test_spy::wifi_resume_ssid = saved_ssid != nullptr ? saved_ssid : "";
  ++test_spy::wifi_resume_count;
  if (station_retained()) {
    _state.store(WifiState::Active);
    return true;
  }
  _state.store(WifiState::Active);
  test_spy::connectivity_calls.push_back("wifi_resume");
  connect_with_saved_credentials(ip);
  return true;
}

// Persistent measurement logging service boundary.
bool StorageService::append_measurement(const MeasurementLogRecord &record) {
  ++test_spy::measurement_appends;
  test_spy::last_measurement = record;
  if (_log_sequence == 0) {
    _log_sequence = 1;
  }
  return true;
}
bool StorageService::close_measurements() {
  ++test_spy::measurement_closes;
  return test_spy::measurement_sync_ok;
}
bool StorageService::resume_measurements(uint32_t sequence) {
  ++test_spy::measurement_resumes;
  _log_sequence = sequence;
  return true;
}
bool StorageService::finish_measurements() {
  _log_sequence = 0;
  return close_measurements();
}
bool StorageService::clear_measurements() {
  test_spy::measurements_cleared = true;
  _log_sequence = 0;
  return test_spy::measurement_sync_ok;
}

void BleService::handle_measurement_list(uint32_t after) {
  test_spy::ble_measurement_list_after = after;
}
void BleService::handle_measurement_start(uint32_t sequence) {
  test_spy::ble_measurement_start = sequence;
}
void BleService::handle_measurement_delete(uint32_t sequence) {
  test_spy::ble_measurement_delete = sequence;
}

/**
 * AirGradient Go — GoApp test stubs
 *
 * Provides observable stub implementations for services and free functions
 * that GoApp calls.  Follows the same pattern as go_orchestrator_stubs.cpp.
 *
 * The stubs replace the real .cpp files at link time — only go_app.cpp
 * (the code under test) is compiled from production sources.
 */

#include "go_ble.h"
#include "go_cloud.h"
#include "go_display.h"
#include "go_input.h"
#include "go_local_api.h"
#include "go_orchestrator.h"
#include "go_ota.h"
#include "go_power.h"
#include "go_sensor_producer.h"
#include "services/sensor_manager.h"
#include "go_storage.h"
#include "go_ulp.h"
#include "gps/gps_service.h"
#include "services/ag_client.h"
#include "go_wifi.h"
#include "services/wifi_manager.h"
#include "services/local_server.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

// ============================================================================
// test_spy — observable state written by stubs, read by test assertions
// ============================================================================

namespace test_spy {
uint32_t buzzer_play_count = 0;
uint32_t led_animation_count = 0;
bool led_preserve_output = false;
uint32_t synced_melody_count = 0;
WifiScanCompleteCallback wake_wifi_scan_callback;
WifiScanConfig wake_wifi_scan_config;
std::vector<WifiSavedNetwork> wake_wifi_saved_networks;
std::string wake_wifi_selected_ssid;
WifiStatus wake_wifi_start_result = WifiStatus::Ok;
WifiStatus wake_wifi_stop_result = WifiStatus::Ok;
int wake_wifi_scan_count = 0;
int wake_wifi_stop_count = 0;

// --- RTC state ---
RtcAppState rtc_state{};
RtcDisplaySnapshot rtc_snapshot{};
bool rtc_snapshot_valid = false;

// --- SensorManager ---
int warmup_step_count = 0;
std::vector<std::string> fast_path_events;
bool gas_begin_ok = false;
TVOCNOxData gas_sample{};
int gas_read_count = 0;
int gas_fail_read = 0;
int gas_cancel_count = 0;
bool light_sleep_failure = false;
int light_sleep_fallback_count = 0;
bool fast_path_timer_only = true;
bool pm_sleep_ok = true;
std::function<void()> after_pm_sleep;
std::function<void()> after_cache;
std::function<void()> before_sensor_measurement;
SensorGroup last_sensor_groups = SensorGroup::None;
int pm_sleep_count = 0;
Measures measures_to_return{};
uint32_t co2_abc_period_apply_count = 0;
int last_co2_abc_period_days = 0;
Co2AbcPeriodResult co2_abc_period_result = Co2AbcPeriodResult::Success;

// --- SensorProducer ---
bool sensor_started = false;
bool sensor_stopped = false;

// --- GpsService ---
bool gps_started = false;
bool gps_stopped = false;
bool gps_sleep_requested = false;
bool gps_sleeping_started = false;
uint32_t gps_sleep_interval_ms = 0;
uint32_t gps_sleep_request_count = 0;
uint32_t gps_remaining_ms = 0;
int gps_initial_baud = 0;
uint64_t gps_initial_deadline_ms = 0;
bool gps_fast_path_sleep_probe = false;
uint32_t gps_sleep_duration_ms = 0;
bool gps_sleep_ok = true;
std::function<void()> on_gps_sleep_request;

// --- InputService ---
bool input_started = false;
bool input_stopped = false;
InputService::Config input_config{};

UIManager::Config ui_config{};

// --- StorageService ---
int measurement_appends = 0;
int measurement_closes = 0;
int measurement_resumes = 0;
bool measurement_sync_ok = true;
bool measurements_cleared = false;
MeasurementLogRecord last_measurement{};
bool cache_measurement_called = false;
MeasuresAGo last_cached_measurement{};
std::vector<MeasuresAGo> cached_measurements;
bool route_started = false;
bool create_route_result = true;
bool route_exists_result = false;
std::function<void()> before_create_route;
bool route_resumed = false;
uint32_t route_session_id = 0;
bool route_point_appended = false;
RoutePoint last_route_point{};
bool route_ended = false;
bool route_file_open = false;
bool cache_backed_up = false;
bool cache_restored = false;
bool storage_init_called = false;
bool resume_route_result = true;
bool append_route_point_result = true;
bool append_route_point_sync_failure = false;
uint32_t route_point_count = 0;

// --- PowerService ---
bool bms_polled = false;
int bms_poll_count = 0;
bool state_saved = false;
RtcAppState last_saved_state{};
PowerSnapshot snapshot_to_return{};
PowerService::SleepDecision sleep_decision_to_return = {PowerService::SleepType::Deep, 60000};
uint32_t last_sleep_awake_ms = 0;
bool enter_sleep_called = false;
uint32_t enter_sleep_duration_ms = 0;
bool should_hold_pm_result = false;
bool shutdown_called = false;
bool power_on_reset = false;
int power_button_level = 1;
bool pm_power_enabled = true;
bool ext_watchdog_fed = false;
bool lp_feeder_started = false;
bool shutdown_prepared = false;
int light_sleep_count = 0;
uint32_t light_sleep_duration_ms = 0;
bool light_sleep_prepared = true;
std::function<bool()> light_sleep_callback;
int ext_watchdog_feed_count = 0;
WakeCause wake_cause = WakeCause::PowerOn;

// --- BleService ---
bool ble_init_called = false;

// --- WifiService ---
bool wifi_shutdown_called = false;
bool wifi_has_saved_networks = false;
bool wifi_connect_saved_called = false;
bool wifi_try_fallback_called = false;

// --- Orchestrator ---
bool orchestrator_init_called = false;
bool orchestrator_run_called = false;
WakeCause orchestrator_wake_cause = WakeCause::PowerOn;
BootHandoff orchestrator_handoff{};
RtcAppState orchestrator_rtc_state{};
RtosQueueHandle orchestrator_event_queue = nullptr;
GoLocalApiService *orchestrator_local_api = nullptr;
SystemInfo orchestrator_local_api_system_info{};
LocalServer *wifi_local_server = nullptr;
LocalServer *generic_local_server = nullptr;
std::string wifi_serial_number;
std::string wifi_firmware_version;
std::string wifi_model;
std::string wifi_ap_ssid;
std::string wifi_hostname;
uint16_t wifi_http_port = 0;
HttpServer *generic_local_http = nullptr;
MeasuresProvider *generic_local_measures = nullptr;
ConfigProvider *generic_local_config = nullptr;
ActionHandler *generic_local_actions = nullptr;
ConfigAccess generic_local_config_access = ConfigAccess::Disabled;

// --- SerialCommandService ---
uint32_t serial_command_start_count = 0;

// --- BmsDevice ---
float bms_battery_pct = -1.0f;

void reset() {
  measurement_appends = measurement_closes = measurement_resumes = 0;
  measurement_sync_ok = true;
  measurements_cleared = false;
  last_measurement = {};
  buzzer_play_count = 0;
  led_animation_count = 0;
  led_preserve_output = false;
  synced_melody_count = 0;
  wake_wifi_scan_callback = nullptr;
  wake_wifi_scan_config = {};
  wake_wifi_saved_networks.clear();
  wake_wifi_selected_ssid.clear();
  wake_wifi_start_result = WifiStatus::Ok;
  wake_wifi_stop_result = WifiStatus::Ok;
  wake_wifi_scan_count = 0;
  wake_wifi_stop_count = 0;
  wifi_has_saved_networks = false;

  rtc_state = RtcAppState{};
  rtc_snapshot = RtcDisplaySnapshot{};
  rtc_snapshot_valid = false;

  warmup_step_count = 0;
  fast_path_events.clear();
  gas_begin_ok = false;
  gas_sample = {};
  gas_read_count = 0;
  gas_fail_read = 0;
  gas_cancel_count = 0;
  light_sleep_failure = false;
  light_sleep_fallback_count = 0;
  fast_path_timer_only = true;
  pm_sleep_ok = true;
  after_pm_sleep = nullptr;
  after_cache = nullptr;
  before_sensor_measurement = nullptr;
  last_sensor_groups = SensorGroup::None;
  pm_sleep_count = 0;
  measures_to_return = Measures{};
  co2_abc_period_apply_count = 0;
  last_co2_abc_period_days = 0;
  co2_abc_period_result = Co2AbcPeriodResult::Success;

  sensor_started = false;
  sensor_stopped = false;

  gps_started = false;
  gps_stopped = false;
  gps_sleep_requested = false;
  gps_sleeping_started = false;
  gps_sleep_interval_ms = 0;
  gps_sleep_request_count = 0;
  gps_remaining_ms = 0;
  gps_initial_baud = 0;
  gps_initial_deadline_ms = 0;
  gps_fast_path_sleep_probe = false;
  gps_sleep_duration_ms = 0;
  gps_sleep_ok = true;
  on_gps_sleep_request = nullptr;

  input_started = false;
  input_stopped = false;
  input_config = {};
  ui_config = {};

  cache_measurement_called = false;
  last_cached_measurement = MeasuresAGo{};
  cached_measurements.clear();
  route_started = false;
  create_route_result = true;
  route_exists_result = false;
  before_create_route = nullptr;
  route_resumed = false;
  route_session_id = 0;
  route_point_appended = false;
  last_route_point = RoutePoint{};
  route_ended = false;
  route_file_open = false;
  cache_backed_up = false;
  cache_restored = false;
  storage_init_called = false;
  resume_route_result = true;
  append_route_point_result = true;
  append_route_point_sync_failure = false;
  route_point_count = 0;

  bms_polled = false;
  bms_poll_count = 0;
  state_saved = false;
  last_saved_state = RtcAppState{};
  snapshot_to_return = PowerSnapshot{};
  sleep_decision_to_return = {PowerService::SleepType::Deep, 60000};
  last_sleep_awake_ms = 0;
  enter_sleep_called = false;
  enter_sleep_duration_ms = 0;
  should_hold_pm_result = false;
  shutdown_called = false;
  power_on_reset = false;
  power_button_level = 1;
  pm_power_enabled = true;
  ext_watchdog_fed = false;
  lp_feeder_started = false;
  shutdown_prepared = false;
  light_sleep_count = 0;
  light_sleep_duration_ms = 0;
  light_sleep_prepared = true;
  light_sleep_callback = {};
  ext_watchdog_feed_count = 0;
  wake_cause = WakeCause::PowerOn;

  ble_init_called = false;

  wifi_shutdown_called = false;
  wifi_has_saved_networks = false;
  wifi_connect_saved_called = false;
  wifi_try_fallback_called = false;

  orchestrator_init_called = false;
  orchestrator_run_called = false;
  orchestrator_wake_cause = WakeCause::PowerOn;
  orchestrator_handoff = BootHandoff{};
  orchestrator_rtc_state = RtcAppState{};
  orchestrator_event_queue = nullptr;
  orchestrator_local_api = nullptr;
  orchestrator_local_api_system_info = SystemInfo{};
  wifi_local_server = nullptr;
  generic_local_server = nullptr;
  wifi_serial_number.clear();
  wifi_firmware_version.clear();
  wifi_model.clear();
  wifi_ap_ssid.clear();
  wifi_hostname.clear();
  wifi_http_port = 0;
  generic_local_http = nullptr;
  generic_local_measures = nullptr;
  generic_local_config = nullptr;
  generic_local_actions = nullptr;
  generic_local_config_access = ConfigAccess::Disabled;

  serial_command_start_count = 0;

  bms_battery_pct = -1.0f;

  DisplayService::spy_deep_sleep_called = false;
  DisplayService::spy_init_count = 0;
  DisplayService::spy_init_delay_ms = 0;
  DisplayService::spy_update_count = 0;
  DisplayService::spy_sync_update_count = 0;
  DisplayService::spy_flush_count = 0;
  DisplayService::spy_last_screen = Screen::Home;
  DisplayService::spy_last_init_deferred = false;
  DisplayService::spy_last_init_skipped = false;
  DisplayService::spy_last_update_wait = false;
  DisplayService::spy_worker_busy = false;
  DisplayService::spy_on_init = nullptr;
}

} // namespace test_spy

// ============================================================================
// SerialCommandService stubs
// ============================================================================

SerialCommandService::SerialCommandService(RtosQueueHandle event_queue,
                                           SerialCommandChannel &channel)
    : _event_queue(event_queue), _channel(channel) {}

bool SerialCommandService::start() {
  ++test_spy::serial_command_start_count;
  return true;
}

void SerialCommandService::stop_receiving() {}

void SerialCommandService::complete(const SerialCommandResult & /*result*/) {}

bool UsbSerialCommandChannel::initialize() { return true; }

int UsbSerialCommandChannel::read_bytes(char * /*buffer*/, size_t /*buffer_size*/,
                                        uint32_t /*timeout_ms*/) {
  return 0;
}

bool UsbSerialCommandChannel::write_response(const char * /*response*/, size_t /*response_size*/) {
  return true;
}

LocalServer::LocalServer(HttpServer &server, const Providers &providers)
    : _server(server), _measures(providers.measures), _config(providers.config),
      _config_access(providers.config_access), _actions(providers.actions) {
  test_spy::generic_local_server = this;
  test_spy::generic_local_http = &server;
  test_spy::generic_local_measures = &providers.measures;
  test_spy::generic_local_config = providers.config;
  test_spy::generic_local_actions = providers.actions;
  test_spy::generic_local_config_access = providers.config_access;
}

LocalServer::~LocalServer() = default;

// ============================================================================
// SensorManager stubs
// ============================================================================

#include "services/sensor_manager.h"

SensorManager::SensorManager(Sensors &sensors) : _sensors(sensors) {}
SensorManager::~SensorManager() = default;

void SensorManager::warmup_step(bool /*condition_gas*/) { test_spy::warmup_step_count++; }
void SensorManager::warmup() {}
bool SensorManager::pm_sleep() {
  test_spy::pm_sleep_count++;
  test_spy::fast_path_events.push_back("pm_sleep");
  if (test_spy::after_pm_sleep) {
    test_spy::after_pm_sleep();
  }
  return test_spy::pm_sleep_ok;
}
bool SensorManager::start_tvoc_nox_conditioning() {
  test_spy::fast_path_events.push_back("gas_begin");
  return test_spy::gas_begin_ok;
}
bool SensorManager::read_tvoc_nox_raw(TVOCNOxData &out) {
  test_spy::fast_path_events.push_back("gas_read");
  ++test_spy::gas_read_count;
  if (test_spy::gas_read_count == test_spy::gas_fail_read) {
    out = {};
    return false;
  }
  out = test_spy::gas_read_count == 1 ? TVOCNOxData{100, 123, 200, 456} : test_spy::gas_sample;
  return true;
}
bool SensorManager::stop_tvoc_nox_measurement() {
  ++test_spy::gas_cancel_count;
  test_spy::fast_path_events.push_back("gas_stop");
  return true;
}
void SensorManager::pm_wake() {}
Co2CalibrationResult SensorManager::calibrate_co2() { return Co2CalibrationResult::Unsupported; }
Co2AbcPeriodResult SensorManager::set_co2_abc_period_days(int days) {
  ++test_spy::co2_abc_period_apply_count;
  test_spy::last_co2_abc_period_days = days;
  return test_spy::co2_abc_period_result;
}

bool SensorManager::configure_tvoc_nox_index(uint32_t /*sampling_interval_ms*/,
                                             int /*tvoc_learning_offset*/,
                                             int /*nox_learning_offset*/) {
  return false;
}
TvocNoxLearningOffsetResult
SensorManager::set_tvoc_nox_learning_offsets(int /*tvoc_learning_offset*/,
                                             int /*nox_learning_offset*/) {
  return TvocNoxLearningOffsetResult::Unsupported;
}
void SensorManager::set_tvoc_nox_compensation(float /*temperature_c*/, float /*humidity_pct*/) {}

Measures SensorManager::start_measures(int /*iterations*/, SensorGroup groups) {
  test_spy::fast_path_events.push_back("measure");
  test_spy::last_sensor_groups = groups;
  if (test_spy::before_sensor_measurement) {
    test_spy::before_sensor_measurement();
  }
  return test_spy::measures_to_return;
}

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

void SensorProducer::stop(bool /*sleep_pm*/) { test_spy::sensor_stopped = true; }

void SensorProducer::request_measurement(uint8_t /*iterations*/, SensorGroup /*groups*/,
                                         MeasurementOrigin /*origin*/) {}
void SensorProducer::request_co2_calibration() {}
void SensorProducer::request_prepare() {}
void SensorProducer::request_pm_sleep() {}
void SensorProducer::request_self_test() {}
void SensorProducer::request_co2_abc_period(int /*days*/) {}
void SensorProducer::request_tvoc_nox_learning_offsets(int /*tvoc_learning_offset*/,
                                                       int /*nox_learning_offset*/) {}

// ============================================================================
// GpsService stubs
// ============================================================================

GpsService::GpsService(GpsDriver &driver, RtosQueueHandle event_queue, const Config &config)
    : _driver(driver), _event_queue(event_queue), _config(config), _baud_rate(config.expected_baud),
      _wake_deadline_ms(config.wake_deadline_ms) {
  test_spy::gps_initial_baud = config.expected_baud;
  test_spy::gps_initial_deadline_ms = config.wake_deadline_ms;
  test_spy::gps_fast_path_sleep_probe = config.fast_path_sleep_probe;
}

GpsService::~GpsService() = default;

bool GpsService::start(uint32_t initial_sleep_interval_ms) {
  return initial_sleep_interval_ms == 0 ? acquire() : maintain_sleep(initial_sleep_interval_ms);
}

bool GpsService::acquire() {
  test_spy::gps_started = true;
  return true;
}

bool GpsService::maintain_sleep(uint32_t interval_ms) {
  test_spy::gps_sleeping_started = true;
  test_spy::gps_sleep_interval_ms = interval_ms;
  return interval_ms != 0;
}

void GpsService::stop() { test_spy::gps_stopped = true; }

bool GpsService::request_sleep(uint32_t duration_ms) {
  test_spy::fast_path_events.push_back("gps_sleep");
  test_spy::gps_sleep_requested = true;
  ++test_spy::gps_sleep_request_count;
  test_spy::gps_sleep_duration_ms = duration_ms;
  if (test_spy::on_gps_sleep_request) {
    test_spy::on_gps_sleep_request();
  }
  if (duration_ms == 0 || _wake_deadline_ms > RTOS::get_retained_time_ms() ||
      !test_spy::gps_sleep_ok) {
    return false;
  }
  test_spy::gps_remaining_ms = duration_ms;
  _wake_deadline_ms = RTOS::get_retained_time_ms() + duration_ms;
  return true;
}
uint32_t GpsService::sleep_remaining_ms() const { return test_spy::gps_remaining_ms; }
uint64_t GpsService::sleep_deadline_ms() const { return _wake_deadline_ms; }

GpsData GpsService::get_latest_fix() const { return GpsData{}; }

void GpsService::set_posting_interval_ms(int /*interval_ms*/) {}

void GpsService::set_aiding_data(const GpsAidingData & /*data*/) {}

// ============================================================================
// InputService stubs
// ============================================================================

InputService::InputService(CapTouchSensor &touch, const gpio::Hal &gpio,
                           RtosQueueHandle event_queue, const Config &config)
    : _touch(touch), _gpio(gpio), _event_queue(event_queue), _config(config) {
  test_spy::input_config = config;
}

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

bool StorageService::init() {
  test_spy::storage_init_called = true;
  return true;
}

void StorageService::cache_measurement(const MeasuresAGo &m) {
  test_spy::cache_measurement_called = true;
  test_spy::fast_path_events.push_back("cache");
  if (test_spy::after_cache) {
    test_spy::after_cache();
  }
  test_spy::last_cached_measurement = m;
  test_spy::cached_measurements.push_back(m);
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

void StorageService::backup_cache() const { test_spy::cache_backed_up = true; }

void StorageService::restore_cache() { test_spy::cache_restored = true; }

void StorageService::clear_cache() {}

bool StorageService::create_route(uint32_t session_id) {
  if (test_spy::before_create_route) {
    test_spy::before_create_route();
  }
  if (!test_spy::create_route_result) {
    return false;
  }
  test_spy::route_started = true;
  test_spy::route_file_open = true;
  test_spy::route_session_id = session_id;
  return true;
}

bool StorageService::resume_route(uint32_t session_id) {
  if (!test_spy::resume_route_result) {
    return false;
  }
  test_spy::route_resumed = true;
  test_spy::route_file_open = true;
  test_spy::route_session_id = session_id;
  return true;
}

bool StorageService::route_file_exists(uint32_t /*session_id*/) const {
  return test_spy::route_exists_result;
}

bool StorageService::append_route_point(const RoutePoint &point) {
  test_spy::route_point_appended = true;
  test_spy::last_route_point = point;
  if (test_spy::append_route_point_result || test_spy::append_route_point_sync_failure) {
    ++test_spy::route_point_count;
  }
  return test_spy::append_route_point_result && !test_spy::append_route_point_sync_failure;
}

bool StorageService::end_route() {
  if (!test_spy::route_file_open) {
    return true;
  }
  test_spy::route_file_open = false;
  test_spy::route_ended = true;
  test_spy::route_point_count = 0;
  return true;
}

bool StorageService::is_route_active() const { return test_spy::route_file_open; }

uint32_t StorageService::current_route_point_count() const { return test_spy::route_point_count; }

bool StorageService::delete_route(uint32_t /*session_id*/) { return true; }

uint32_t StorageService::current_route_session_id() const { return test_spy::route_session_id; }

bool StorageService::clear_routes() { return true; }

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

bool PowerService::rekick_pmid_if_collapsed(const BmsTelemetry & /*t*/, BmsPowerSource /*src*/) {
  return false;
}

bool PowerService::ensure_pmid_healthy() { return false; }

void PowerService::recover_pm_sensor() {}

bool PowerService::reset_watchdog() { return true; }

void PowerService::shutdown() {
  test_spy::shutdown_called = true;
  test_spy::shutdown_prepared =
      !test_spy::lp_feeder_started && test_spy::ext_watchdog_fed && !test_spy::pm_power_enabled &&
      DisplayService::spy_deep_sleep_called && DisplayService::spy_sync_update_count > 0 &&
      DisplayService::spy_last_screen == Screen::ShutdownUser;
}

bool PowerService::set_watchdog_timeout_ms(uint32_t /*timeout_ms*/) { return true; }

void PowerService::save_state(const RtcAppState &state) {
  test_spy::state_saved = true;
  test_spy::last_saved_state = state;
  test_spy::rtc_state = state;
}

RtcAppState PowerService::load_state() const { return test_spy::rtc_state; }

PowerService::SleepDecision PowerService::decide_sleep(const GoSettings & /*settings*/,
                                                       LockState /*lock_state*/,
                                                       TrackingState /*tracking*/,
                                                       uint32_t awake_ms,
                                                       bool /*wifi_fallback*/) const {
  test_spy::last_sleep_awake_ms = awake_ms;
  return test_spy::sleep_decision_to_return;
}

bool PowerService::should_hold_pm_sensor(uint32_t /*sleep_duration_ms*/) const {
  return test_spy::should_hold_pm_result;
}

bool PowerService::should_sleep_pm_sensor(uint32_t /*measure_interval_ms*/) const { return false; }

void PowerService::set_pm_power(bool on) { test_spy::pm_power_enabled = on; }

void PowerService::enter_sleep(uint32_t sleep_duration_ms) {
  test_spy::enter_sleep_called = true;
  test_spy::enter_sleep_duration_ms = sleep_duration_ms;
}

bool PowerService::enter_light_sleep(uint32_t sleep_duration_ms, bool wake_on_button) {
  ++test_spy::light_sleep_count;
  test_spy::light_sleep_duration_ms = sleep_duration_ms;
  if (!wake_on_button) {
    test_spy::fast_path_events.push_back("sleep");
    if (test_spy::light_sleep_failure) {
      ++test_spy::light_sleep_fallback_count;
      RTOS::delay_ms(sleep_duration_ms);
    } else if (test_spy::light_sleep_callback) {
      (void)test_spy::light_sleep_callback();
    } else {
      RTOS::delay_ms(sleep_duration_ms);
    }
    return false;
  }
  test_spy::fast_path_timer_only = false;
  test_spy::light_sleep_prepared &=
      !test_spy::shutdown_called && !test_spy::lp_feeder_started && !test_spy::pm_power_enabled &&
      DisplayService::spy_deep_sleep_called &&
      test_spy::ext_watchdog_feed_count >= test_spy::light_sleep_count;
  return test_spy::light_sleep_callback ? test_spy::light_sleep_callback() : true;
}

WakeCause PowerService::get_wake_cause() { return test_spy::wake_cause; }

bool PowerService::is_power_on_reset() { return test_spy::power_on_reset; }

bool PowerService::is_fast_path_wake(WakeCause cause, const RtcAppState &state) {
  return cause == WakeCause::Timer && state.lock_state == LockState::Locked;
}

void PowerService::release_sleep_gpio_holds(int /*pin_pm_power*/) {}

void PowerService::init_ext_watchdog() {}

void PowerService::reset_ext_watchdog() {
  test_spy::ext_watchdog_fed = true;
  ++test_spy::ext_watchdog_feed_count;
}

void PowerService::configure_wake_sources(uint32_t /*timer_ms*/) {}

// ============================================================================
// Free functions from go_power.h
// ============================================================================

RtcAppState load_rtc_app_state() { return test_spy::rtc_state; }

// ============================================================================
// BleService stubs
// ============================================================================

BleService::BleService(RtosQueueHandle /*event_queue*/, StorageService &storage,
                       AgBleServer & /*ble_server*/)
    : _event_queue(nullptr), _storage(storage), _server(nullptr) {}

bool BleService::init(const char * /*serial*/, const char *, const char *) {
  test_spy::ble_init_called = true;
  return true;
}

void BleService::deinit() {}
bool BleService::is_initialized() const { return false; }
bool BleService::is_connected() const { return false; }
bool BleService::is_authenticated() const { return false; }
void BleService::notify_measures(const MeasuresAGo & /*m*/, const GpsData & /*gps*/,
                                 time_t /*ts*/) {}
void BleService::update_status(const PowerSnapshot & /*power*/, const GpsData & /*gps*/,
                               uint32_t /*session_id*/, TrackingState /*state*/,
                               uint32_t /*remaining_minutes*/) {}
void BleService::notify_charging_status(const PowerSnapshot & /*power*/, const GpsData & /*gps*/,
                                        uint32_t /*session_id*/, TrackingState /*state*/,
                                        uint32_t /*remaining_minutes*/) {}
void BleService::notify_disconnect(BleDiscReason /*reason*/) {}
void BleService::update_config(const GoSettings & /*settings*/) {}
void BleService::notify_config(const GoSettings & /*prev*/, const GoSettings & /*cur*/) {}
void BleService::notify_command_progress(BleCommand /*cmd*/) {}
void BleService::notify_command_result(BleCommand /*cmd*/, bool /*success*/,
                                       const char * /*error*/) {}
bool BleService::delete_all_bonds() { return true; }
size_t BleService::take_pending_config_write(uint8_t * /*buf*/, size_t /*buf_size*/) { return 0; }
size_t BleService::take_pending_history_write(uint8_t * /*buf*/, size_t /*buf_size*/) { return 0; }
void BleService::handle_history_list() {}
void BleService::handle_history_start(uint32_t /*session_id*/) {}
void BleService::handle_history_fill(const uint32_t * /*indices*/, size_t /*count*/) {}
void BleService::handle_history_end() {}
void BleService::handle_history_delete(uint32_t /*session_id*/) {}
void BleService::notify_history_error(const char * /*err*/) {}
BleConfigDecodeResult BleService::decode_config_write(const uint8_t * /*buf*/, size_t /*len*/,
                                                      GoSettings & /*settings*/) {
  return {};
}
BleHistoryDecodeResult BleService::decode_history_write(const uint8_t * /*buf*/, size_t /*len*/) {
  return {};
}

// BleService private methods (never called in app tests)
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
// WifiService stubs
// ============================================================================

WifiService::WifiService(RtosQueueHandle event_queue, const Deps &deps, const Config &cfg)
    : _event_queue(event_queue), _wifi(deps.wifi), _ble(deps.ble), _http(deps.http),
      _local_server(deps.local_server), _cfg(cfg) {
  test_spy::wifi_local_server = &deps.local_server;
  test_spy::wifi_serial_number = cfg.serial_number != nullptr ? cfg.serial_number : "";
  test_spy::wifi_firmware_version = cfg.firmware_version != nullptr ? cfg.firmware_version : "";
  test_spy::wifi_model = cfg.model != nullptr ? cfg.model : "";
  test_spy::wifi_ap_ssid = cfg.ap_ssid != nullptr ? cfg.ap_ssid : "";
  test_spy::wifi_hostname = cfg.hostname != nullptr ? cfg.hostname : "";
  test_spy::wifi_http_port = cfg.http_port;
}

WifiService::~WifiService() = default;

bool WifiService::has_saved_networks() const { return test_spy::wifi_has_saved_networks; }

void WifiService::connect_with_saved_credentials(const WifiStaticIpConfig * /*static_ip*/,
                                                 bool /*retain_for_ble*/) {
  test_spy::wifi_connect_saved_called = true;
}

void WifiService::schedule_reconnect(const WifiStaticIpConfig * /*static_ip*/) {}

void WifiService::try_default_fallback_credentials() { test_spy::wifi_try_fallback_called = true; }

void WifiService::start_provisioning(ProvisioningTransport /*t*/) {}
void WifiService::switch_provisioning_transport() {}
void WifiService::stop_provisioning(bool /*stop_http_server*/) {}
bool WifiService::ensure_local_http() { return true; }
bool WifiService::ensure_local_mdns() { return true; }
void WifiService::stop_local_endpoint() {}
void WifiService::shutdown() { test_spy::wifi_shutdown_called = true; }
void WifiService::clear_credentials() {}

bool WifiService::is_online() const { return false; }
bool WifiService::is_connecting() const { return false; }
bool WifiService::is_provisioning() const { return false; }
ProvisioningTransport WifiService::current_transport() const {
  return ProvisioningTransport::BleOnly;
}
uint32_t WifiService::ip() const { return 0; }
int WifiService::rssi() const { return 0; }
WifiDisconnectReason WifiService::last_disconnect_reason() const {
  return WifiDisconnectReason::unknown;
}
bool WifiService::has_been_online() const { return false; }
uint32_t WifiService::next_deadline_ms() const { return 0; }
void WifiService::tick(uint32_t /*now*/) {}

// Private methods (never called in app tests but must link)
void WifiService::_install_wifi_callbacks() {}
void WifiService::_detach_wifi_callbacks() {}
void WifiService::_on_got_ip(uint32_t /*ip*/) {}
void WifiService::_on_disconnected(WifiDisconnectReason /*r*/) {}
void WifiService::_reset_deadline() {}
void WifiService::_arm_deadline(uint32_t /*window_ms*/) {}
void WifiService::_reset_online_latches() {}
bool WifiService::_post_wifi_disconnected(WifiDisconnectReason /*r*/) { return true; }

// ============================================================================
// AgClient stubs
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
// CloudService stubs
// ============================================================================

CloudService::CloudService(RtosQueueHandle event_queue, const Deps &deps, const Config &cfg)
    : _event_queue(event_queue), _client(deps.client), _wifi(deps.wifi), _ota(deps.ota), _cfg(cfg),
      _disable_cloud(cfg.disable_cloud), _config_fetch_enabled(cfg.config_fetch_enabled) {}

CloudService::~CloudService() = default;

bool CloudService::start() { return true; }
void CloudService::stop() {}
void CloudService::arm(bool /*fire_now*/) {}
void CloudService::disarm() {}
void CloudService::set_disable_cloud(bool disable) { _disable_cloud.store(disable); }
void CloudService::set_config_fetch_enabled(bool enabled) { _config_fetch_enabled.store(enabled); }
void CloudService::update_measures_snapshot(const MeasuresAGo & /*m*/) {}

void CloudService::_run() {}
void CloudService::_task_entry(void * /*arg*/) {}
uint32_t CloudService::_run_iteration(uint32_t /*now*/) { return 0; }
void CloudService::_wake() {}
void CloudService::_do_post(uint32_t /*now_ms*/) {}
void CloudService::_do_fetch(uint32_t /*now_ms*/) {}
MeasuresAGo CloudService::_snapshot_copy() { return _latest_snapshot; }

// ============================================================================
// OtaService stubs — GoApp only constructs it and passes it to the (stubbed)
// Orchestrator; no methods are driven here.  The by-value EspOtaImageWriter +
// OtaBleService members construct from their host shells (linked into the
// go_app test target).
// ============================================================================

OtaService::OtaService(AgBleServer &server, PowerService &power, const Config &cfg)
    : _server(server), _power(power), _config(cfg), _writer(), _ble_ota(_server, _writer) {}

bool OtaService::setup_ble() { return true; }
void OtaService::handle_disconnect() {}
bool OtaService::is_ble_active() const { return false; }
OtaStatus OtaService::run_ble() { return OtaStatus::Ok; }
void OtaService::discard_ble_start() {}
OtaStatus OtaService::check_wifi_update() const { return OtaStatus::UpToDate; }

OtaStatus OtaService::run_wifi_check(const std::function<void()> & /*on_download_started*/) {
  return OtaStatus::UpToDate;
}
void OtaService::teardown_ble() {}

// ============================================================================
// UIManager stubs
// ============================================================================

#include "go_ui.h"

UIManager::UIManager(const Config &config) { test_spy::ui_config = config; }

UIActionResult UIManager::handle_input(InputSource /*source*/, InputType /*type*/) { return {}; }

DisplayValues UIManager::build_values(const BuildContext & /*ctx*/) const { return {}; }

void UIManager::set_screen(Screen /*screen*/) {}
Screen UIManager::current_screen() const { return Screen::Home; }
bool UIManager::is_on_menu_screen() const { return false; }
void UIManager::show_snackbar(const char * /*text*/, bool /*persistent*/) {}
bool UIManager::clear_expired_snackbar(uint32_t /*now_ms*/) { return false; }
void UIManager::sync_settings(const GoSettings & /*settings*/) {}
void UIManager::apply_to_settings(GoSettings & /*settings*/) const {}
void UIManager::reset_to_home() {}
void UIManager::show_pairing_passkey(uint32_t /*passkey*/) {}
void UIManager::dismiss_pairing_passkey() {}
void UIManager::set_provisioning_transport(ProvisioningTransport /*t*/) {}
ProvisioningTransport UIManager::provisioning_transport() const {
  return ProvisioningTransport::BleOnly;
}
void UIManager::set_provisioning_ui_state(ProvisioningUiState /*s*/) {}
void UIManager::show_info(const char * /*text*/) {}

// ============================================================================
// Orchestrator stubs
// ============================================================================

Orchestrator::Orchestrator(RtosQueueHandle event_queue, const Services &services,
                           GoSettings settings, ConfigStore &config_store, const char *serial)
    : _event_queue(event_queue), _svc(services), _settings(settings), _config_store(config_store),
      _serial(serial) {
  test_spy::orchestrator_event_queue = event_queue;
  test_spy::orchestrator_local_api = &services.local_api;
  test_spy::orchestrator_local_api_system_info = services.local_api.get_system_info();
}

void Orchestrator::init(WakeCause cause, const BootHandoff &handoff) {
  test_spy::orchestrator_init_called = true;
  test_spy::orchestrator_wake_cause = cause;
  test_spy::orchestrator_handoff = handoff;
  test_spy::orchestrator_rtc_state = load_rtc_app_state();
}

void Orchestrator::run() { test_spy::orchestrator_run_called = true; }

// ============================================================================
// ULP stubs
// ============================================================================

void ulp_wdt_start() {}
void ulp_wdt_stop() {}

// ============================================================================
// Private stubs that must link
// ============================================================================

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

void GpsService::task_entry(void * /*arg*/) {}
void GpsService::run() {}
void GpsService::update_latest_fix(const GpsData & /*data*/) {}
void GpsService::post_fix_event() {}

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

bool StorageService::ensure_route_dir() const { return true; }

// Orchestrator private stubs (never called in GoApp tests)
void Orchestrator::dispatch(const Event & /*event*/) {}
void Orchestrator::on_sensor_data(const MeasuresAGo & /*data*/, MeasurementOrigin /*origin*/) {}
void Orchestrator::on_gps_fix(const GpsData & /*data*/) {}
void Orchestrator::on_input(const InputEventData & /*input*/) {}
void Orchestrator::on_co2_calibration_done(Co2CalibrationResult /*result*/) {}
void Orchestrator::on_ble_connected() {}
void Orchestrator::on_ble_disconnected() {}
void Orchestrator::on_ble_config_write() {}
void Orchestrator::on_ble_history_write() {}
void Orchestrator::on_ble_pairing_request(uint32_t /*passkey*/) {}
void Orchestrator::on_ble_auth_complete(bool /*success*/) {}
void Orchestrator::lock(bool) {}
void Orchestrator::unlock() {}
bool Orchestrator::start_tracking(uint16_t) { return true; }
void Orchestrator::stop_tracking(TrackingStopReason) {}
void Orchestrator::enter_manufacturing_mode() {}
void Orchestrator::apply_settings_change() {}
bool Orchestrator::clear_data() { return true; }
bool Orchestrator::factory_reset(bool /*preserve_corrections*/) { return true; }
void Orchestrator::save_tag(uint8_t /*tag_index*/, const char * /*tag_label*/) {}
void Orchestrator::shutdown(ShipModeRequest /*reason*/) {}
uint32_t Orchestrator::compute_queue_timeout_ms() const { return UINT32_MAX; }
void Orchestrator::check_timers() {}
void Orchestrator::on_bms_timer() {}
void Orchestrator::on_bms_status_timer() {}
void Orchestrator::on_inactivity_timeout() {}
void Orchestrator::reschedule_sensor_timer(const GoSettings & /*previous_settings*/) {}
bool Orchestrator::update_display() { return true; }
void Orchestrator::request_background_display_update(bool /*wait*/) {}
BuildContext Orchestrator::build_context() const {
  static Measures dummy_measures{};
  return BuildContext{.sensor_data = dummy_measures};
}
void Orchestrator::try_enter_sleep() {}
void Orchestrator::prepare_for_sleep(uint32_t /*sleep_duration_ms*/) {}
void Orchestrator::init_ble_if_available() {}
bool Orchestrator::is_gps_active() const { return false; }
void Orchestrator::deactivate_gps() {}
RtcAppState Orchestrator::snapshot_state() const { return RtcAppState{}; }

// ============================================================================
// LedService stubs
// ============================================================================

#include "led/go_led.h"

LedService::LedService(const Config & /*config*/) {}
LedService::~LedService() = default;

bool LedService::init(bool preserve_output) {
  test_spy::led_preserve_output = preserve_output;
  return true;
}
bool LedService::start() { return true; }

void LedService::back_solid(Rgb /*color*/) {}
void LedService::back_blink(Rgb /*color*/, uint32_t /*period_ms*/) {}
void LedService::back_breathe(Rgb /*color*/, uint32_t /*period_ms*/) {}
void LedService::back_fade_to(Rgb /*color*/, uint32_t /*duration_ms*/) {}
void LedService::back_chase(Rgb /*color*/, uint32_t /*step_ms*/) {}
void LedService::back_off() {}
void LedService::back_set_brightness(LedBrightness /*brightness*/) {}
void LedService::back_restore_brightness(LedBrightness /*brightness*/) {}
void LedService::back_play(const BackStep * /*steps*/, uint8_t /*count*/) {}
void LedService::back_animate(BackAnimation /*animation*/) { ++test_spy::led_animation_count; }
void LedService::back_update_aqi(float /*pm25_ugm3*/) {}
void LedService::back_update_co2(int /*ppm*/) {}
void LedService::back_clear_aqi() {}

void LedService::touch_flash(TouchPad /*pad*/) {}
void LedService::touch_set_all(bool /*on*/) {}
void LedService::touch_set_intensity(TouchLedIntensity /*intensity*/) {}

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
void BuzzerService::acknowledge_refresh() {}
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
  ++test_spy::synced_melody_count;
  return 0;
}

WifiStatus WifiManager::initialize() { return WifiStatus::Ok; }
bool WifiManager::has_saved_networks() const { return test_spy::wifi_has_saved_networks; }
uint8_t WifiManager::list_saved_networks(WifiSavedNetwork *out, uint8_t max) const {
  const auto &saved = test_spy::wake_wifi_saved_networks;
  for (size_t i = 0; i < saved.size() && i < max; ++i) {
    out[i] = saved[i];
  }
  return static_cast<uint8_t>(saved.size());
}
WifiStatus WifiManager::set_mode(WifiMode mode) {
  if (mode == WifiMode::Off) {
    ++test_spy::wake_wifi_stop_count;
    return test_spy::wake_wifi_stop_result;
  }
  return WifiStatus::Ok;
}
WifiStatus WifiManager::set_static_ip(const WifiStaticIpConfig &) { return WifiStatus::Ok; }
WifiStatus WifiManager::clear_static_ip() { return WifiStatus::Ok; }
WifiStatus WifiManager::set_power_save(WifiPowerSave) { return WifiStatus::Ok; }
WifiStatus WifiManager::start_scan(const WifiScanConfig &config) {
  ++test_spy::wake_wifi_scan_count;
  test_spy::wake_wifi_scan_config = config;
  return test_spy::wake_wifi_start_result;
}
void WifiManager::set_on_scan_complete(WifiScanCompleteCallback callback) {
  test_spy::wake_wifi_scan_callback = std::move(callback);
}
bool WifiManager::select_saved_network(const WifiScanEntry *, uint16_t, char (&ssid)[33]) const {
  std::strncpy(ssid, test_spy::wake_wifi_selected_ssid.c_str(), sizeof(ssid) - 1);
  return ssid[0] != '\0';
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

void BleService::handle_measurement_list(uint32_t) {}
void BleService::handle_measurement_start(uint32_t) {}
void BleService::handle_measurement_delete(uint32_t) {}

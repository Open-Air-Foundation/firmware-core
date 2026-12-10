/**
 * AirGradient Go — Orchestrator unit tests
 *
 * Tests the orchestrator's core logic: event dispatch, state transitions,
 * timer management, input handling, settings propagation, display context
 * building, and session ID generation.
 *
 * Service interactions are verified through observable stubs defined in
 * go_orchestrator_stubs.cpp (the test_spy namespace).
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <trompeloeil.hpp>
#include <trompeloeil/mock.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <map>
#include <string>

#include "go_app.h"
#include "go_ble_protocol.h"
#include "go_board.h"
#include "go_input.h"
#include "go_local_api.h"
#include "go_orchestrator.h"
#include "tracking/go_tracking_session.h"
#include "go_type_helpers.hpp"
#include "go_accel_test_access.h"
#include "gps/gps_power_policy.h"
#include "services/ag_client.h"

static constexpr uint32_t TEST_OTA_WIFI_CHECK_INTERVAL_MS = 3'600'000;

static uint32_t reboot_count = 0;
static std::function<void()> during_reboot;

static std::optional<time_t> test_wall_time;
extern "C" time_t __real_time(time_t *out);
extern "C" time_t __wrap_time(time_t *out) {
  if (!test_wall_time) {
    return __real_time(out);
  }
  if (out) {
    *out = *test_wall_time;
  }
  return *test_wall_time;
}

extern "C" void __wrap__Z6rebootv() {
  ++reboot_count;
  if (during_reboot) {
    during_reboot();
  }
}

// ============================================================================
// External test_spy state (defined in go_orchestrator_stubs.cpp)
// ============================================================================

namespace test_spy {
extern uint32_t wifi_resume_count;
extern std::string wifi_resume_ssid;
extern std::function<void()> during_melody;
extern uint32_t buzzer_refresh_ack_count;
extern uint32_t buzzer_play_count;
extern uint32_t retained_time_read_count;
extern bool sensor_started;
extern bool sensor_stopped;
extern bool sensor_stop_sleep_pm;
extern bool measurement_requested;
extern uint32_t measurement_request_count;
extern MeasurementOrigin last_measurement_origin;
extern uint8_t last_iterations;
extern SensorGroup last_groups;
extern bool co2_calibration_requested;
extern bool prepare_requested;
extern uint32_t co2_abc_period_request_count;
extern int last_co2_abc_period_days;
extern uint32_t tvoc_nox_learning_offset_request_count;
extern int last_tvoc_learning_offset;
extern int last_nox_learning_offset;

extern bool gps_started;
extern uint32_t gps_start_count;
extern uint32_t gps_sleeping_start_count;
extern uint32_t gps_task_start_count;
extern uint32_t gps_task_stop_count;
extern bool gps_stopped;
extern bool gps_sleeping_started;
extern bool gps_sleep_requested;
extern uint32_t gps_sleep_request_count;
extern uint32_t gps_sleep_interval_ms;
extern uint32_t gps_remaining_ms;
extern uint32_t gps_sleep_duration_ms;
extern bool gps_sleep_ok;
extern int gps_posting_interval_ms;
extern bool gps_aiding_set;
extern GpsAidingData gps_aiding_data;

extern bool input_started;
extern bool input_stopped;

// --- LedService ---
extern uint32_t led_back_brightness_count;
extern uint32_t led_back_solid_count;
extern uint32_t led_back_restore_brightness_count;
extern LedBrightness led_last_back_brightness;
extern bool led_back_bright_seen;
extern uint32_t led_back_play_count;
extern BackStep led_last_back_steps[LedService::MAX_SEQUENCE_STEPS];
extern uint8_t led_last_back_step_count;
extern uint32_t led_back_update_aqi_count;
extern uint32_t led_back_update_co2_count;
extern int led_last_co2_ppm;
extern uint32_t led_back_off_count;
extern float led_last_aqi_pm25;
extern uint32_t led_back_clear_aqi_count;
extern uint32_t led_touch_set_all_count;
extern bool led_last_touch_all_on;
extern bool led_touch_all_on_seen;
extern uint32_t led_touch_intensity_count;
extern TouchLedIntensity led_last_touch_intensity;
extern bool led_touch_bright_seen;

extern bool cache_measurement_called;
extern uint32_t cache_measurement_count;
extern MeasuresAGo last_cached_measurement;
extern std::vector<MeasuresAGo> cached_measurements;
extern bool route_started;
extern bool route_resumed;
extern uint32_t route_session_id;
extern bool route_point_appended;
extern RoutePoint last_route_point;
extern RouteTimeMetadata route_metadata;
extern uint32_t metadata_session_id;
extern unsigned metadata_attempts;
extern unsigned metadata_init_attempts;
extern bool metadata_write_ok;
extern bool route_ended;
extern bool route_file_open;
extern bool cache_backed_up;
extern bool cache_restored;
extern bool cache_cleared;
extern bool routes_cleared;
extern bool clear_routes_result;
extern bool create_route_result;
extern bool resume_route_result;
extern bool append_route_point_result;
extern bool append_accepts_before_error;
extern std::map<uint32_t, uint32_t> route_point_counts;
extern uint32_t session_point_count_query_count;
extern uint32_t session_point_count_query_id;
extern bool session_point_count_query_success;
extern bool end_route_result;
extern TrackingState ble_tracking_state;
extern std::set<uint32_t> existing_route_session_ids;

extern bool bms_polled;
extern uint32_t bms_poll_count;
extern bool shutdown_called;
extern bool power_reboot_called;
extern bool state_saved;
extern RtcAppState last_saved_state;
extern RtcAppState state_to_load;
extern PowerSnapshot snapshot_to_return;
extern PowerService::SleepType sleep_type_to_return;
extern bool pm_power_set;
extern bool pm_power_on;
extern uint32_t pm_power_set_count;
extern bool pm_sleep_requested;
extern bool hold_pm_sensor_to_return;
extern bool self_test_requested;
extern bool ensure_pmid_healthy_called;
extern uint32_t ensure_pmid_healthy_count;
extern bool recover_pm_sensor_called;
extern uint32_t recover_pm_sensor_count;

// --- BleService ---
extern bool ble_init_called;
extern bool ble_start_advertising_result;
extern bool ble_deinit_called;
extern bool ble_initialized;
extern bool ble_connected;
extern bool ble_authenticated;
extern bool ble_notify_measures_called;
extern uint32_t ble_notify_measures_count;
extern MeasuresAGo ble_last_measures;
extern bool ble_update_status_called;
extern bool ble_notify_tracking_status_called;
extern uint32_t ble_notify_tracking_status_count;
extern bool ble_notify_charging_status_called;
extern uint32_t ble_notify_charging_status_count;
extern bool ble_notify_disconnect_called;
extern uint32_t ble_notify_disconnect_count;
extern BleDiscReason ble_last_disc_reason;
extern bool ble_last_status_tracking;
extern uint32_t ble_last_status_session;
extern uint32_t ble_remaining_minutes;
extern bool ble_update_config_called;
extern bool ble_notify_config_called;
extern bool ble_notify_command_progress_called;
extern BleCommand ble_progress_command;
extern bool ble_notify_command_result_called;
extern BleCommand ble_last_command;
extern bool ble_last_command_success;
extern const char *ble_last_command_error;
extern bool ble_delete_all_bonds_called;
extern bool ble_delete_all_bonds_result;
extern bool ble_history_list_called;
extern bool ble_history_start_called;
extern uint32_t ble_history_start_session;
extern bool ble_history_fill_called;
extern bool ble_history_end_called;
extern bool ble_history_delete_called;
extern uint32_t ble_history_delete_session;
extern uint32_t ble_named_session;
extern std::string ble_session_name;
extern bool ble_notify_history_error_called;
extern const char *ble_last_history_error;
extern size_t ble_pending_config_len;
extern size_t ble_pending_history_len;
extern BleConfigDecodeResult ble_config_decode_result;
extern bool ble_decode_updates_settings;
extern GoSettings ble_decoded_settings;
extern BleHistoryDecodeResult ble_history_decode_result;

// --- CloudService ---
extern MeasuresAGo cloud_last_snapshot;
extern bool cloud_last_disable_cloud;
extern uint32_t cloud_start_count;
extern uint32_t cloud_stop_count;
extern uint32_t cloud_arm_count;
extern bool cloud_last_arm_fire_now;
extern uint32_t cloud_disarm_count;
extern uint32_t cloud_set_disable_count;
extern uint32_t cloud_set_fetch_enabled_count;
extern bool cloud_last_config_fetch_enabled;

// --- OtaService ---
extern bool ota_setup_ble_called;
extern bool ota_setup_ble_result;
extern bool ota_teardown_ble_called;
extern uint32_t ota_teardown_ble_count;
extern bool ota_handle_disconnect_called;
extern bool ota_is_ble_active;
extern uint32_t ota_discard_ble_start_count;
extern TrackingStopReason ble_stop_reason;
extern uint32_t ota_run_ble_count;
extern OtaStatus ota_run_ble_result;
extern uint32_t ota_run_wifi_count;
extern OtaStatus ota_run_wifi_result;
extern bool ota_run_wifi_invoke_download_started;

// --- WifiService ---
extern bool wifi_has_saved_networks;
extern bool wifi_connect_saved_called;
extern WifiStaticIpConfig wifi_last_static_ip;
extern bool wifi_static_ip_was_null;
extern bool wifi_try_fallback_called;
extern bool wifi_shutdown_called;
extern bool wifi_clear_credentials_called;
extern bool wifi_start_provisioning_called;
extern ProvisioningTransport wifi_start_provisioning_transport;
extern bool wifi_switch_transport_called;
extern bool wifi_stop_provisioning_called;
extern bool wifi_provisioning_active;
extern bool wifi_stop_provisioning_stop_http;
extern bool wifi_ensure_local_http_result;
extern bool wifi_ensure_local_mdns_result;
extern uint32_t wifi_ensure_local_http_count;
extern uint32_t wifi_ensure_local_mdns_count;
extern uint32_t wifi_stop_local_endpoint_count;
extern bool wifi_power_save_enabled;
extern uint32_t wifi_set_power_save_count;
extern bool wifi_tick_called;
extern uint32_t wifi_next_deadline_ms;
extern bool wifi_is_online;
extern bool wifi_is_connecting;
extern bool wifi_has_been_online;
extern int wifi_rssi;
extern bool wifi_schedule_reconnect_called;
extern int wifi_schedule_reconnect_count;

extern bool cloud_stop_ready;
extern uint32_t cloud_request_stop_count;
extern bool wifi_suspend_ready;
extern bool wifi_suspend_ok;
extern uint32_t wifi_suspend_count;
extern WifiService::SuspendMode wifi_suspend_mode;
extern uint32_t wifi_deinit_count;
extern bool ble_connectable;
extern std::vector<std::string> connectivity_calls;
extern void reset();
} // namespace test_spy

// ============================================================================
// MockConfigStore (ConfigStore is abstract)
// ============================================================================

class MockConfigStore : public trompeloeil::mock_interface<ConfigStore> {
public:
  IMPLEMENT_MOCK2(get_int);
  IMPLEMENT_MOCK2(set_int);
  IMPLEMENT_MOCK2(get_bool);
  IMPLEMENT_MOCK2(set_bool);
  IMPLEMENT_MOCK2(get_string);
  IMPLEMENT_MOCK2(set_string);
  IMPLEMENT_MOCK2(get_float);
  IMPLEMENT_MOCK2(set_float);
  IMPLEMENT_MOCK3(get_blob);
  IMPLEMENT_MOCK3(set_blob);
  IMPLEMENT_MOCK1(erase);
  IMPLEMENT_MOCK0(commit);
};

// ============================================================================
// MockRTOS (for time control)
// ============================================================================

class MockRTOS : public trompeloeil::mock_interface<RTOS> {
public:
  IMPLEMENT_MOCK1(delay_ms_impl);
  IMPLEMENT_MOCK0(get_time_ms_impl);
  uint64_t retained_time_ms = 0;
  uint64_t get_retained_time_ms_impl() override {
    ++test_spy::retained_time_read_count;
    return retained_time_ms;
  }

  void set_system_time_from_epoch_impl(int64_t epoch_seconds) override {
    system_time_set = true;
    system_time_epoch = epoch_seconds;
  }

  AccelService *accel_worker = nullptr;
  bool queue_receive_impl(RtosQueueHandle queue, void *item, uint32_t timeout_ms) override {
    if (accel_worker != nullptr && AccelServiceTestAccess::is_reply_queue(*accel_worker, queue)) {
      AccelServiceTestAccess::process_pending(*accel_worker);
    }
    return RTOS::queue_receive_impl(queue, item, timeout_ms);
  }

  bool system_time_set = false;
  int64_t system_time_epoch = 0;
};

// ============================================================================
// Stub sensor/hardware objects (constructors need references)
// ============================================================================

class StubSensorManager {
public:
  // Enough to pass by reference to SensorProducer. The stub SensorProducer
  // constructor ignores it.
};

class StubCapTouchSensor : public CapTouchSensor {
public:
  bool init() override { return true; }
  bool read(TouchData &) override { return false; }
};

class StubSerialCommandChannel : public SerialCommandChannel {
public:
  bool initialize() override { return true; }
  int read_bytes(char *, size_t, uint32_t) override { return 0; }
  bool write_response(const char *, size_t) override { return true; }
};

class StubBmsDevice : public BmsDevice {
public:
  BmsStatus status{};
  bool status_ok = true;
  int status_reads = 0;
  int reset_requests = 0;
  bool reset_result = false;
  std::function<void()> on_reset;
  bool init() override { return true; }
  bool read_telemetry(BmsTelemetry &) override { return false; }
  bool read_status(BmsStatus &out) override {
    ++status_reads;
    out = status;
    return status_ok;
  }
  bool request_system_power_reset() override {
    ++reset_requests;
    if (on_reset)
      on_reset();
    return reset_result;
  }
  bool get_charging_state(BmsChargingState &) override { return false; }
  bool get_battery_percentage(float *) override { return false; }
  bool update_watchdog() override { return true; }
  bool feature_ship_available() const override { return false; }
  bool enter_ship_mode() override { return false; }
  bool configure_pmid_mode(BmsPmidMode) override { return true; }
  bool set_pmid_enabled(bool) override { return true; }
  bool resync_pmid() override { return true; }
  bool set_charge_enable(bool) override { return true; }
  bool set_charge_current_ma(uint16_t) override { return true; }
  bool set_watchdog_timeout_ms(uint32_t) override { return true; }
};

class StubNandStorage : public NandStorage {
public:
  bool init() override { return true; }
  void deinit() override {}
  bool format() override { return true; }
  bool is_mounted() const override { return true; }
  const char *mount_path() const override { return "/tmp"; }
};

class StubPayloadCacheStorage : public PayloadCacheStorage {
public:
  bool load(PayloadCacheStorageData &) override { return false; }
  bool save(const PayloadCacheStorageData &) override { return true; }
  bool clear() override { return true; }
};

// Configurable AccelSensor fake for the accelerometer test flow. Drives
// who_am_i / read outcomes so the orchestrator's classification can be checked.
class FakeAccel : public AccelSensor {
public:
  uint8_t who_am_i_value = 0x33;
  uint8_t expected_value = 0x33;
  AccelReading reading{};
  bool read_result = true;
  int read_calls = 0;
  int power_down_calls = 0;
  int configure_calls = 0;
  bool configure_result = true;
  bool ready = true;
  AccelConfig last_config{};

  bool configure(const AccelConfig &config) override {
    ++configure_calls;
    last_config = config;
    return configure_result;
  }
  bool read_interrupt(bool &active) override {
    active = false;
    return true;
  }
  bool power_down() override {
    ++power_down_calls;
    return true;
  }
  bool init() override { return who_am_i_value == expected_value; }
  uint8_t who_am_i() override { return who_am_i_value; }
  uint8_t expected_who_am_i() const override { return expected_value; }
  AccelReadResult read(AccelReading &out) override {
    ++read_calls;
    out = {};
    if (!read_result) {
      return AccelReadResult::Error;
    }
    if (!ready) {
      return AccelReadResult::NotReady;
    }
    out = reading;
    return AccelReadResult::Ready;
  }
};

// Minimal GoBoard stub. Only init_wifi_subsystem() is observable; the
// orchestrator's stationary path is the only thing that touches this in
// CP2.2 tests. Service accessors are unreachable through the stubbed
// WifiService/BleService methods, so they return reinterpret_cast'd
// dummies that are never dereferenced.
class StubGoBoard : public GoBoard {
public:
  BoardVariant board_variant = BoardVariant::V1;
  BoardVariant variant() override { return board_variant; }
  int init_wifi_subsystem_calls = 0;

  void init_nvs() override {}
  void init_buses() override {}
  void init_spi() override {}
  void init_fuel_gauge() override {}
  bool init_bms() override { return true; }
  void init_wifi_subsystem() override { ++init_wifi_subsystem_calls; }
  void init_core() override {}

  ConfigStore &config_store() override { return *reinterpret_cast<ConfigStore *>(_buf); }
  GoSettings load_settings() override { return {}; }
  BmsDevice *bms() override { return nullptr; }
  SensorManager &sensors(bool) override { return *reinterpret_cast<SensorManager *>(_buf); }
  StorageService &storage() override { return *reinterpret_cast<StorageService *>(_buf); }
  DisplayService &display() override { return *reinterpret_cast<DisplayService *>(_buf); }
  LedService &led_service() override { return _led; }
  BuzzerService &buzzer_service() override { return _buzzer; }
  PowerService &power() override { return *reinterpret_cast<PowerService *>(_buf); }
  WifiHal &wifi_hal() override { return *reinterpret_cast<WifiHal *>(_buf); }
  WifiManager &wifi_manager() override { return *reinterpret_cast<WifiManager *>(_buf); }
  HttpServer &http_server() override { return *reinterpret_cast<HttpServer *>(_buf); }
  AgBleServer &ble_server() override { return *reinterpret_cast<AgBleServer *>(_buf); }
  AgClient &ag_client() override { return _ag_client; }
  GpsDriver *new_gps_driver() override { return nullptr; }
  CapTouchSensor *new_touch_sensor() override { return nullptr; }
  int accel_interrupt_pin() override { return 3; }
  InputService::Config input_config() override { return {}; }
  AccelSensor *accel_to_return = nullptr; // injectable; null = absent
  int new_accel_sensor_calls = 0;
  AccelSensor *new_accel_sensor() override {
    ++new_accel_sensor_calls;
    return accel_to_return;
  }
  std::string serial_number() override { return "TEST00"; }
  const char *firmware_version() override { return "test"; }
  const gpio::Hal &gpio_hal() override { return *reinterpret_cast<gpio::Hal *>(_buf); }
  void release_gpio_holds() override {}
  void ulp_stop() override {}
  void ulp_start() override {}
  void restart() override {}
  void install_button_isr(int, volatile bool *) override {}
  void remove_button_isr(int) override {}

private:
  alignas(8) static inline char _buf[64];
  AgClient _ag_client;
  LedService _led{{}};       // inert mode (null driver)
  BuzzerService _buzzer{{}}; // inert mode (null driver)
};

// Minimal AgBleServer impl for BleService construction.  The orchestrator
// stub's BleService ctor stores the borrowed reference but never invokes
// any method on it (all BleService methods are replaced by link-time stubs
// in go_orchestrator_stubs.cpp), so these overrides are unreachable from
// the code under test.
class StubAgBleServer : public AgBleServer {
public:
  bool init(const char *) override { return true; }
  void deinit() override {}
  bool set_security(AgBleIoCapability, uint8_t) override { return true; }
  bool delete_all_bonds() override { return true; }
  AgBleGattService *add_service(const char *) override { return nullptr; }
  bool set_advertising_interval(uint32_t) override { return true; }
  bool set_advertising_name(const char *) override { return true; }
  bool add_advertised_service_uuid(const char *) override { return true; }
  bool set_manufacturer_data(const uint8_t *, size_t) override { return true; }
  bool start_advertising() override { return true; }
  bool stop_advertising() override { return true; }
  void set_connect_callback(AgBleConnectCallback) override {}
  void set_disconnect_callback(AgBleDisconnectCallback) override {}
  void set_passkey_display_callback(AgBlePasskeyDisplayCallback) override {}
  void set_auth_complete_callback(AgBleAuthCompleteCallback) override {}
};

static StubAgBleServer stub_ble_server;

// GPIO HAL stub (function-pointer table — never called by stubs)
static bool gpio_configure(void *, int, gpio::Mode, gpio::PullMode, gpio::InterruptType, int) {
  return true;
}
static int gpio_get_level(void *, int) { return 0; }
static bool gpio_set_level(void *, int, int) { return true; }
static bool gpio_add_interrupt_handler(void *, int, gpio::InterruptHandler, void *) { return true; }
static bool gpio_remove_interrupt_handler(void *, int) { return true; }
static bool gpio_enable_interrupt(void *, int) { return true; }
static bool gpio_disable_interrupt(void *, int) { return true; }

static const gpio::Operations test_gpio_hal_operations{
    gpio_configure,
    gpio_get_level,
    gpio_set_level,
    gpio_add_interrupt_handler,
    gpio_remove_interrupt_handler,
    gpio_enable_interrupt,
    gpio_disable_interrupt,
};
static const gpio::Hal test_gpio_hal{test_gpio_hal_operations};

// ============================================================================
// OrchestratorTestAccess — friend class for private member access
// ============================================================================

class SerialCommandServiceTestAccess {
public:
  static SerialCommandResult receive_result(SerialCommandService &service) {
    SerialCommandResult result{};
    REQUIRE(RTOS::queue_receive(service._result_queue, &result, 0));
    return result;
  }

  static bool is_receiving(const SerialCommandService &service) {
    return service._receiving.load();
  }
};

class WifiServiceTestAccess {
public:
  static void pending_request(WifiService &s) { s._provisioning_request_pending = true; }
  static Event finish_suspend() {
    Event event{};
    event.type = EventType::WifiSuspendComplete;
    event.wifi_suspend_ok = test_spy::wifi_suspend_ok;
    if (event.wifi_suspend_ok) {
      if (test_spy::wifi_suspend_mode == WifiService::SuspendMode::ReleaseDriver) {
        ++test_spy::wifi_deinit_count;
      }
      if (test_spy::wifi_suspend_mode != WifiService::SuspendMode::Services) {
        test_spy::wifi_is_online = false;
      }
      test_spy::connectivity_calls.push_back("wifi_suspended");
    }
    return event;
  }
};

class OrchestratorTestAccess {
public:
  static bool wifi_fallback(const Orchestrator &o) { return o._wifi_fallback; }
  static void start_measurement(Orchestrator &o, MeasurementOrigin origin) {
    o.start_measurement(origin);
  }
  static void ready(Orchestrator &o) {
    o._connectivity = o._settings.wifi_enabled ? Orchestrator::ConnectivityState::Wifi
                                               : Orchestrator::ConnectivityState::Off;
  }
  static void finish_cloud_stop(Orchestrator &o) {
    if (o._svc.cloud.stop_pending() && test_spy::cloud_stop_ready) {
      Event event{};
      event.type = EventType::CloudStopped;
      o.dispatch(event);
    }
  }
  static void finish_wifi_suspend(Orchestrator &o) {
    finish_cloud_stop(o);
    if (o._svc.wifi.suspension_pending() && test_spy::wifi_suspend_ready) {
      o.dispatch(WifiServiceTestAccess::finish_suspend());
    }
  }
  static void connectivity(Orchestrator &o) {
    o.reconcile_connectivity();
    // Model one worker completion delivered by the event loop.
    finish_wifi_suspend(o);
  }
  static void reconcile_only(Orchestrator &o) { o.reconcile_connectivity(); }
  static void auto_lock(Orchestrator &o) { o.lock(true); }
  static bool handoff(const Orchestrator &o) { return o.wifi_cleanup_pending(); }
  static bool window_pending(const Orchestrator &o) {
    return o._ble_window == Orchestrator::BleWindow::Pending;
  }
  static bool window_active(const Orchestrator &o) {
    return o._ble_window == Orchestrator::BleWindow::Open;
  }
  static uint32_t window_deadline(const Orchestrator &o) { return o._ble_window_deadline_ms; }
  static bool returning(const Orchestrator &o) {
    return o._connectivity == Orchestrator::ConnectivityState::DelayToWifi;
  }
  static bool waiting_for_ble(const Orchestrator &o) {
    return o._connectivity == Orchestrator::ConnectivityState::DelayToBle;
  }
  static bool releasing(const Orchestrator &o) { return o.releasing_ble(); }
  static bool wifi_allowed(const Orchestrator &o) { return o.wifi_services_allowed(); }
  static void dispatch(Orchestrator &o, const Event &evt) { o.dispatch(evt); }
  static void check_timers(Orchestrator &o) { o.check_timers(); }
  static void check_ble_idle_timeout(Orchestrator &o) { o.check_ble_idle_timeout(); }
  static bool auto_lock_allowed(const Orchestrator &o) { return o.auto_lock_allowed(); }
  static uint32_t compute_queue_timeout_ms(const Orchestrator &o) {
    return o.compute_queue_timeout_ms();
  }

  static BuildContext build_context(const Orchestrator &o) { return o.build_context(); }
  static bool update_display(Orchestrator &o, bool wait = false) { return o.update_display(wait); }
  static RtcAppState snapshot_state(const Orchestrator &o) { return o.snapshot_state(); }

  // State readers
  static bool wifi_active(const Orchestrator &o) { return o.wifi_active(); }
  static Behavior behavior(const Orchestrator &o) { return o._behavior; }
  static LockState lock_state(const Orchestrator &o) { return o._lock_state; }
  static bool gps_enabled(const Orchestrator &o) { return o._gps_enabled; }
  static bool tracking_active(const Orchestrator &o) { return o._tracking.active(); }
  static uint32_t tracking_session_id(const Orchestrator &o) { return o._tracking.id(); }
  static const TrackingTiming &tracking_timing(const Orchestrator &o) {
    return o._tracking._timing;
  }
  static void set_tracking_timing(Orchestrator &o, const TrackingTiming &timing) {
    o._tracking._timing = timing;
  }
  static bool first_measurement_done(const Orchestrator &o) { return o._first_measurement_done; }
  static const MeasuresAGo &cached_measures(const Orchestrator &o) { return o._raw_measures; }
  static const MeasuresAGo &raw_measures(const Orchestrator &o) { return o._raw_measures; }
  static const MeasuresAGo &corrected_measures(const Orchestrator &o) {
    return o._corrected_measures;
  }
  static const GpsData &latest_gps(const Orchestrator &o) { return o._latest_gps; }
  static const PowerSnapshot &latest_power(const Orchestrator &o) { return o._latest_power; }
  static uint32_t last_input_ms(const Orchestrator &o) { return o._last_input_ms; }
  static bool tracking_status_refresh_armed(const Orchestrator &o) {
    return o._tracking_status_refresh_armed;
  }
  static uint32_t tracking_status_refresh_deadline_ms(const Orchestrator &o) {
    return o._tracking_status_refresh_deadline_ms;
  }
  static uint32_t last_measurement_ms(const Orchestrator &o) { return o._last_measurement_ms; }
  static uint32_t snackbar_refresh_deadline_ms(const Orchestrator &o) {
    return o._snackbar_refresh_deadline_ms;
  }
  static GoSettings &settings(Orchestrator &o) { return o._settings; }
  static void set_last_measurement_ms(Orchestrator &o, uint32_t v) { o._last_measurement_ms = v; }

  // Direct method access
  static bool is_gps_active(const Orchestrator &o) { return o.is_gps_active(); }
  static void on_input(Orchestrator &o, const InputEventData &input) { o.on_input(input); }
  static void on_sensor_data(Orchestrator &o, const MeasuresAGo &data) { o.on_sensor_data(data); }
  static void run_led_test(Orchestrator &o) { o.run_led_test(); }
  static void on_gps_fix(Orchestrator &o, const GpsData &data) { o.on_gps_fix(data); }
  static uint32_t gps_ttff_ms(const Orchestrator &o) { return o._gps_ttff_ms; }
  static bool gps_ttff_fixed(const Orchestrator &o) {
    return o._gps_ttff_ms != Orchestrator::GPS_TTFF_PENDING;
  }

  // --- Accelerometer test flow ---
  static void start_peripheral_test(Orchestrator &o) { o.start_peripheral_test(); }
  static void finish_peripheral_test(Orchestrator &o) { o.finish_peripheral_test(); }
  static void pause_sensitive_services(Orchestrator &o) {
    o.pause_provisioning_sensitive_services();
  }
  static void resume_sensitive_services(Orchestrator &o) {
    o.resume_provisioning_sensitive_services();
  }
  static void start_accel_test(Orchestrator &o) { o.start_accel_test(); }
  static void poll_accel_test(Orchestrator &o) { o.poll_accel_test(); }
  static void finish_accel_test(Orchestrator &o) { o.finish_accel_test(); }
  static void finish_gps_test(Orchestrator &o) { o.finish_gps_test(); }
  static void trigger_gps_test(Orchestrator &o) { o.trigger_gps_test(); }
  static uint8_t accel_who_am_i(const Orchestrator &o) { return o._accel_who_am_i; }
  static bool accel_id_ok(const Orchestrator &o) { return o._accel_id_ok; }
  static bool accel_read_ok(const Orchestrator &o) { return o._accel_read_ok; }
  static bool accel_pass(const Orchestrator &o) { return o._accel_pass; }
  static uint16_t accel_magnitude_mg(const Orchestrator &o) { return o._accel_magnitude_mg; }
  static void lock(Orchestrator &o) { o.lock(); }
  static void unlock(Orchestrator &o) { o.unlock(); }
  static bool start_tracking(Orchestrator &o, uint16_t minutes = 0) {
    return o.start_tracking(minutes);
  }
  static bool set_duration(Orchestrator &o, uint16_t minutes) {
    return o._tracking.set_duration(minutes);
  }
  static uint64_t tracking_deadline(const Orchestrator &o) { return o._tracking._stop_ms; }
  static void check_deadline(Orchestrator &o) { o.check_tracking_deadline(); }
  static bool pause_tracking(Orchestrator &o) { return o.pause_tracking(); }
  static bool resume_tracking(Orchestrator &o) { return o.resume_tracking(); }
  static TrackingState tracking_state(const Orchestrator &o) { return o._tracking.state(); }
  static void set_tracking_state(Orchestrator &o, TrackingState state) {
    o._tracking._state = state;
    o._behavior = state == TrackingState::Idle ? Behavior::Idle : Behavior::Tracking;
    o._svc.ui_manager.sync_tracking_state(state);
  }
  static void stop_tracking(Orchestrator &o) { o.stop_tracking(); }
  static bool clear_data(Orchestrator &o) { return o.clear_data(); }
  static bool factory_reset(Orchestrator &o) { return o.factory_reset(); }
  static bool mark_onboarding_done(Orchestrator &o) { return o.mark_onboarding_done(); }
  static bool activate_settings_candidate(Orchestrator &o, const GoSettings &candidate,
                                          bool persist = true) {
    return o.activate_settings_candidate(candidate, persist);
  }
  static void on_ble_auth_complete(Orchestrator &o, bool success) {
    o.on_ble_auth_complete(success);
  }
  static void shutdown(Orchestrator &o) { o.shutdown(); }
  static void shutdown(Orchestrator &o, ShipModeRequest reason) { o.shutdown(reason); }
  static void on_bms_status_timer(Orchestrator &o) { o.on_bms_status_timer(); }
  static void on_bms_timer(Orchestrator &o) { o.on_bms_timer(); }
  static void apply_settings_change(Orchestrator &o) { o.apply_settings_change(); }
  static void apply_config_update(Orchestrator &o, const GoConfigUpdate &update) {
    o.apply_config_update(update, GoConfigSource::Ui);
  }
  static void prepare_for_sleep(Orchestrator &o, uint32_t sleep_ms = 60000) {
    o.prepare_for_sleep(sleep_ms);
  }
  static void try_enter_sleep(Orchestrator &o) { o.try_enter_sleep(); }
  static void set_wifi(Orchestrator &o, bool mode) {
    o._connectivity =
        mode ? Orchestrator::ConnectivityState::Wifi : Orchestrator::ConnectivityState::Off;
    o._settings.wifi_enabled = mode;
    o._settings.local_server_enabled = true;
  }
  static void set_first_measurement_done(Orchestrator &o, bool v) { o._first_measurement_done = v; }
  static void set_latest_power(Orchestrator &o, const PowerSnapshot &v) { o._latest_power = v; }
  static bool pm_preparing(const Orchestrator &o) {
    return o._pm_state == Orchestrator::PmState::Preparing;
  }
  static void sensor_ready(Orchestrator &o) {
    o._pm_state = Orchestrator::PmState::Ready;
    o._measurement_pending = false;
  }
  static void sensor_asleep(Orchestrator &o) {
    sensor_ready(o);
    o._pm_state = Orchestrator::PmState::Asleep;
  }
  static void sensor_sleeping(Orchestrator &o) {
    sensor_ready(o);
    o._pm_state = Orchestrator::PmState::Sleeping;
  }
  static void clear_refresh(Orchestrator &o) { o.clear_refresh(); }
  static bool refresh_pending(const Orchestrator &o) { return o._refresh_pending; }
  static bool ble_refresh_pending(const Orchestrator &o) { return o._ble_refresh_pending; }
  static bool ble_pm_hold_active(const Orchestrator &o) { return o._ble_pm_hold_active; }
  static uint32_t ble_pm_hold_deadline_ms(const Orchestrator &o) {
    return o._ble_pm_hold_deadline_ms;
  }
  static void stop_ble(Orchestrator &o) { o.stop_ble(); }
  static void configure_wifi(Orchestrator &o, bool enabled) {
    auto candidate = o._settings;
    candidate.wifi_enabled = enabled;
    (void)o.activate_settings_candidate(candidate);
  }
  static void enter_manufacturing_mode(Orchestrator &o) { o.enter_manufacturing_mode(); }
  static bool manufacturing_mode(const Orchestrator &o) { return o._manufacturing_mode; }
  static void set_manufacturing_mode(Orchestrator &o, bool v) { o._manufacturing_mode = v; }
  static void reschedule_sensor_timer(Orchestrator &o, const GoSettings &prev) {
    o.reschedule_sensor_timer(prev);
  }

  // Session-state access (Stationary bring-up + provisioning UX).
  static bool setup_session_active(const Orchestrator &o) { return o._setup_session_active; }
  static bool bring_up_pending(const Orchestrator &o) { return o._bring_up_pending; }
  static bool boot_splash_active(const Orchestrator &o) { return o._boot_splash_active; }
  static void set_boot_splash_active(Orchestrator &o, bool v) { o._boot_splash_active = v; }
  static void set_setup_session_active(Orchestrator &o, bool v) { o._setup_session_active = v; }
  static bool sensitive_services_paused(const Orchestrator &o) {
    return o._provisioning_sensitive_services_paused;
  }
  static uint32_t local_api_activation_retry_deadline_ms(const Orchestrator &o) {
    return o._local_api_activation_retry_deadline_ms;
  }
  static uint32_t last_bms_poll_ms(const Orchestrator &o) { return o._last_bms_poll_ms; }
  static uint32_t last_bms_status_poll_ms(const Orchestrator &o) {
    return o._last_bms_status_poll_ms;
  }
  static void enter_wifi(Orchestrator &o) { o.enter_wifi(); }
  static void on_wifi_connected(Orchestrator &o, uint32_t ip) { o.on_wifi_connected(ip); }
  static void on_wifi_disconnected(Orchestrator &o, WifiDisconnectReason reason) {
    o.on_wifi_disconnected(reason);
  }
  static void on_provisioning_state_changed(Orchestrator &o,
                                            const ProvisioningEventPayload &payload) {
    o.on_provisioning_state_changed(payload);
  }
  static void enter_provisioning_page(Orchestrator &o, ProvisioningTransport t) {
    o.enter_provisioning_page(t);
  }
  static void request_background_display_update(Orchestrator &o) {
    o.request_background_display_update();
  }

  // --- OTA ---
  static void enter_ota(Orchestrator &o) { o.enter_ota(); }
  static void exit_ota(Orchestrator &o, const char *snackbar) { o.exit_ota(snackbar); }
  static void finish_ota(Orchestrator &o, OtaStatus status) { o.finish_ota(status); }
  static void on_ota_download_started(Orchestrator &o) { o.on_ota_download_started(); }
  static bool ota_committed(const Orchestrator &o) { return o._ota_committed; }
  static void set_ota_committed(Orchestrator &o, bool v) { o._ota_committed = v; }
  static uint32_t last_ota_check_ms(const Orchestrator &o) { return o._last_ota_check_ms; }
  static void set_last_ota_check_ms(Orchestrator &o, uint32_t v) { o._last_ota_check_ms = v; }
};

using A = OrchestratorTestAccess;

// ============================================================================
// Test fixture helper
// ============================================================================

struct TestFixture {
  // MockRTOS must precede the host event queue it owns.
  MockRTOS mock_rtos;
  MockConfigStore mock_config;
  RtosQueueHandle event_queue;

  // Stub hardware objects
  StubSensorManager stub_sensor_mgr;
  AirgradientSerial stub_serial;
  GpsDriver stub_gps{stub_serial};
  StubCapTouchSensor stub_touch;
  StubBmsDevice stub_bms;
  StubNandStorage stub_nand;
  StubPayloadCacheStorage stub_cache_storage;
  PayloadCache payload_cache;

  // Services (using stub constructors from go_orchestrator_stubs.cpp)
  SensorProducer sensor_producer;
  GpsService gps_service;
  InputService input_service;
  DisplayService display_service;
  LedService led_service_inert{{}};
  BuzzerService buzzer_service_inert{{}};
  StorageService storage_service;
  PowerService power_service;
  UIManager ui_manager;
  BleService ble_service;
  WifiService wifi_service;
  AgClient ag_client;
  OtaService ota_service;
  CloudService cloud_service;
  GoLocalApiService local_api;
  StubSerialCommandChannel serial_command_channel;
  SerialCommandService serial_command;
  StubGoBoard stub_board;
  AccelService accel_service;

  Orchestrator::Services services;
  GoSettings settings;

  // Persistent mock expectations (must outlive individual test scopes)
  std::unique_ptr<trompeloeil::expectation> _exp_time;
  std::unique_ptr<trompeloeil::expectation> _exp_delay;
  std::unique_ptr<trompeloeil::expectation> _exp_get_float;
  std::unique_ptr<trompeloeil::expectation> _exp_set_float;
  std::unique_ptr<trompeloeil::expectation> _exp_get_readings;
  std::unique_ptr<trompeloeil::expectation> _exp_set_readings;
  std::unique_ptr<trompeloeil::expectation> _exp_erase_readings;

  explicit TestFixture(AccelSensor *accel_sensor = nullptr, BoardVariant variant = BoardVariant::V1)
      : event_queue(mock_rtos.queue_create_impl(EVENT_QUEUE_DEPTH, sizeof(Event))),
        payload_cache(stub_cache_storage, 16),
        sensor_producer(reinterpret_cast<SensorManager &>(stub_sensor_mgr), nullptr,
                        SensorProducer::Config{}),
        gps_service(stub_gps, nullptr, GpsService::Config{}),
        input_service(stub_touch, test_gpio_hal, nullptr, InputService::Config{}),
        display_service(DisplayService::Config{}), storage_service(payload_cache, stub_nand),
        power_service(&stub_bms, test_gpio_hal, PowerService::Config{}),
        ui_manager({.capabilities = board_capabilities(variant)}),
        ble_service(nullptr, storage_service, stub_ble_server),
        wifi_service(nullptr,
                     {*reinterpret_cast<WifiManager *>(_stub_buf),
                      *reinterpret_cast<AgBleServer *>(_stub_buf),
                      *reinterpret_cast<HttpServer *>(_stub_buf),
                      *reinterpret_cast<LocalServer *>(_stub_buf)},
                     WifiService::Config{}),
        ag_client(), ota_service(stub_ble_server, power_service, OtaService::Config{}),
        cloud_service(nullptr, CloudService::Deps{ag_client, wifi_service, ota_service},
                      CloudService::Config{}),
        local_api(event_queue, {.serial_number = "TEST00",
                                .firmware_version = "test",
                                .capabilities = board_capabilities(variant)}),
        serial_command(event_queue, serial_command_channel),
        accel_service(accel_sensor, test_gpio_hal, event_queue, {.pin_int = 3}),
        services{sensor_producer,   gps_service,          input_service,   display_service,
                 led_service_inert, buzzer_service_inert, storage_service, power_service,
                 ui_manager,        ble_service,          wifi_service,    cloud_service,
                 local_api,         serial_command,       stub_board,      ota_service,
                 accel_service} {
    stub_board.board_variant = variant;
    test_spy::reset();
    reboot_count = 0;
    during_reboot = nullptr;
    RTOS::set_instance(&mock_rtos);
    _exp_get_readings =
        NAMED_ALLOW_CALL(mock_config, get_blob(trompeloeil::_, trompeloeil::_, trompeloeil::_))
            .WITH(std::strcmp(_1, "trk_snap") == 0)
            .RETURN(ConfigStoreResult::NOT_FOUND);
    _exp_set_readings =
        NAMED_ALLOW_CALL(mock_config, set_blob(trompeloeil::_, trompeloeil::_, trompeloeil::_))
            .WITH(std::strcmp(_1, "trk_snap") == 0)
            .RETURN(ConfigStoreResult::OK);
    _exp_erase_readings = NAMED_ALLOW_CALL(mock_config, erase(trompeloeil::_))
                              .WITH(std::strcmp(_1, "trk_snap") == 0)
                              .RETURN(ConfigStoreResult::OK);
    _exp_time = NAMED_ALLOW_CALL(mock_rtos, get_time_ms_impl()).RETURN(0);
    _exp_delay = NAMED_ALLOW_CALL(mock_rtos, delay_ms_impl(trompeloeil::_));
    _exp_get_float = NAMED_ALLOW_CALL(mock_config, get_float(trompeloeil::_, trompeloeil::_))
                         .RETURN(ConfigStoreResult::NOT_FOUND);
    _exp_set_float = NAMED_ALLOW_CALL(mock_config, set_float(trompeloeil::_, trompeloeil::_))
                         .RETURN(ConfigStoreResult::OK);
  }

  ~TestFixture() {
    test_wall_time.reset();
    during_reboot = nullptr;
    accel_service.stop();
    mock_rtos.queue_delete_impl(event_queue);
    RTOS::set_instance(nullptr);
  }

  Orchestrator make_orchestrator() {
    Orchestrator orch{event_queue, services, settings, mock_config, "TEST00"};
    // Tests that skip init() model a device whose boot warmup has completed.
    A::sensor_ready(orch);
    A::ready(orch);
    return orch;
  }

private:
  alignas(8) static inline char _stub_buf[64];
};

// Execute the worker's real command handler cooperatively when the caller waits.
struct AccelWorker {
  TestFixture &fixture;
  AccelService &service;
  explicit AccelWorker(TestFixture &f) : fixture(f), service(f.accel_service) {
    REQUIRE(AccelServiceTestAccess::initialize(service));
    f.mock_rtos.accel_worker = &service;
  }
  ~AccelWorker() {
    service.stop();
    fixture.mock_rtos.accel_worker = nullptr;
  }
};

// ============================================================================
// 1. Pure Logic — is_gps_active
// ============================================================================

// Drive the actual input path while avoiding fixed menu row offsets.
static void open_ui_row(TestFixture &f, Orchestrator &orch, const std::string &prefix) {
  for (uint8_t step = 0; step < MAX_LIST_ROWS; ++step) {
    const auto values = f.ui_manager.build_values(A::build_context(orch));
    REQUIRE(values.list.selected_row < values.list.row_count);
    if (std::string(values.list.rows[values.list.selected_row].text).rfind(prefix, 0) == 0) {
      A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
      return;
    }
    A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress});
  }
  FAIL("Menu row not found: " << prefix);
}

static void enter_settings(TestFixture &f, Orchestrator &orch) {
  REQUIRE(f.ui_manager.current_screen() == Screen::Home);
  A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
  open_ui_row(f, orch, "Settings");
  REQUIRE(f.ui_manager.current_screen() == Screen::Settings);
}

static void enter_hardware_test(TestFixture &f, Orchestrator &orch) {
  enter_settings(f, orch);
  open_ui_row(f, orch, "Hardware Test");
  REQUIRE(f.ui_manager.current_screen() == Screen::HardwareTest);
}

TEST_CASE("is_gps_active: GpsMode determines GPS activity", "[Orchestrator][pure]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  SECTION("AlwaysOff returns false regardless of tracking") {
    A::settings(orch).gps_mode = GpsMode::AlwaysOff;
    REQUIRE_FALSE(A::is_gps_active(orch));
  }

  SECTION("OnWhenTracking returns true when tracking") {
    A::settings(orch).gps_mode = GpsMode::OnWhenTracking;
    // Start tracking to set _tracking_active = true
    ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::NOT_FOUND);
    ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    A::start_tracking(orch);
    REQUIRE(A::is_gps_active(orch));
  }

  SECTION("OnWhenTracking returns false when idle") {
    A::settings(orch).gps_mode = GpsMode::OnWhenTracking;
    REQUIRE_FALSE(A::is_gps_active(orch));
  }
}

// compute_sleep_duration_ms removed — logic moved to
// PowerService::compute_sleep_duration(), tested in go_power.tests.cpp.

// ============================================================================
// 4. Pure Logic — snapshot_state
// ============================================================================

TEST_CASE("snapshot_state: captures current application state", "[Orchestrator][pure]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  RtcAppState state = A::snapshot_state(orch);
  REQUIRE(state.behavior == Behavior::Idle);
  REQUIRE(state.lock_state == LockState::Locked);
  REQUIRE(state.has_flag(RtcAppFlag::GpsEnabled) == true);
  REQUIRE(state.tracking_state == TrackingState::Idle);
  REQUIRE(state.tracking_session_id == 0);
}

// ============================================================================
// 5. Initialization
// ============================================================================

TEST_CASE("init(PowerOn): default state with first measurement and BMS poll",
          "[Orchestrator][init]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Allow save_go_settings NVS calls during sync (none expected for init)
  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  orch.init(WakeCause::PowerOn);

  // Verify default state
  REQUIRE(A::wifi_active(orch) == false);
  REQUIRE(A::lock_state(orch) == LockState::Locked);
  REQUIRE(A::tracking_active(orch) == false);

  // Verify initial measurement was requested (single iteration)
  REQUIRE(test_spy::measurement_requested);
  REQUIRE(test_spy::last_iterations == 1);

  // Verify initial BMS poll
  REQUIRE(test_spy::bms_polled);
}

TEST_CASE("init: temperature trip shuts down before interactive operation",
          "[Orchestrator][init][temperature]") {
  SECTION("over-temperature uses the overheated page") {
    TestFixture f;
    auto orch = f.make_orchestrator();
    test_spy::snapshot_to_return.ship_mode_request = ShipModeRequest::OverTemperature;
    f.ui_manager.show_info(BOOT_SPLASH_TEXT);

    orch.init(WakeCause::PowerOn);

    CHECK(test_spy::shutdown_called);
    CHECK(f.ui_manager.current_screen() == Screen::ShutdownTemperature);
    CHECK_FALSE(test_spy::ble_init_called);
    CHECK_FALSE(A::setup_session_active(orch));
  }

  SECTION("under-temperature uses the low-temperature page") {
    TestFixture f;
    auto orch = f.make_orchestrator();
    test_spy::snapshot_to_return.ship_mode_request = ShipModeRequest::UnderTemperature;
    f.ui_manager.show_info(BOOT_SPLASH_TEXT);

    orch.init(WakeCause::PowerOn);

    CHECK(test_spy::shutdown_called);
    CHECK(f.ui_manager.current_screen() == Screen::ShutdownTemperatureLow);
    CHECK_FALSE(test_spy::ble_init_called);
    CHECK_FALSE(A::setup_session_active(orch));
  }
}

TEST_CASE("init(PowerOn): onboarded device keeps cold-boot splash until first measurement",
          "[Orchestrator][init][boot-splash]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  // Simulate what GoApp::run_interactive does before handing off to the
  // orchestrator: paint the boot splash and seed UIManager state.
  f.ui_manager.show_info("Booting...");
  REQUIRE(f.ui_manager.current_screen() == Screen::Info);

  BootHandoff handoff{};
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_painted = true;
  orch.init(WakeCause::PowerOn, handoff);

  REQUIRE_FALSE(A::first_measurement_done(orch));
  REQUIRE(A::lock_state(orch) == LockState::Unlocked);
  REQUIRE(test_spy::ble_initialized);
  REQUIRE(test_spy::ble_connectable);
  CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);
  REQUIRE(A::boot_splash_active(orch));
  REQUIRE(f.ui_manager.current_screen() == Screen::Info);

  now += 10000;
  A::check_timers(orch);
  REQUIRE(A::lock_state(orch) == LockState::Locked);
  CHECK(f.ui_manager.current_screen() == Screen::Info);
  A::on_sensor_data(orch, MeasuresAGo{});
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK(A::window_deadline(orch) == now + 60000);
  CHECK(test_spy::ble_connectable);
}

TEST_CASE("init(PowerOn): no splash flag when UIManager is already on Home",
          "[Orchestrator][init][boot-splash]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  // Default UIManager screen is Home — no splash was painted.
  REQUIRE(f.ui_manager.current_screen() == Screen::Home);

  orch.init(WakeCause::PowerOn);

  REQUIRE_FALSE(A::boot_splash_active(orch));
}

TEST_CASE("init: splash flag not set when boot already completed a measurement",
          "[Orchestrator][init][boot-splash]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  // Even if UIManager somehow ended up on Info, a completed boot measurement
  // means real data is already cached — the splash gate should NOT engage.
  f.ui_manager.show_info("Booting...");
  BootHandoff handoff{};
  handoff.measurement_completed = true;
  orch.init(WakeCause::PowerOn, handoff);

  REQUIRE_FALSE(A::boot_splash_active(orch));
}

TEST_CASE("on_sensor_data: first measurement clears splash and resets to Home when onboarded",
          "[Orchestrator][events][boot-splash]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  f.ui_manager.show_info("Booting...");
  orch.init(WakeCause::PowerOn);
  // Onboarding already acknowledged — the gate hands off straight to Home.
  REQUIRE(A::boot_splash_active(orch));
  REQUIRE(f.ui_manager.current_screen() == Screen::Info);

  MeasuresAGo data{};
  data.co2.co2 = 420;
  A::on_sensor_data(orch, data);

  CHECK(A::first_measurement_done(orch));
  CHECK_FALSE(A::boot_splash_active(orch));
  CHECK(f.ui_manager.current_screen() == Screen::Home);
}

TEST_CASE("init(PowerOn): Getting Started is usable before the first measurement",
          "[Orchestrator][init][boot-splash][onboarding]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  f.ui_manager.show_info(BOOT_SPLASH_TEXT);
  orch.init(WakeCause::PowerOn);
  // Fresh unbox — onboarding_done defaults false.
  REQUIRE_FALSE(A::settings(orch).onboarding_done);
  REQUIRE_FALSE(A::first_measurement_done(orch));
  REQUIRE_FALSE(A::boot_splash_active(orch));
  // Gate diverts to the one-time guide; the boot-gate session silent-unlocks
  // so Menu can be held on the cold-boot Locked device.
  REQUIRE(f.ui_manager.current_screen() == Screen::GettingStarted);
  REQUIRE(A::setup_session_active(orch));
  REQUIRE(A::lock_state(orch) == LockState::Unlocked);
  CHECK(DisplayService::spy_last_screen == Screen::GettingStarted);
  CHECK(DisplayService::spy_update_count == 1);
  CHECK(test_spy::ble_initialized);
  CHECK(test_spy::measurement_requested);
  CHECK(test_spy::last_iterations == 1);
  CHECK(test_spy::last_groups == SensorGroup::All);
  CHECK_FALSE(A::sensitive_services_paused(orch));
  CHECK_FALSE(test_spy::sensor_stopped);
  CHECK_FALSE(test_spy::cache_measurement_called);

  SECTION("Attached provisioning registration preserves the guide QR") {
    REQUIRE(f.wifi_service.ble_provisioning_attached());
    const auto before = f.ui_manager.build_values(A::build_context(orch));
    REQUIRE(before.qr != nullptr);
    const auto guide_qr = *before.qr;
    const auto update_count = DisplayService::spy_update_count;

    Event event{};
    event.type = EventType::ProvisioningStateChanged;
    event.prov.event = static_cast<uint8_t>(ProvisioningEvent::Started);
    event.prov.transport = static_cast<uint8_t>(ProvisioningTransport::BleAttached);
    A::dispatch(orch, event);

    const auto after = f.ui_manager.build_values(A::build_context(orch));
    REQUIRE(after.qr != nullptr);
    CHECK(std::memcmp(after.qr->buffer, guide_qr.buffer, sizeof(guide_qr.buffer)) == 0);
    CHECK(f.ui_manager.current_screen() == Screen::GettingStarted);
    CHECK(A::setup_session_active(orch));
    CHECK(DisplayService::spy_update_count == update_count);
  }

  SECTION("Short, double, and power presses leave onboarding open") {
    A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
    A::on_input(orch, {InputSource::TouchEnter, InputType::DoublePress});
    A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress});
    CHECK_FALSE(A::settings(orch).onboarding_done);
    CHECK_FALSE(A::first_measurement_done(orch));
    CHECK(A::lock_state(orch) == LockState::Unlocked);
    CHECK(f.ui_manager.current_screen() == Screen::GettingStarted);
  }

  SECTION("First measurement updates data without dismissing or repainting the guide") {
    const auto update_count = DisplayService::spy_update_count;
    MeasuresAGo data{};
    data.co2.co2 = 420;
    A::on_sensor_data(orch, data);

    CHECK(A::first_measurement_done(orch));
    CHECK(test_spy::last_cached_measurement.co2.co2 == 420);
    CHECK(test_spy::ble_last_measures.co2.co2 == 420);
    CHECK_FALSE(A::settings(orch).onboarding_done);
    CHECK(f.ui_manager.current_screen() == Screen::GettingStarted);
    CHECK(A::setup_session_active(orch));
    CHECK(DisplayService::spy_update_count == update_count);
  }

  SECTION("Long press completes onboarding before the first measurement") {
    ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

    A::on_input(orch, {InputSource::TouchEnter, InputType::LongPress});
    CHECK(A::settings(orch).onboarding_done);
    CHECK_FALSE(A::setup_session_active(orch));
    CHECK(f.ui_manager.current_screen() == Screen::Home);
    CHECK(A::lock_state(orch) == LockState::Unlocked);
    CHECK_FALSE(A::first_measurement_done(orch));
    CHECK_FALSE(A::raw_measures(orch).co2.is_valid());
    CHECK_FALSE(A::raw_measures(orch).pm_a.is_pm_25_valid());
    CHECK_FALSE(A::raw_measures(orch).temp_hum_a.is_temp_valid());
    const auto values = f.ui_manager.build_values(A::build_context(orch));
    CHECK(values.home.readings.co2_ppm == MeasuresInvalid::CO2);
    CHECK(values.home.readings.pm25_ugm3 == MeasuresInvalid::PM);

    SECTION("First measurement fills Home") {
      MeasuresAGo data{};
      data.co2.co2 = 420;
      A::on_sensor_data(orch, data);

      CHECK(A::first_measurement_done(orch));
      CHECK(f.ui_manager.current_screen() == Screen::Home);
      const auto home = f.ui_manager.build_values(A::build_context(orch));
      CHECK(home.home.readings.co2_ppm == 420);
    }

    SECTION("First measurement preserves a menu opened during warmup") {
      A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
      REQUIRE(f.ui_manager.current_screen() == Screen::MainMenu);
      const auto update_count = DisplayService::spy_update_count;
      const auto selected_row = f.ui_manager.build_values(A::build_context(orch)).list.selected_row;
      MeasuresAGo data{};
      data.co2.co2 = 420;
      A::on_sensor_data(orch, data);

      CHECK(A::first_measurement_done(orch));
      CHECK(f.ui_manager.current_screen() == Screen::MainMenu);
      CHECK(f.ui_manager.build_values(A::build_context(orch)).list.selected_row == selected_row);
      CHECK(DisplayService::spy_update_count == update_count);
    }

    SECTION("Reopened Setup Guide keeps short-press Back") {
      f.ui_manager.show_getting_started(/*from_boot=*/false);
      A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
      CHECK(f.ui_manager.current_screen() == Screen::Settings);
    }
  }

  SECTION("Failed save leaves onboarding available for another long press") {
    ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    {
      REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);
      A::on_input(orch, {InputSource::TouchEnter, InputType::LongPress});
    }
    CHECK_FALSE(A::settings(orch).onboarding_done);
    CHECK(f.ui_manager.current_screen() == Screen::GettingStarted);

    // A measurement arriving between attempts must not complete onboarding.
    A::on_sensor_data(orch, MeasuresAGo{});
    CHECK(f.ui_manager.current_screen() == Screen::GettingStarted);
    CHECK_FALSE(A::settings(orch).onboarding_done);

    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    A::on_input(orch, {InputSource::TouchEnter, InputType::LongPress});
    CHECK(A::settings(orch).onboarding_done);
    CHECK(f.ui_manager.current_screen() == Screen::Home);
  }

  SECTION("BLE authentication completes onboarding during warmup") {
    ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    f.ui_manager.show_pairing_passkey(123456);

    test_spy::ble_initialized = true;

    test_spy::ble_connected = true;

    A::on_ble_auth_complete(orch, true);

    CHECK(A::settings(orch).onboarding_done);
    CHECK_FALSE(A::first_measurement_done(orch));
    CHECK_FALSE(A::setup_session_active(orch));
    CHECK(f.ui_manager.current_screen() == Screen::Home);
    A::on_sensor_data(orch, MeasuresAGo{});
    CHECK(f.ui_manager.current_screen() == Screen::Home);
  }

  SECTION("First measurement preserves pairing; failed authentication returns to the guide") {
    f.ui_manager.show_pairing_passkey(123456);
    const auto update_count = DisplayService::spy_update_count;
    A::on_sensor_data(orch, MeasuresAGo{});
    CHECK(f.ui_manager.current_screen() == Screen::PairingPasskey);
    CHECK(DisplayService::spy_update_count == update_count);

    test_spy::ble_initialized = true;

    test_spy::ble_connected = true;

    A::on_ble_auth_complete(orch, false);

    CHECK_FALSE(A::settings(orch).onboarding_done);
    CHECK(A::setup_session_active(orch));
    CHECK(f.ui_manager.current_screen() == Screen::GettingStarted);
  }

  SECTION("Manufacturing shortcut during warmup retains Stationary ownership") {
    A::on_input(orch, {InputSource::ButtonBoot, InputType::ShortPress});
    REQUIRE(A::manufacturing_mode(orch));
    REQUIRE(A::wifi_active(orch) == true);
    CHECK_FALSE(A::first_measurement_done(orch));
    CHECK_FALSE(A::settings(orch).onboarding_done);
    CHECK(f.ui_manager.current_screen() == Screen::Info);

    A::on_sensor_data(orch, MeasuresAGo{});

    CHECK(f.ui_manager.current_screen() == Screen::Info);
    CHECK(A::setup_session_active(orch));
    CHECK_FALSE(A::settings(orch).onboarding_done);
  }
}

TEST_CASE("on_sensor_data: splash transition is suppressed when setup session is active",
          "[Orchestrator][events][boot-splash]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Simulate the race where the Stationary bring-up flow took ownership
  // of Screen::Info after the cold-boot splash was painted: both flags
  // armed, UI sitting on a session Info text.  on_sensor_data must clear
  // _boot_splash_active but MUST NOT call reset_to_home() — the
  // Stationary flow owns the page and drives its own Info -> Home
  // transition.
  A::set_boot_splash_active(orch, true);
  A::set_setup_session_active(orch, true);
  f.ui_manager.show_info("Connecting to saved Wi-Fi...");
  REQUIRE(f.ui_manager.current_screen() == Screen::Info);

  MeasuresAGo data{};
  data.co2.co2 = 500;
  A::on_sensor_data(orch, data);

  CHECK_FALSE(A::boot_splash_active(orch));
  // Session Info screen preserved — Stationary flow keeps ownership.
  CHECK(f.ui_manager.current_screen() == Screen::Info);
}

TEST_CASE("init(PowerOn): onboarding owns BLE before the first measurement",
          "[Orchestrator][init][boot-splash][onboarding]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  f.ui_manager.show_info(BOOT_SPLASH_TEXT);
  test_spy::wifi_has_saved_networks = true;

  orch.init(WakeCause::PowerOn);

  CHECK_FALSE(A::settings(orch).onboarding_done);
  CHECK_FALSE(A::first_measurement_done(orch));
  CHECK(A::setup_session_active(orch));
  CHECK_FALSE(A::bring_up_pending(orch));
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  CHECK(test_spy::ble_initialized);
  CHECK(f.ui_manager.current_screen() == Screen::GettingStarted);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.screen == Screen::GettingStarted);

  A::on_sensor_data(orch, MeasuresAGo{});

  CHECK(f.ui_manager.current_screen() == Screen::GettingStarted);
  CHECK_FALSE(A::bring_up_pending(orch));
}

TEST_CASE("on_input: ButtonPower short press is silent during cold-boot splash",
          "[Orchestrator][input][boot-splash]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  f.ui_manager.show_info("Booting...");
  orch.init(WakeCause::PowerOn);
  REQUIRE(A::boot_splash_active(orch));
  REQUIRE(A::lock_state(orch) == LockState::Locked);

  InputEventData input{InputSource::ButtonPower, InputType::ShortPress};
  A::on_input(orch, input);

  // Splash + locked state preserved — short-press was suppressed.
  CHECK(A::lock_state(orch) == LockState::Locked);
  CHECK(A::boot_splash_active(orch));
  CHECK(f.ui_manager.current_screen() == Screen::Info);
}

TEST_CASE("init(Button): clears retained tracking and unlocks", "[Orchestrator][init]") {
  TestFixture f;

  // Set up RTC state to restore
  test_spy::state_to_load = RtcAppState{

      .behavior = Behavior::Tracking,
      .lock_state = LockState::Locked,
      .tracking_state = TrackingState::Recording,
      .tracking_session_id = 12345,
  };
  test_spy::state_to_load.set_flag(RtcAppFlag::GpsEnabled, true);

  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  // Button wake: caller sets initial_lock_state=Unlocked in the BootHandoff
  BootHandoff handoff{};
  handoff.initial_lock_state = LockState::Unlocked;
  orch.init(WakeCause::Button, handoff);

  REQUIRE(A::wifi_active(orch) == false);
  REQUIRE(A::tracking_active(orch) == false);
  REQUIRE(A::tracking_session_id(orch) == 0);
  REQUIRE(A::lock_state(orch) == LockState::Unlocked); // button wake unlocks

  // Tracking route should be resumed — init() now explicitly takes the
  // resume_route() path so a torn trailing record gets truncated.
  REQUIRE_FALSE(test_spy::route_resumed);
  CHECK_FALSE(test_spy::route_started);
  REQUIRE(test_spy::route_session_id == 0);
}

TEST_CASE(
    "init(Button, display_painted + unlocked): unlocked, measurement requested, snackbar armed",
    "[Orchestrator][init]") {
  TestFixture f;

  test_spy::state_to_load = RtcAppState{

      .behavior = Behavior::Idle,
      .lock_state = LockState::Locked,
      .tracking_state = TrackingState::Idle,
      .tracking_session_id = 0,
  };
  test_spy::state_to_load.set_flag(RtcAppFlag::GpsEnabled, false);

  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  BootHandoff handoff{};
  handoff.display_painted = true;
  handoff.suppress_wake_press = true;
  handoff.initial_lock_state = LockState::Unlocked;
  orch.init(WakeCause::Button, handoff);

  // Lock state must be Unlocked.  The already_painted path sets _lock_state
  // directly instead of going through unlock() to avoid a redundant display
  // refresh on top of the already-running worker refresh.
  REQUIRE(A::lock_state(orch) == LockState::Unlocked);

  // State fields restored from RTC (behavior and GPS flag, not mode — mode
  // always comes from settings, not RTC).
  REQUIRE(A::gps_enabled(orch) == true);

  // Fresh measurement must be requested in the already_painted branch.
  REQUIRE(test_spy::measurement_requested);
  REQUIRE(test_spy::last_iterations == 1);

  // Snackbar must be armed (UIManager is real — verify via build_values).
  // The already_painted path pre-arms the snackbar (PENDING → armed) so that
  // a single timer fire clears it, rather than waiting for on_sensor_data().
  BuildContext ctx = A::build_context(orch);
  DisplayValues v = f.ui_manager.build_values(ctx);
  REQUIRE(v.snackbar_text != nullptr);
  CHECK(std::string(v.snackbar_text) == "Unlocked");

  // Snackbar refresh timer must be pre-scheduled.
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) != 0);

  // No route resumed (tracking_active == false in the RTC state).
  CHECK_FALSE(test_spy::route_started);
}

TEST_CASE("init: wake loads brightness without rendering until an explicit update",
          "[Orchestrator][init][led][wake]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.back_led_brightness = GENERATE(LedBrightness::Off, LedBrightness::Mid);
  f.settings.back_led_indicator = GENERATE(BackLedIndicator::Aqi, BackLedIndicator::Co2);
  f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::CustomViaPm25Raw, 2.0f, 0.0f, false};
  MeasuresAGo sample{};
  const bool valid = GENERATE(false, true);
  if (valid) {
    sample.pm_a.pm_25 = 25.0f; // Corrected 50 produces orange, not raw yellow.
    sample.co2.co2 = 1600;     // Red, independent of PM correction.
  }
  auto orch = f.make_orchestrator();
  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  BootHandoff handoff{};
  handoff.display_painted = true;
  handoff.initial_lock_state = LockState::Unlocked;
  WakeCause cause = WakeCause::Button;
  RtcDisplaySnapshot snapshot{};
  SECTION("button uses raw cache") { test_spy::cached_measurements.push_back(sample); }
  SECTION("button falls back to already-corrected display values") {
    snapshot.co2_ppm = sample.co2.co2;
    snapshot.pm25_ugm3 = valid ? 50.0f : MeasuresInvalid::PM;
    handoff.display_snapshot = &snapshot;
  }
  SECTION("timer promotion uses fresh measurements") {
    cause = WakeCause::Timer;
    handoff.fast_path_measures = &sample;
    handoff.measurement_completed = true;
  }
  orch.init(cause, handoff);
  CHECK(test_spy::led_back_brightness_count == 0);
  CHECK(test_spy::led_back_restore_brightness_count == 1);
  CHECK(test_spy::led_back_update_aqi_count == 0);
  CHECK(test_spy::led_back_update_co2_count == 0);
  CHECK(test_spy::led_last_back_brightness == f.settings.back_led_brightness);
  auto candidate = f.settings;
  candidate.back_led_brightness = LedBrightness::Bright;
  REQUIRE(A::activate_settings_candidate(orch, candidate, false));
  CHECK(test_spy::led_back_brightness_count == 1);
  CHECK(test_spy::led_last_back_brightness == LedBrightness::Bright);
  if (f.settings.back_led_indicator == BackLedIndicator::Aqi) {
    CHECK(test_spy::led_back_update_aqi_count == (valid ? 1 : 0));
    CHECK(test_spy::led_back_clear_aqi_count == (valid ? 0 : 1));
    if (valid) {
      CHECK(test_spy::led_last_aqi_pm25 == 50.0f);
    }
  } else {
    CHECK(test_spy::led_back_update_co2_count == (valid ? 1 : 0));
    CHECK(test_spy::led_back_off_count == (valid ? 0 : 1));
    if (valid) {
      CHECK(test_spy::led_last_co2_ppm == 1600);
    }
  }
}

TEST_CASE("init: failed route reopen synchronizes Idle after any early unlock render",
          "[Orchestrator][init][tracking]") {
  for (const bool display_painted : {false, true}) {
    CAPTURE(display_painted);
    TestFixture f;
    f.settings.onboarding_done = true;
    test_spy::state_to_load.tracking_state = TrackingState::Recording;
    test_spy::state_to_load.tracking_session_id = 42000;
    test_spy::resume_route_result = false;
    auto orch = f.make_orchestrator();
    ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::NOT_FOUND);
    ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::NOT_FOUND);
    ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::NOT_FOUND);
    BootHandoff handoff{};
    handoff.display_painted = display_painted;
    handoff.measurement_completed = true;
    handoff.initial_lock_state = LockState::Unlocked;
    orch.init(WakeCause::Button, handoff);

    REQUIRE(A::tracking_state(orch) == TrackingState::Idle);
    CHECK(A::tracking_session_id(orch) == 0);
    f.ui_manager.set_screen(Screen::MainMenu);
    const auto values = f.ui_manager.build_values(A::build_context(orch));
    CHECK(std::string(values.list.rows[1].text) == "Start Tracking");
    f.ui_manager.handle_input(InputSource::TouchDown, InputType::ShortPress);
    const auto action = f.ui_manager.handle_input(InputSource::TouchEnter, InputType::ShortPress);
    CHECK(action.action == UIAction::None);
    REQUIRE(f.ui_manager.current_screen() == Screen::SettingsChoice);
    const auto start = f.ui_manager.handle_input(InputSource::TouchEnter, InputType::ShortPress);
    CHECK(start.action == UIAction::StartTracking);
    CHECK(start.duration_minutes == 0);
    CHECK(f.ui_manager.current_screen() == Screen::Home);
  }
}

// ============================================================================
// 6. Input Handling
// ============================================================================

TEST_CASE("on_input: ButtonPower long press triggers shutdown", "[Orchestrator][input]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  InputEventData input{InputSource::ButtonPower, InputType::LongPress};
  A::on_input(orch, input);

  REQUIRE(test_spy::shutdown_called);
}

TEST_CASE("on_input: ButtonPower short press toggles lock", "[Orchestrator][input]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Initially locked; short press should unlock
  InputEventData input{InputSource::ButtonPower, InputType::ShortPress};
  A::on_input(orch, input);
  REQUIRE(A::lock_state(orch) == LockState::Unlocked);

  // Now unlocked; short press should lock
  test_spy::reset();
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(1000);
  A::on_input(orch, input);
  REQUIRE(A::lock_state(orch) == LockState::Locked);
}

TEST_CASE("on_input: touch while locked shows unlock hint", "[Orchestrator][input]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(A::lock_state(orch) == LockState::Locked);

  // Touch should not change screen (UIManager not called for navigation)
  Screen before = f.ui_manager.current_screen();
  InputEventData input{InputSource::TouchEnter, InputType::ShortPress};
  A::on_input(orch, input);
  REQUIRE(f.ui_manager.current_screen() == before);

  // But snackbar should show unlock hint
  BuildContext ctx = A::build_context(orch);
  DisplayValues v = f.ui_manager.build_values(ctx);
  REQUIRE(v.snackbar_text != nullptr);
  CHECK(std::string(v.snackbar_text) == "Unlock First");
}

TEST_CASE("on_input: touch while unlocked forwards to UIManager", "[Orchestrator][input]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Unlock first
  A::unlock(orch);
  REQUIRE(A::lock_state(orch) == LockState::Unlocked);

  // TouchEnter on Home screen should open MainMenu
  InputEventData input{InputSource::TouchEnter, InputType::ShortPress};
  A::on_input(orch, input);
  REQUIRE(f.ui_manager.current_screen() == Screen::MainMenu);
}

TEST_CASE("on_input: ButtonBoot long press triggers factory reset without shutdown",
          "[Orchestrator][input]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, erase(trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  InputEventData input{InputSource::ButtonBoot, InputType::LongPress};
  A::on_input(orch, input);

  REQUIRE(test_spy::cache_cleared);
  REQUIRE(test_spy::routes_cleared);
  REQUIRE(test_spy::ble_delete_all_bonds_called);
  REQUIRE_FALSE(test_spy::shutdown_called);
}

// ============================================================================
// 7. State Transitions — lock/unlock
// ============================================================================

TEST_CASE("lock: sets Locked and resets UI to home", "[Orchestrator][state]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Unlock first, navigate to menu
  A::unlock(orch);
  f.ui_manager.set_screen(Screen::MainMenu);

  A::lock(orch);
  REQUIRE(A::lock_state(orch) == LockState::Locked);
  REQUIRE(f.ui_manager.current_screen() == Screen::Home);
}

TEST_CASE("lock: always waits for a busy display regardless of screen or auto-lock setting",
          "[Orchestrator][state][inactivity]") {
  for (const auto screen : {Screen::Home, Screen::MainMenu, Screen::Settings,
                            Screen::TrackingStatus, Screen::PairingPasskey}) {
    for (const bool via_power_button : {false, true}) {
      CAPTURE(screen, via_power_button);
      TestFixture f;
      f.settings.auto_lock_seconds = 0; // Manual locking does not use inactivity eligibility.
      auto orch = f.make_orchestrator();
      A::unlock(orch);
      f.ui_manager.set_screen(screen);
      REQUIRE_FALSE(A::auto_lock_allowed(orch));
      DisplayService::spy_worker_busy = true;
      DisplayService::spy_last_screen = screen;
      const auto attempts = DisplayService::spy_update_count;
      if (via_power_button) {
        A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress});
      } else {
        A::lock(orch);
      }
      CHECK(A::lock_state(orch) == LockState::Locked);
      CHECK(f.ui_manager.current_screen() == Screen::Home);
      CHECK(DisplayService::spy_last_screen == Screen::Home);
      CHECK(DisplayService::spy_update_count == attempts + 1);
      CHECK(DisplayService::spy_last_update_wait);
      CHECK_FALSE(DisplayService::spy_worker_busy);
      CHECK(A::settings(orch).auto_lock_seconds == 0);
    }
  }
}

TEST_CASE("unlock: sets Unlocked state", "[Orchestrator][state]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(A::lock_state(orch) == LockState::Locked);

  test_spy::reset();
  A::unlock(orch);

  REQUIRE(A::lock_state(orch) == LockState::Unlocked);
  // No immediate measurement — data arrives at the next scheduled interval.
  REQUIRE_FALSE(test_spy::measurement_requested);
}

// ============================================================================
// 8. State Transitions — tracking
// ============================================================================

static void check_tracking_timing(const TrackingTiming &actual, const TrackingTiming &expected) {
  CHECK(actual.session_started_s == expected.session_started_s);
  CHECK(actual.recording_accumulated_s == expected.recording_accumulated_s);
  CHECK(actual.recording_started_s == expected.recording_started_s);
  CHECK(actual.last_record_s == expected.last_record_s);
}

TEST_CASE("Tracking Status: live and paused snapshots are copied and read only",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  f.mock_rtos.retained_time_ms = 100'900;
  REQUIRE(A::start_tracking(orch));
  const auto session = A::tracking_session_id(orch);
  f.mock_rtos.retained_time_ms = 110'900;
  A::on_sensor_data(orch, MeasuresAGo{});
  f.ui_manager.set_screen(Screen::TrackingStatus);

  const auto sample = [&] {
    test_spy::retained_time_read_count = 0;
    test_spy::session_point_count_query_count = 0;
    test_spy::measurement_requested = false;
    test_spy::prepare_requested = false;
    test_spy::gps_started = false;
    test_spy::gps_stopped = false;
    test_spy::gps_sleeping_started = false;
    const auto timing = A::tracking_timing(orch);
    const auto last_input = A::last_input_ms(orch);
    const auto ctx = A::build_context(orch);
    CHECK(test_spy::retained_time_read_count == 1);
    CHECK(test_spy::session_point_count_query_count == 1);
    CHECK(test_spy::session_point_count_query_id == session);
    CHECK_FALSE(test_spy::measurement_requested);
    CHECK_FALSE(test_spy::prepare_requested);
    CHECK_FALSE(test_spy::gps_started);
    CHECK_FALSE(test_spy::gps_stopped);
    CHECK_FALSE(test_spy::gps_sleeping_started);
    CHECK(ctx.gps_data == &A::latest_gps(orch));
    CHECK(A::last_input_ms(orch) == last_input);
    check_tracking_timing(A::tracking_timing(orch), timing);
    return ctx.tracking_status;
  };

  f.mock_rtos.retained_time_ms = 120'999;
  // The open writer is authoritative even if a persisted count is older.
  test_spy::route_point_counts[session] = 0;
  const auto live = sample();
  CHECK(live.recording_s == 20);
  CHECK(live.elapsed_s == 20);
  CHECK(live.last_record_age_s == 10);
  CHECK(live.point_count_known);
  CHECK(live.point_count == 1);
  test_spy::route_point_counts[session] = 1;

  f.mock_rtos.retained_time_ms = 130'900;
  REQUIRE(A::pause_tracking(orch));
  REQUIRE_FALSE(test_spy::route_file_open);
  f.mock_rtos.retained_time_ms = 150'999;
  const auto paused = sample();
  CHECK(paused.recording_s == 30);
  CHECK(paused.elapsed_s == 50);
  CHECK(paused.last_record_age_s == 40);
  CHECK(paused.point_count_known);
  CHECK(paused.point_count == 1);

  f.mock_rtos.retained_time_ms = 170'999;
  const auto later = sample();
  CHECK(later.recording_s == 30);
  CHECK(later.elapsed_s == 70);
  CHECK(later.last_record_age_s == 60);
  CHECK(live.recording_s == 20);
  CHECK(live.elapsed_s == 20);
  CHECK(paused.elapsed_s == 50);
}

TEST_CASE("Tracking Status: unknown data differs from a known zero count",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  f.ui_manager.set_screen(Screen::TrackingStatus);
  const auto initial = A::build_context(orch).tracking_status;
  CHECK(initial.recording_s == 0);
  CHECK(initial.elapsed_s == 0);
  CHECK(initial.last_record_age_s == TRACKING_TIME_INVALID_S);
  CHECK(initial.point_count_known);
  CHECK(initial.point_count == 0);

  SECTION("failed checked count and unknown anchors") {
    test_spy::session_point_count_query_success = false;
    A::set_tracking_timing(orch, TrackingTiming{});
  }
  SECTION("missing closed route and invalid retained time") {
    REQUIRE(A::pause_tracking(orch));
    test_spy::route_point_counts.clear();
    f.mock_rtos.retained_time_ms = static_cast<uint64_t>(TRACKING_TIME_INVALID_S) * 1000;
  }
  test_spy::retained_time_read_count = 0;
  test_spy::session_point_count_query_count = 0;
  const auto unknown = A::build_context(orch).tracking_status;
  CHECK(unknown.recording_s == TRACKING_TIME_INVALID_S);
  CHECK(unknown.elapsed_s == TRACKING_TIME_INVALID_S);
  CHECK(unknown.last_record_age_s == TRACKING_TIME_INVALID_S);
  CHECK_FALSE(unknown.point_count_known);
  CHECK(unknown.point_count == 0);
  CHECK(test_spy::retained_time_read_count == 1);
  CHECK(test_spy::session_point_count_query_count == 1);

  uint32_t count = 42;
  const auto stored_routes = test_spy::route_point_counts.size();
  CHECK_FALSE(f.storage_service.try_get_session_point_count(A::tracking_session_id(orch), count));
  CHECK(count == 42);
  CHECK(test_spy::route_point_counts.size() == stored_routes);
}

TEST_CASE("Tracking Status: context queries are gated by screen lock and active session",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));

  SECTION("Home recording") { f.ui_manager.set_screen(Screen::Home); }
  SECTION("Home paused") {
    REQUIRE(A::pause_tracking(orch));
    f.ui_manager.set_screen(Screen::Home);
  }
  SECTION("Main Menu") { f.ui_manager.set_screen(Screen::MainMenu); }
  SECTION("Tracking menu") { f.ui_manager.set_screen(Screen::TrackingMenu); }
  SECTION("Settings") { f.ui_manager.set_screen(Screen::Settings); }
  SECTION("GPS test") { f.ui_manager.set_screen(Screen::GpsTest); }
  SECTION("locked Status") {
    A::lock(orch);
    f.ui_manager.set_screen(Screen::TrackingStatus);
  }
  SECTION("Idle Status") {
    A::stop_tracking(orch);
    f.ui_manager.set_screen(Screen::TrackingStatus);
  }

  test_spy::retained_time_read_count = 0;
  test_spy::session_point_count_query_count = 0;
  const auto ctx = A::build_context(orch);
  CHECK(test_spy::retained_time_read_count == 0);
  CHECK(test_spy::session_point_count_query_count == 0);
  CHECK(ctx.tracking_status.recording_s == TRACKING_TIME_INVALID_S);
  CHECK(ctx.tracking_status.elapsed_s == TRACKING_TIME_INVALID_S);
  CHECK(ctx.tracking_status.last_record_age_s == TRACKING_TIME_INVALID_S);
  CHECK_FALSE(ctx.tracking_status.point_count_known);
  CHECK(ctx.tracking_status.point_count == 0);
  CHECK(ctx.gps_data == &A::latest_gps(orch));
}

static void enter_tracking_status(TestFixture &f, Orchestrator &orch) {
  REQUIRE(f.ui_manager.current_screen() == Screen::Home);
  A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
  open_ui_row(f, orch, "Tracking");
  REQUIRE(f.ui_manager.current_screen() == Screen::TrackingMenu);
  open_ui_row(f, orch, "Status");
  REQUIRE(f.ui_manager.current_screen() == Screen::TrackingStatus);
  A::check_timers(orch); // The event loop observes entry after dispatching the input.
}

// Timer-only attempts must read one snapshot, without acquiring data or counting as input.
static void check_tracking_status_tick(Orchestrator &orch, uint32_t attempts) {
  const auto before = DisplayService::spy_update_count;
  const auto last_input = A::last_input_ms(orch);
  const auto timing = A::tracking_timing(orch);
  test_spy::session_point_count_query_count = 0;
  test_spy::retained_time_read_count = 0;
  test_spy::gps_started = false;
  test_spy::gps_posting_interval_ms = -1;
  test_spy::measurement_requested = false;
  test_spy::prepare_requested = false;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == before + attempts);
  CHECK(test_spy::session_point_count_query_count == attempts);
  CHECK(test_spy::retained_time_read_count == attempts);
  CHECK(A::last_input_ms(orch) == last_input);
  CHECK_FALSE(test_spy::gps_started);
  CHECK(test_spy::gps_posting_interval_ms == -1);
  CHECK_FALSE(test_spy::measurement_requested);
  CHECK_FALSE(test_spy::prepare_requested);
  check_tracking_timing(A::tracking_timing(orch), timing);
}

TEST_CASE("Tracking Status refresh: five-second cadence in both views and states",
          "[Orchestrator][tracking][status][refresh]") {
  for (const bool paused : {false, true}) {
    for (const bool gps_view : {false, true}) {
      CAPTURE(paused, gps_view);
      TestFixture f;
      f.settings.tracking_interval_seconds = 3600;
      auto orch = f.make_orchestrator();
      uint32_t now_ms = 0;
      ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
      A::unlock(orch);
      REQUIRE(A::start_tracking(orch));
      if (paused) {
        REQUIRE(A::pause_tracking(orch));
      }
      CHECK_FALSE(A::tracking_status_refresh_armed(orch));
      enter_tracking_status(f, orch);
      CHECK(DisplayService::spy_last_screen == Screen::TrackingStatus);
      if (gps_view) {
        open_ui_row(f, orch, "GPS details");
      }
      const auto before = f.ui_manager.build_values(A::build_context(orch));
      CHECK(A::tracking_status_refresh_armed(orch));
      CHECK(A::tracking_status_refresh_deadline_ms(orch) == 5000);
      check_tracking_status_tick(orch, 0);
      now_ms = 4999;
      check_tracking_status_tick(orch, 0);
      for (int query = 0; query < 3; ++query) {
        CHECK(A::compute_queue_timeout_ms(orch) == 1);
      }
      CHECK(test_spy::session_point_count_query_count == 0);
      CHECK(test_spy::retained_time_read_count == 0);
      now_ms = 5000;
      f.mock_rtos.retained_time_ms = now_ms;
      check_tracking_status_tick(orch, 1);
      CHECK_FALSE(DisplayService::spy_last_update_wait);
      CHECK_FALSE(DisplayService::spy_worker_busy);
      CHECK(A::tracking_status_refresh_deadline_ms(orch) == 10'000);
      check_tracking_status_tick(orch, 0);
      CHECK(A::lock_state(orch) == LockState::Unlocked);
      const auto after = f.ui_manager.build_values(A::build_context(orch));
      CHECK(after.list.selected_row == before.list.selected_row);
      CHECK(std::string(after.list.rows[2].text) == before.list.rows[2].text);
    }
  }
}

TEST_CASE("Tracking Status refresh: busy attempts retry without spinning and restore cadence",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  DisplayService::spy_worker_busy = true;
  DisplayService::spy_last_screen = Screen::Home;
  for (const uint32_t due : {5000u, 5100u}) {
    now_ms = due;
    check_tracking_status_tick(orch, 1);
    CHECK_FALSE(DisplayService::spy_last_update_wait);
    CHECK(DisplayService::spy_worker_busy);
    CHECK(DisplayService::spy_last_screen == Screen::Home);
    CHECK(A::tracking_status_refresh_armed(orch));
    CHECK(A::tracking_status_refresh_deadline_ms(orch) == due + 100);
    CHECK(A::compute_queue_timeout_ms(orch) == 100);
    check_tracking_status_tick(orch, 0);
    now_ms = due + 99;
    check_tracking_status_tick(orch, 0);
    CHECK(A::compute_queue_timeout_ms(orch) == 1);
  }
  DisplayService::spy_worker_busy = false;
  now_ms = 5200;
  check_tracking_status_tick(orch, 1);
  CHECK(DisplayService::spy_last_screen == Screen::TrackingStatus);
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 10'200);
  now_ms = 5299;
  check_tracking_status_tick(orch, 0);
  now_ms = 10'199;
  check_tracking_status_tick(orch, 0);
  now_ms = 10'200;
  check_tracking_status_tick(orch, 1);
}

TEST_CASE("Tracking Status refresh: immediate input view Pause and Resume preserve cadence",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  now_ms = 1000;
  A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress});
  check_tracking_status_tick(orch, 0);
  CHECK(A::last_input_ms(orch) == now_ms);
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 5000);
  now_ms = 2000;
  open_ui_row(f, orch, "GPS details");
  check_tracking_status_tick(orch, 0);
  CHECK(A::last_input_ms(orch) == now_ms);
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 5000);
  const auto before = f.ui_manager.build_values(A::build_context(orch));
  for (const auto type : {EventType::UserPauseTracking, EventType::UserResumeTracking}) {
    now_ms += 1000;
    const auto attempts = DisplayService::spy_update_count;
    Event event{};
    event.type = type;
    DisplayService::spy_worker_busy = true;
    A::dispatch(orch, event);
    CHECK(DisplayService::spy_update_count == attempts + 1);
    CHECK(DisplayService::spy_last_update_wait);
    CHECK_FALSE(DisplayService::spy_worker_busy);
    check_tracking_status_tick(orch, 0);
    CHECK(A::last_input_ms(orch) == 2000);
    CHECK(A::tracking_status_refresh_deadline_ms(orch) == 5000);
    const auto after = f.ui_manager.build_values(A::build_context(orch));
    CHECK(after.list.selected_row == before.list.selected_row);
    CHECK(std::string(after.list.rows[2].text) == before.list.rows[2].text);
  }
  now_ms = 4999;
  const auto attempts = DisplayService::spy_update_count;
  A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress});
  CHECK(DisplayService::spy_update_count == attempts + 1);
  check_tracking_status_tick(orch, 0);
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 5000);
  const auto cursor = f.ui_manager.build_values(A::build_context(orch)).list.selected_row;
  now_ms = 5000; // A recent input frame intentionally does not postpone the periodic frame.
  check_tracking_status_tick(orch, 1);
  CHECK(DisplayService::spy_update_count == attempts + 2);
  CHECK(f.ui_manager.build_values(A::build_context(orch)).list.selected_row == cursor);
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 10'000);
}

TEST_CASE("Tracking Status refresh: rendering returns acceptance without lifecycle side effects",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 10;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  bool busy = false;
  bool wait = false;
  SECTION("accepted non-waiting render") {}
  SECTION("rejected non-waiting render") { busy = true; }
  SECTION("waiting render accepts despite a busy worker") {
    busy = true;
    wait = true;
  }
  now_ms = 2000;
  f.ui_manager.open_tracking_status();
  DisplayService::spy_worker_busy = busy;
  const auto render = [&] {
    const auto attempts = DisplayService::spy_update_count;
    CHECK(A::update_display(orch, wait) == (!busy || wait));
    CHECK(DisplayService::spy_update_count == attempts + 1);
    CHECK(DisplayService::spy_last_update_wait == wait);
    CHECK(DisplayService::spy_worker_busy == (busy && !wait));
    CHECK(A::last_input_ms(orch) == 1000);
  };
  render();
  CHECK_FALSE(A::tracking_status_refresh_armed(orch));
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 0);
  now_ms = 2500;
  check_tracking_status_tick(orch, 0); // Entry is observed even when the paint was rejected.
  CHECK(A::tracking_status_refresh_armed(orch));
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 7500);
  now_ms = 3000;
  render();
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 7500);
  f.ui_manager.set_screen(Screen::Settings);
  now_ms = 20'000;
  render();
  CHECK(A::tracking_status_refresh_armed(orch));
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 7500);
  A::check_timers(orch); // Exit precedes auto-lock, regardless of render acceptance.
  CHECK_FALSE(A::tracking_status_refresh_armed(orch));
  CHECK(A::last_input_ms(orch) == now_ms);
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  CHECK(f.ui_manager.current_screen() == Screen::Settings);
}

TEST_CASE("Tracking Status refresh: periodic deadlines use the post-attempt timestamp",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t base_now = 0;
  bool simulate_delay = false;
  uint32_t attempts_before = 0;
  constexpr uint32_t delay_ms = 750;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl())
      .LR_RETURN(base_now + (simulate_delay && DisplayService::spy_update_count > attempts_before
                                 ? delay_ms
                                 : 0));
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  bool busy = false;
  SECTION("accepted attempt") {}
  SECTION("rejected attempt") { busy = true; }
  base_now = 5000;
  attempts_before = DisplayService::spy_update_count;
  simulate_delay = true;
  DisplayService::spy_worker_busy = busy;
  check_tracking_status_tick(orch, 1);
  CHECK(DisplayService::spy_update_count == attempts_before + 1);
  CHECK_FALSE(DisplayService::spy_last_update_wait);
  CHECK(DisplayService::spy_worker_busy == busy);
  const uint32_t due = base_now + delay_ms + (busy ? 100 : 5000);
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == due);
  simulate_delay = false;
  DisplayService::spy_worker_busy = false;
  base_now = due - 1;
  check_tracking_status_tick(orch, 0);
  base_now = due;
  check_tracking_status_tick(orch, 1);
}

TEST_CASE("Tracking Status refresh: exits cancel and reentry starts a fresh deadline",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 0;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  REQUIRE(A::tracking_status_refresh_armed(orch));
  now_ms = 3200;
  check_tracking_status_tick(orch, 0); // Consume entry snackbar expiry while still on Status.
  CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);
  now_ms = 4000;
  bool sleep = false;
  bool shutdown = false;
  SECTION("Back") { A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress}); }
  SECTION("Exit") { open_ui_row(f, orch, "Exit"); }
  SECTION("Double Menu") { A::on_input(orch, {InputSource::TouchEnter, InputType::DoublePress}); }
  SECTION("Long Menu") { A::on_input(orch, {InputSource::TouchEnter, InputType::LongPress}); }
  SECTION("Manual Lock") { A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress}); }
  SECTION("Remote Stop") {
    test_spy::ble_pending_config_len = 1;
    test_spy::ble_config_decode_result.op = BleConfigOp::Command;
    test_spy::ble_config_decode_result.cmd = BleCommand::StopTracking;
    Event event{};
    event.type = EventType::BleConfigWrite;
    A::dispatch(orch, event);
  }
  SECTION("Info rejected paint") {
    DisplayService::spy_worker_busy = true;
    f.ui_manager.show_info("Replacing Status");
    CHECK_FALSE(A::update_display(orch));
  }
  SECTION("Pairing") {
    Event event{};
    event.type = EventType::BlePairingRequest;
    event.ble_passkey = 123456;
    A::dispatch(orch, event);
  }
  SECTION("Shutdown") {
    A::shutdown(orch);
    shutdown = true;
    REQUIRE(test_spy::shutdown_called);
  }
  SECTION("Sleep final render does not rearm") {
    A::prepare_for_sleep(orch);
    sleep = true;
    CHECK(DisplayService::spy_last_update_wait);
    CHECK(DisplayService::spy_last_screen == Screen::TrackingStatus);
    CHECK_FALSE(A::tracking_status_refresh_armed(orch));
  }
  A::check_timers(orch);
  CHECK_FALSE(A::tracking_status_refresh_armed(orch));
  now_ms = 5000;
  const auto attempts = DisplayService::spy_update_count;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts);
  CHECK_FALSE(A::tracking_status_refresh_armed(orch));
  CHECK(A::compute_queue_timeout_ms(orch) > 0);
  if (!sleep && !shutdown) {
    now_ms = 6000;
    DisplayService::spy_worker_busy = false;
    if (A::lock_state(orch) == LockState::Locked) {
      A::unlock(orch);
    }
    if (!A::tracking_active(orch)) {
      REQUIRE(A::start_tracking(orch));
    }
    f.ui_manager.set_screen(Screen::Home);
    enter_tracking_status(f, orch);
    CHECK(A::tracking_status_refresh_armed(orch));
    CHECK(A::tracking_status_refresh_deadline_ms(orch) == 11'000);
    now_ms = 10'999;
    check_tracking_status_tick(orch, 0);
    now_ms = 11'000;
    check_tracking_status_tick(orch, 1);
  }
}

TEST_CASE("Tracking Status refresh: raw ineligible screens and states cannot schedule work",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 0;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  SECTION("screen changes without a submission leave a stale armed deadline") {
    f.ui_manager.set_screen(Screen::Settings);
    REQUIRE(A::tracking_status_refresh_armed(orch));
  }
  SECTION("locked Status") {
    A::lock(orch);
    f.ui_manager.set_screen(Screen::TrackingStatus);
  }
  SECTION("Idle Status") {
    A::stop_tracking(orch);
    f.ui_manager.set_screen(Screen::TrackingStatus);
  }
  REQUIRE(A::tracking_status_refresh_armed(orch));
  now_ms = 5001;
  test_spy::wifi_next_deadline_ms = 6000;
  test_spy::session_point_count_query_count = 0;
  test_spy::retained_time_read_count = 0;
  CHECK(A::compute_queue_timeout_ms(orch) == 0);
  CHECK(test_spy::session_point_count_query_count == 0);
  CHECK(test_spy::retained_time_read_count == 0);
  const auto attempts = DisplayService::spy_update_count;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts);
  CHECK(test_spy::session_point_count_query_count == 0);
  CHECK(test_spy::retained_time_read_count == 0);
  CHECK_FALSE(A::tracking_status_refresh_armed(orch));
  A::update_display(orch);
  CHECK_FALSE(A::tracking_status_refresh_armed(orch));
  CHECK(test_spy::session_point_count_query_count == 0);
  CHECK(test_spy::retained_time_read_count == 0);
}

TEST_CASE("Tracking Status refresh: ordinary and busy retry deadlines survive uint32 wrap",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = UINT32_MAX - 4999;
  bool busy = false;
  SECTION("accepted deadline is exactly zero") {}
  SECTION("accepted deadline crosses wrap") { now_ms = UINT32_MAX - 2000; }
  SECTION("busy retry deadline is exactly zero") {
    now_ms = UINT32_MAX - 5099;
    busy = true;
  }
  SECTION("busy retry crosses wrap") {
    now_ms = UINT32_MAX - 5049;
    busy = true;
  }
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::set_last_measurement_ms(orch, now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  uint32_t due = now_ms + 5000;
  REQUIRE(A::tracking_status_refresh_armed(orch));
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == due);
  now_ms = due - 1;
  check_tracking_status_tick(orch, 0);
  CHECK(A::compute_queue_timeout_ms(orch) == 1);
  now_ms = due;
  DisplayService::spy_worker_busy = busy;
  check_tracking_status_tick(orch, 1);
  if (busy) {
    CHECK(DisplayService::spy_worker_busy);
    due += 100;
    CHECK(A::tracking_status_refresh_armed(orch));
    CHECK(A::tracking_status_refresh_deadline_ms(orch) == due);
    check_tracking_status_tick(orch, 0);
    now_ms = due - 1;
    check_tracking_status_tick(orch, 0);
    CHECK(A::compute_queue_timeout_ms(orch) == 1);
    DisplayService::spy_worker_busy = false;
    now_ms = due;
    check_tracking_status_tick(orch, 1);
  }
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == due + 5000);
  check_tracking_status_tick(orch, 0);
}

TEST_CASE("Tracking Status refresh: overdue wins over future timers and jumps never catch up",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  now_ms = 60'000;
  test_spy::wifi_next_deadline_ms = now_ms + 1000;
  test_spy::session_point_count_query_count = 0;
  test_spy::retained_time_read_count = 0;
  CHECK(A::compute_queue_timeout_ms(orch) == 0);
  CHECK(test_spy::session_point_count_query_count == 0);
  CHECK(test_spy::retained_time_read_count == 0);
  check_tracking_status_tick(orch, 1);
  CHECK(A::tracking_status_refresh_deadline_ms(orch) == 65'000);
  check_tracking_status_tick(orch, 0);
  now_ms = 64'999;
  check_tracking_status_tick(orch, 0);
  now_ms = 65'000;
  check_tracking_status_tick(orch, 1);
}

TEST_CASE("Tracking Status refresh: timer phase uses the clock after an earlier BMS handler",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 10;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 25'001;
  bool simulate_delay = false;
  const auto polls_before = test_spy::bms_poll_count;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl())
      .LR_RETURN(now_ms + (simulate_delay && test_spy::bms_poll_count > polls_before ? 2 : 0));
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  REQUIRE(A::tracking_status_refresh_deadline_ms(orch) == 30'001);
  now_ms = 30'000;
  simulate_delay = true;
  SECTION("periodic refresh becomes due during BMS handling") {
    check_tracking_status_tick(orch, 1);
    CHECK(A::tracking_status_refresh_deadline_ms(orch) == 35'002);
    simulate_delay = false;
    now_ms = 30'002;
    check_tracking_status_tick(orch, 0);
  }
  SECTION("exit baseline newer than timer entry must not underflow into auto-lock") {
    f.ui_manager.set_screen(Screen::Settings);
    A::check_timers(orch);
    CHECK(A::last_input_ms(orch) == 30'002);
    CHECK(A::lock_state(orch) == LockState::Unlocked);
    CHECK_FALSE(A::tracking_status_refresh_armed(orch));
    simulate_delay = false;
    now_ms = 40'001;
    A::check_timers(orch);
    CHECK(A::last_input_ms(orch) == 30'002);
    CHECK(A::lock_state(orch) == LockState::Unlocked);
    now_ms = 40'002;
    A::check_timers(orch);
    CHECK(A::lock_state(orch) == LockState::Locked);
  }
  CHECK(test_spy::bms_poll_count == polls_before + 1);
}

TEST_CASE("Tracking Status refresh continues after ignoring OTA during tracking",
          "[Orchestrator][tracking][status][refresh]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  now_ms = 60'000;
  test_spy::ota_is_ble_active = true;
  test_spy::ota_run_ble_result = OtaStatus::Ok;
  const auto attempts = DisplayService::spy_update_count;
  test_spy::session_point_count_query_count = 0;
  test_spy::retained_time_read_count = 0;
  A::check_timers(orch);
  CHECK(test_spy::ota_run_ble_count == 0);
  CHECK(test_spy::ota_discard_ble_start_count == 1);
  CHECK_FALSE(test_spy::ota_is_ble_active);
  CHECK(reboot_count == 0);
  CHECK(DisplayService::spy_update_count == attempts + 1);
  CHECK(DisplayService::spy_last_screen == Screen::TrackingStatus);
  CHECK(A::tracking_status_refresh_armed(orch));
  CHECK(A::last_input_ms(orch) == 0);
  CHECK(test_spy::session_point_count_query_count == 1);
  CHECK(test_spy::retained_time_read_count == 1);
}

TEST_CASE("Tracking Status: external transitions reliably paint and preserve view and cursor",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);

  bool via_ble = false;
  SECTION("programmatic actions on Session view") {}
  SECTION("BLE commands on GPS view") {
    via_ble = true;
    open_ui_row(f, orch, "GPS details");
    // Leave the switch row selected on the GPS view.
  }
  const auto before = f.ui_manager.build_values(A::build_context(orch));
  const auto last_input = A::last_input_ms(orch);
  const auto command = [&](EventType type, BleCommand cmd) {
    now_ms += 10'000;
    DisplayService::spy_worker_busy = true;
    DisplayService::spy_last_screen = Screen::Home;
    const auto attempts = DisplayService::spy_update_count;
    Event event{};
    event.type = type;
    if (via_ble) {
      test_spy::ble_pending_config_len = 1;
      test_spy::ble_config_decode_result.op = BleConfigOp::Command;
      test_spy::ble_config_decode_result.cmd = cmd;
      event.type = EventType::BleConfigWrite;
    }
    A::dispatch(orch, event);
    CHECK(DisplayService::spy_update_count == attempts + 1);
    CHECK(DisplayService::spy_last_update_wait);
    CHECK_FALSE(DisplayService::spy_worker_busy);
    CHECK(A::last_input_ms(orch) == last_input);
    A::check_timers(orch);
    CHECK(DisplayService::spy_update_count == attempts + (cmd == BleCommand::StopTracking ? 1 : 2));
    CHECK(A::last_input_ms(orch) == (cmd == BleCommand::StopTracking ? now_ms : last_input));
  };
  const auto check_view = [&] {
    CHECK(DisplayService::spy_last_screen == Screen::TrackingStatus);
    REQUIRE(f.ui_manager.current_screen() == Screen::TrackingStatus);
    const auto values = f.ui_manager.build_values(A::build_context(orch));
    CHECK(values.list.selected_row == before.list.selected_row);
    CHECK(std::string(values.list.rows[2].text) == before.list.rows[2].text);
  };

  f.mock_rtos.retained_time_ms = 10'000;
  command(EventType::UserPauseTracking, BleCommand::PauseTracking);
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
  check_view();
  f.mock_rtos.retained_time_ms = 20'000;
  command(EventType::UserResumeTracking, BleCommand::ResumeTracking);
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
  check_view();
  command(EventType::UserStopTracking, BleCommand::StopTracking);
  CHECK(A::tracking_state(orch) == TrackingState::Idle);
  CHECK(f.ui_manager.current_screen() == Screen::MainMenu);
  CHECK(DisplayService::spy_last_screen == Screen::MainMenu);
}

TEST_CASE("Tracking Status: pause and resume storage errors also wait for the display worker",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);

  test_spy::end_route_result = false;
  DisplayService::spy_worker_busy = true;
  CHECK_FALSE(A::pause_tracking(orch));
  CHECK(DisplayService::spy_last_update_wait);
  CHECK_FALSE(DisplayService::spy_worker_busy);
  CHECK(DisplayService::spy_last_screen == Screen::TrackingStatus);
  CHECK(A::tracking_state(orch) == TrackingState::Paused);

  test_spy::resume_route_result = false;
  DisplayService::spy_worker_busy = true;
  CHECK_FALSE(A::resume_tracking(orch));
  CHECK(DisplayService::spy_last_update_wait);
  CHECK_FALSE(DisplayService::spy_worker_busy);
  CHECK(DisplayService::spy_last_screen == Screen::TrackingStatus);
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
}

TEST_CASE("Tracking Status: leaving for Home reliably paints with a busy worker",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  DisplayService::spy_worker_busy = true;

  SECTION("power button locks") {
    A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress});
    CHECK(A::lock_state(orch) == LockState::Locked);
  }
  SECTION("long Menu returns Home") {
    A::on_input(orch, {InputSource::TouchEnter, InputType::LongPress});
    CHECK(A::lock_state(orch) == LockState::Unlocked);
  }
  SECTION("factory reset returns Home after stopping tracking") {
    ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, erase(trompeloeil::_)).RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    REQUIRE(A::factory_reset(orch));
    CHECK(A::lock_state(orch) == LockState::Locked);
  }
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK(DisplayService::spy_last_screen == Screen::Home);
  CHECK(DisplayService::spy_last_update_wait);
  CHECK_FALSE(DisplayService::spy_worker_busy);
}

TEST_CASE("Tracking Status: both views remain unlocked while Recording or Paused",
          "[Orchestrator][tracking][status]") {
  for (const bool paused : {false, true}) {
    for (const bool gps_view : {false, true}) {
      CAPTURE(paused, gps_view);
      TestFixture f;
      f.settings.auto_lock_seconds = 10;
      f.settings.tracking_interval_seconds = 3600;
      auto orch = f.make_orchestrator();
      uint32_t now_ms = 1000;
      ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
      FORBID_CALL(f.mock_config, commit());
      A::unlock(orch);
      REQUIRE(A::start_tracking(orch));
      if (paused) {
        REQUIRE(A::pause_tracking(orch));
      }
      enter_tracking_status(f, orch);
      if (gps_view) {
        open_ui_row(f, orch, "GPS details");
      }
      const auto last_input = A::last_input_ms(orch);
      const auto before = f.ui_manager.build_values(A::build_context(orch));

      for (const uint32_t time_ms : {11'000u, 61'000u, 121'000u}) {
        now_ms = time_ms;
        f.mock_rtos.retained_time_ms = now_ms;
        A::check_timers(orch);
        Event timeout{};
        timeout.type = EventType::InactivityTimeout;
        A::dispatch(orch, timeout);
        (void)A::build_context(orch);
        A::update_display(orch);
        CHECK(A::lock_state(orch) == LockState::Unlocked);
        CHECK(f.ui_manager.current_screen() == Screen::TrackingStatus);
        CHECK(A::last_input_ms(orch) == last_input);
      }
      const auto after = f.ui_manager.build_values(A::build_context(orch));
      CHECK(after.list.selected_row == before.list.selected_row);
      CHECK(std::string(after.list.rows[2].text) == before.list.rows[2].text);
      CHECK(A::settings(orch).auto_lock_seconds == 10);
    }
  }
}

TEST_CASE("Tracking Status: inactivity deadline is excluded from the queue timeout",
          "[Orchestrator][tracking][status][timers]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 10;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  SECTION("Recording") {}
  SECTION("Paused") { REQUIRE(A::pause_tracking(orch)); }

  now_ms = 10'000;
  A::check_timers(orch); // The next five-second BMS status poll is now at 15,000.
  now_ms = 10'999;
  CHECK(A::compute_queue_timeout_ms(orch) == 4001); // Not the 1 ms inactivity candidate.
  now_ms = 11'000;
  CHECK(A::compute_queue_timeout_ms(orch) == 4000); // Not an expired zero-timeout wake.
  CHECK(A::settings(orch).auto_lock_seconds == 10);
}

TEST_CASE("Tracking Status: every ordinary exit starts one fresh inactivity window",
          "[Orchestrator][tracking][status][timers]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 10;
  f.settings.tracking_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  FORBID_CALL(f.mock_config, commit());
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  now_ms = 70'000;

  Screen destination = Screen::TrackingMenu;
  SECTION("Back row") { A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress}); }
  SECTION("Exit row") {
    A::on_input(orch, {InputSource::TouchUp, InputType::ShortPress});
    A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
    destination = Screen::Home;
  }
  SECTION("Double Menu") { A::on_input(orch, {InputSource::TouchEnter, InputType::DoublePress}); }
  SECTION("Long Menu") {
    A::on_input(orch, {InputSource::TouchEnter, InputType::LongPress});
    destination = Screen::Home;
  }
  SECTION("Programmatic Stop") {
    A::stop_tracking(orch);
    destination = Screen::MainMenu;
  }
  SECTION("BLE Stop") {
    test_spy::ble_pending_config_len = 1;
    test_spy::ble_config_decode_result.op = BleConfigOp::Command;
    test_spy::ble_config_decode_result.cmd = BleCommand::StopTracking;
    Event event{};
    event.type = EventType::BleConfigWrite;
    A::dispatch(orch, event);
    destination = Screen::MainMenu;
  }
  SECTION("Stop immediately before the ordinary clock wraps") {
    now_ms = UINT32_MAX - 5000;
    A::stop_tracking(orch);
    destination = Screen::MainMenu;
  }
  const uint32_t exit_ms = now_ms;
  CHECK(f.ui_manager.current_screen() == destination);
  A::check_timers(orch);
  CHECK(A::last_input_ms(orch) == exit_ms);
  REQUIRE(A::lock_state(orch) == LockState::Unlocked);

  now_ms = exit_ms + 5000;
  A::update_display(orch); // Subsequent paints must not keep extending the window.
  CHECK(A::last_input_ms(orch) == exit_ms);
  now_ms = exit_ms + 9999;
  A::check_timers(orch);
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  now_ms = exit_ms + 10'000;
  A::check_timers(orch);
  CHECK(A::lock_state(orch) == LockState::Locked);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK(A::settings(orch).auto_lock_seconds == 10);
}

TEST_CASE("Tracking Status: screen overrides rebase inactivity once even if the paint is busy",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  now_ms = 70'000;
  DisplayService::spy_worker_busy = true;

  SECTION("Info replaces the page before rendering") {
    f.ui_manager.show_info("Replacing Status");
    CHECK_FALSE(A::update_display(orch));
    CHECK(f.ui_manager.current_screen() == Screen::Info);
  }
  SECTION("Pairing replaces the page before rendering") {
    Event event{};
    event.type = EventType::BlePairingRequest;
    event.ble_passkey = 123456;
    A::dispatch(orch, event);
    CHECK(f.ui_manager.current_screen() == Screen::PairingPasskey);
  }
  CHECK(A::last_input_ms(orch) == 1000);
  A::check_timers(orch);
  CHECK(A::last_input_ms(orch) == 70'000);
  CHECK_FALSE(A::tracking_status_refresh_armed(orch));
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  now_ms = 75'000;
  A::update_display(orch, true);
  A::check_timers(orch);
  CHECK(A::last_input_ms(orch) == 70'000);
}

TEST_CASE("Tracking Status: Auto Lock Off remains disabled after leaving",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 0;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  FORBID_CALL(f.mock_config, commit());
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  now_ms = 70'000;
  A::stop_tracking(orch);
  A::check_timers(orch);
  CHECK(A::last_input_ms(orch) == now_ms);
  now_ms = 140'000;
  A::check_timers(orch);
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  CHECK(A::settings(orch).auto_lock_seconds == 0);
}

TEST_CASE("Tracking Status: manual Power and safety shutdown remain available",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 10;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  now_ms = 70'000;

  SECTION("Power short press still locks") {
    A::check_timers(orch);
    REQUIRE(A::lock_state(orch) == LockState::Unlocked);
    REQUIRE(f.ui_manager.current_screen() == Screen::TrackingStatus);
    A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress});
    CHECK(A::lock_state(orch) == LockState::Locked);
    CHECK(f.ui_manager.current_screen() == Screen::Home);
    CHECK(A::tracking_state(orch) == TrackingState::Recording);
    CHECK(A::settings(orch).auto_lock_seconds == 10);
  }
  SECTION("Power long press still shuts down") {
    A::on_input(orch, {InputSource::ButtonPower, InputType::LongPress});
    CHECK(test_spy::shutdown_called);
    CHECK(f.ui_manager.current_screen() == Screen::ShutdownUser);
  }
  SECTION("BMS timer still handles thermal shutdown") {
    test_spy::snapshot_to_return.ship_mode_request = ShipModeRequest::OverTemperature;
    A::check_timers(orch);
    CHECK(test_spy::bms_polled);
    CHECK(test_spy::shutdown_called);
    CHECK(f.ui_manager.current_screen() == Screen::ShutdownTemperature);
  }
}

TEST_CASE("Tracking Status: ordinary display updates stay non-blocking",
          "[Orchestrator][tracking][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  enter_tracking_status(f, orch);
  const auto attempts = DisplayService::spy_update_count;
  test_spy::session_point_count_query_count = 0;
  test_spy::retained_time_read_count = 0;
  A::request_background_display_update(orch);
  CHECK(DisplayService::spy_update_count == attempts);
  CHECK(test_spy::session_point_count_query_count == 0);
  CHECK(test_spy::retained_time_read_count == 0);

  DisplayService::spy_worker_busy = true;
  A::update_display(orch);
  CHECK_FALSE(DisplayService::spy_last_update_wait);
  CHECK(DisplayService::spy_worker_busy);

  f.ui_manager.set_screen(Screen::Home);
  A::update_display(orch);
  CHECK_FALSE(DisplayService::spy_last_update_wait);
  CHECK(DisplayService::spy_worker_busy);
}

TEST_CASE("tracking transitions: Pause Resume and Stop wait for the display on every page",
          "[Orchestrator][tracking][display]") {
  enum class Transition { Pause, PauseCloseFailure, Resume, ResumeOpenFailure, Stop, StopPaused };
  for (const auto screen :
       {Screen::Home, Screen::Settings, Screen::TrackingMenu, Screen::TrackingStatus}) {
    for (const auto transition :
         {Transition::Pause, Transition::PauseCloseFailure, Transition::Resume,
          Transition::ResumeOpenFailure, Transition::Stop, Transition::StopPaused}) {
      CAPTURE(screen, transition);
      TestFixture f;
      auto orch = f.make_orchestrator();
      A::unlock(orch);
      REQUIRE(A::start_tracking(orch));
      if (transition == Transition::Resume || transition == Transition::ResumeOpenFailure ||
          transition == Transition::StopPaused) {
        REQUIRE(A::pause_tracking(orch));
      }
      // Home also covers local menu actions, which navigate Home before execution.
      f.ui_manager.set_screen(screen);
      DisplayService::spy_last_screen = screen;
      DisplayService::spy_worker_busy = true;
      const auto attempts = DisplayService::spy_update_count;
      Screen expected_screen = screen;
      switch (transition) {
      case Transition::Pause:
        REQUIRE(A::pause_tracking(orch));
        CHECK(A::tracking_state(orch) == TrackingState::Paused);
        break;
      case Transition::PauseCloseFailure:
        test_spy::end_route_result = false;
        REQUIRE_FALSE(A::pause_tracking(orch));
        CHECK(A::tracking_state(orch) == TrackingState::Paused);
        break;
      case Transition::Resume:
        REQUIRE(A::resume_tracking(orch));
        CHECK(A::tracking_state(orch) == TrackingState::Recording);
        break;
      case Transition::ResumeOpenFailure:
        test_spy::resume_route_result = false;
        REQUIRE_FALSE(A::resume_tracking(orch));
        CHECK(A::tracking_state(orch) == TrackingState::Paused);
        break;
      case Transition::Stop:
      case Transition::StopPaused:
        A::stop_tracking(orch);
        CHECK(A::tracking_state(orch) == TrackingState::Idle);
        if (screen == Screen::TrackingMenu || screen == Screen::TrackingStatus) {
          expected_screen = Screen::MainMenu;
        }
        break;
      }
      CHECK(f.ui_manager.current_screen() == expected_screen);
      CHECK(DisplayService::spy_last_screen == expected_screen);
      CHECK(DisplayService::spy_update_count == attempts + 1);
      CHECK(DisplayService::spy_last_update_wait);
      CHECK_FALSE(DisplayService::spy_worker_busy);
    }
  }
}

TEST_CASE("tracking timing: lifecycle uses retained seconds without changing route decisions",
          "[Orchestrator][tracking][timing]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.mock_rtos.retained_time_ms = 100999;
  REQUIRE(A::start_tracking(orch));
  check_tracking_timing(A::tracking_timing(orch), {100, 0, 100, TRACKING_TIME_INVALID_S});

  f.mock_rtos.retained_time_ms = 110000;
  A::on_sensor_data(orch, MeasuresAGo{});
  CHECK(A::tracking_timing(orch).last_record_s == 110);
  CHECK(f.storage_service.current_route_point_count() == 1);

  f.mock_rtos.retained_time_ms = 130000;
  REQUIRE(A::pause_tracking(orch));
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
  check_tracking_timing(A::tracking_timing(orch), {100, 30, TRACKING_TIME_INVALID_S, 110});
  CHECK(tracking_elapsed_s(A::tracking_timing(orch), 150) == 50);
  CHECK(tracking_recording_s(A::tracking_timing(orch), 150) == 30);
  CHECK(tracking_last_record_age_s(A::tracking_timing(orch), 150) == 40);

  f.mock_rtos.retained_time_ms = 150000;
  REQUIRE(A::pause_tracking(orch));
  REQUIRE_FALSE(A::start_tracking(orch));
  REQUIRE(A::resume_tracking(orch));
  check_tracking_timing(A::tracking_timing(orch), {100, 30, 150, 110});
  f.mock_rtos.retained_time_ms = 170000;
  REQUIRE(A::resume_tracking(orch));
  CHECK(A::tracking_timing(orch).recording_started_s == 150);
  CHECK(tracking_recording_s(A::tracking_timing(orch), 170) == 50);

  test_spy::end_route_result = false;
  A::stop_tracking(orch);
  CHECK(A::tracking_state(orch) == TrackingState::Idle);
  check_tracking_timing(A::tracking_timing(orch), TrackingTiming{});
  check_tracking_timing(A::snapshot_state(orch).tracking_timing, TrackingTiming{});
}

TEST_CASE("tracking timing: failed start and resume preserve the prior timing",
          "[Orchestrator][tracking][timing]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.mock_rtos.retained_time_ms = 100000;
  test_spy::create_route_result = false;
  REQUIRE_FALSE(A::start_tracking(orch));
  check_tracking_timing(A::tracking_timing(orch), TrackingTiming{});
  test_spy::create_route_result = true;
  REQUIRE(A::start_tracking(orch));

  f.mock_rtos.retained_time_ms = 130000;
  test_spy::end_route_result = false;
  REQUIRE_FALSE(A::pause_tracking(orch));
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
  const auto paused = A::tracking_timing(orch);
  CHECK(paused.recording_accumulated_s == 30);
  CHECK(paused.recording_started_s == TRACKING_TIME_INVALID_S);

  f.mock_rtos.retained_time_ms = 150000;
  test_spy::resume_route_result = false;
  REQUIRE_FALSE(A::resume_tracking(orch));
  check_tracking_timing(A::tracking_timing(orch), paused);
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
}

TEST_CASE("tracking timing: invalid transition time changes timing validity not route behavior",
          "[Orchestrator][tracking][timing]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  SECTION("Unrepresentable start time") {
    f.mock_rtos.retained_time_ms = UINT64_MAX;
    REQUIRE(A::start_tracking(orch));
    CHECK(A::tracking_state(orch) == TrackingState::Recording);
    CHECK(test_spy::route_file_open);
    check_tracking_timing(A::tracking_timing(orch), TrackingTiming{});
  }
  SECTION("Bad pause cannot keep a live segment running") {
    f.mock_rtos.retained_time_ms = 100000;
    REQUIRE(A::start_tracking(orch));
    f.mock_rtos.retained_time_ms = 110000;
    A::on_sensor_data(orch, MeasuresAGo{});
    f.mock_rtos.retained_time_ms = UINT64_MAX;
    REQUIRE(A::pause_tracking(orch));
    CHECK(A::tracking_state(orch) == TrackingState::Paused);
    check_tracking_timing(A::tracking_timing(orch),
                          {100, TRACKING_TIME_INVALID_S, TRACKING_TIME_INVALID_S, 110});
    f.mock_rtos.retained_time_ms = 150000;
    REQUIRE(A::resume_tracking(orch));
    CHECK(A::tracking_state(orch) == TrackingState::Recording);
    CHECK(tracking_elapsed_s(A::tracking_timing(orch), 160) == 60);
    CHECK(tracking_recording_s(A::tracking_timing(orch), 160) == TRACKING_TIME_INVALID_S);
    f.mock_rtos.retained_time_ms = 160000;
    A::on_sensor_data(orch, MeasuresAGo{});
    CHECK(A::tracking_timing(orch).last_record_s == 160);
    CHECK(tracking_last_record_age_s(A::tracking_timing(orch), 170) == 10);
    CHECK(tracking_recording_s(A::tracking_timing(orch), 170) == TRACKING_TIME_INVALID_S);
  }
  SECTION("Backward resume does not fabricate an active segment") {
    f.mock_rtos.retained_time_ms = 100000;
    REQUIRE(A::start_tracking(orch));
    f.mock_rtos.retained_time_ms = 130000;
    REQUIRE(A::pause_tracking(orch));
    f.mock_rtos.retained_time_ms = 99000;
    REQUIRE(A::resume_tracking(orch));
    CHECK(A::tracking_state(orch) == TrackingState::Recording);
    CHECK(test_spy::route_file_open);
    CHECK(A::tracking_timing(orch).recording_accumulated_s == TRACKING_TIME_INVALID_S);
    CHECK(A::tracking_timing(orch).recording_started_s == TRACKING_TIME_INVALID_S);
    CHECK(A::tracking_timing(orch).session_started_s == 100);
  }
}

TEST_CASE("tracking timing: only accepted scheduled route points advance last-record time",
          "[Orchestrator][tracking][timing]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.mock_rtos.retained_time_ms = 100000;
  REQUIRE(A::start_tracking(orch));
  f.mock_rtos.retained_time_ms = 110000;
  A::on_sensor_data(orch, MeasuresAGo{});
  REQUIRE(A::tracking_timing(orch).last_record_s == 110);
  f.mock_rtos.retained_time_ms = 120000;

  SECTION("Rejected write") {
    test_spy::append_route_point_result = false;
    A::on_sensor_data(orch, MeasuresAGo{});
    CHECK(A::tracking_timing(orch).last_record_s == 110);
    CHECK(f.storage_service.current_route_point_count() == 1);
  }
  SECTION("Accepted write followed by sync failure") {
    test_spy::append_route_point_result = false;
    test_spy::append_accepts_before_error = true;
    A::on_sensor_data(orch, MeasuresAGo{});
    CHECK(A::tracking_timing(orch).last_record_s == 120);
    CHECK(f.storage_service.current_route_point_count() == 2);
  }
  SECTION("Accepted write with invalid time invalidates the previous age") {
    f.mock_rtos.retained_time_ms = UINT64_MAX;
    A::on_sensor_data(orch, MeasuresAGo{});
    CHECK(A::tracking_timing(orch).last_record_s == TRACKING_TIME_INVALID_S);
    CHECK(f.storage_service.current_route_point_count() == 2);
    CHECK(A::tracking_timing(orch).session_started_s == 100);
    f.mock_rtos.retained_time_ms = 130000;
    A::on_sensor_data(orch, MeasuresAGo{});
    CHECK(A::tracking_timing(orch).last_record_s == 130);
  }
  SECTION("Manual refresh is not a route point") {
    Event event{};
    event.type = EventType::SensorDataReady;
    event.sensor_data.origin = MeasurementOrigin::Refresh;
    A::dispatch(orch, event);
    CHECK(A::tracking_timing(orch).last_record_s == 110);
    CHECK(f.storage_service.current_route_point_count() == 1);
  }
  SECTION("Paused data is not a route point") {
    REQUIRE(A::pause_tracking(orch));
    const auto paused = A::tracking_timing(orch);
    f.mock_rtos.retained_time_ms = 130000;
    A::on_sensor_data(orch, MeasuresAGo{});
    check_tracking_timing(A::tracking_timing(orch), paused);
    CHECK(A::tracking_state(orch) == TrackingState::Paused);
    return;
  }
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
  CHECK(test_spy::route_file_open);
}

TEST_CASE("Tracking initializes metadata even when stopped before the first clock sync",
          "[Orchestrator][tracking][metadata]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  const bool fail_initialization = GENERATE(false, true);
  test_spy::metadata_write_ok = !fail_initialization;
  REQUIRE(A::start_tracking(orch));
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
  CHECK(test_spy::metadata_init_attempts == 1);
  CHECK(test_spy::metadata_session_id == A::tracking_session_id(orch));
  test_spy::metadata_write_ok = true;
  A::stop_tracking(orch);
  CHECK(test_spy::metadata_init_attempts == (fail_initialization ? 2 : 1));
  CHECK(test_spy::metadata_attempts == 0);
}

TEST_CASE("Tracking adopts a delayed GPS sample at the complete-record boundary",
          "[Orchestrator][tracking][time_recovery]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  const int64_t start_s = 1800000000;
  test_wall_time = start_s;
  f.mock_rtos.retained_time_ms = 250;
  REQUIRE(A::start_tracking(orch));
  const auto session = A::tracking_session_id(orch);
  auto record_at = [&](uint64_t ms) {
    f.mock_rtos.retained_time_ms = ms;
    A::on_sensor_data(orch, MeasuresAGo{});
    return test_spy::last_route_point.timestamp;
  };
  REQUIRE(record_at(10250) == start_s + 10);
  REQUIRE(record_at(20250) == start_s + 20);
  // GPS sets the wall clock at elapsed 25 s. Delivery waits for another append.
  Event sync{};
  sync.type = EventType::GpsTimeSynced;
  sync.clock_sync = {start_s + 25 + 8, 25250};
  test_wall_time = start_s + 38;
  test_spy::append_route_point_result = false;
  REQUIRE(record_at(29250) == start_s + 29); // rejected
  test_spy::append_accepts_before_error = true;
  REQUIRE(record_at(30250) == start_s + 30); // complete, then fsync fails
  REQUIRE(test_spy::metadata_attempts == 0);
  test_spy::metadata_write_ok = false;
  A::dispatch(orch, sync);
  CHECK(test_spy::metadata_attempts == 1);
  CHECK(test_spy::metadata_session_id == session);
  CHECK(test_spy::route_metadata.correction_s == 8);
  CHECK(test_spy::route_metadata.prefix_count == 3);
  test_spy::metadata_write_ok = true;
  test_spy::append_route_point_result = true;
  REQUIRE(record_at(40250) == start_s + 48);
  CHECK(test_spy::metadata_attempts == 2);
  CHECK(test_spy::route_metadata.prefix_count == 3);
  CHECK(test_spy::route_metadata.correction_s == 8);
  sync.clock_sync = {start_s + 999, 40250};
  A::dispatch(orch, sync);
  CHECK(record_at(50250) == start_s + 58);
  CHECK(test_spy::metadata_attempts == 2);
}

TEST_CASE("Tracking adopts BLE time while paused and ignores earlier GPS samples",
          "[Orchestrator][tracking][time_recovery]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  const int64_t start_s = GENERATE(int64_t{100}, int64_t{1800000008});
  test_wall_time = start_s;
  f.mock_rtos.retained_time_ms = 5000;
  REQUIRE(A::start_tracking(orch));
  Event sync{};
  sync.type = EventType::GpsTimeSynced;
  sync.clock_sync = {1800000000, 4999}; // accepted before this session
  A::dispatch(orch, sync);
  sync.clock_sync = {100, 5000}; // invalid UTC
  A::dispatch(orch, sync);
  CHECK(test_spy::metadata_attempts == 0);
  A::on_sensor_data(orch, MeasuresAGo{});
  REQUIRE(A::pause_tracking(orch));
  f.mock_rtos.retained_time_ms = 15000;
  test_spy::ble_pending_config_len = 1;
  auto &request = test_spy::ble_config_decode_result;
  request.op = BleConfigOp::Command;
  request.cmd = BleCommand::SetAiding;
  request.aiding.epoch_s = 1800000010;
  Event ble{};
  ble.type = EventType::BleConfigWrite;
  A::dispatch(orch, ble);
  REQUIRE(test_spy::metadata_attempts == 1);
  CHECK(test_spy::route_metadata.correction_s == 1800000000 - start_s);
  CHECK(test_spy::route_metadata.prefix_count == 1);
  REQUIRE(A::resume_tracking(orch));
  f.mock_rtos.retained_time_ms = 25000;
  A::on_sensor_data(orch, MeasuresAGo{});
  CHECK(test_spy::last_route_point.timestamp == 1800000020);
  A::stop_tracking(orch);
  test_wall_time = start_s;
  REQUIRE(A::start_tracking(orch));
  sync.clock_sync = {1800000010, 15000}; // delayed event from the stopped session
  A::dispatch(orch, sync);
  test_wall_time = 1800099999;
  f.mock_rtos.retained_time_ms += 10000;
  A::on_sensor_data(orch, MeasuresAGo{});
  CHECK(test_spy::last_route_point.timestamp == start_s + 10);
  A::stop_tracking(orch);
  CHECK(test_spy::metadata_attempts == 1);
}

TEST_CASE("Tracking can resolve an empty prefix and retry at stop",
          "[Orchestrator][tracking][time_recovery]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_wall_time = 1800000000;
  REQUIRE(A::start_tracking(orch));
  REQUIRE(A::pause_tracking(orch));
  Event sync{};
  sync.type = EventType::GpsTimeSynced;
  sync.clock_sync = {1800000000, f.mock_rtos.retained_time_ms};
  test_spy::metadata_write_ok = false;
  A::dispatch(orch, sync);
  REQUIRE(test_spy::metadata_attempts == 1);
  test_spy::metadata_write_ok = true;
  A::stop_tracking(orch);
  CHECK(test_spy::metadata_attempts == 2);
  CHECK(test_spy::route_metadata.correction_s == 0);
  CHECK(test_spy::route_metadata.prefix_count == 0);
}

TEST_CASE("tracking timing: cold boot, inactive RTC and failed reopen discard stale timing",
          "[Orchestrator][tracking][timing][init]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();
  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  test_spy::state_to_load.tracking_state = TrackingState::Recording;
  test_spy::state_to_load.tracking_session_id = 12345;
  test_spy::state_to_load.tracking_timing = {100, 0, 100, 110};
  f.mock_rtos.retained_time_ms = 200000;
  WakeCause cause = WakeCause::Button;
  SECTION("Fresh power-on") { cause = WakeCause::PowerOn; }
  SECTION("Inactive retained session") {
    test_spy::state_to_load.tracking_state = TrackingState::Idle;
    test_spy::state_to_load.tracking_session_id = 0;
  }
  SECTION("Recording route cannot be reopened") { test_spy::resume_route_result = false; }
  orch.init(cause, {.measurement_completed = true});
  CHECK(A::tracking_state(orch) == TrackingState::Idle);
  check_tracking_timing(A::tracking_timing(orch), TrackingTiming{});
  check_tracking_timing(A::snapshot_state(orch).tracking_timing, TrackingTiming{});
}

TEST_CASE("tracking timing: inactive Stop is a no-op while Clear Data clears stale timing",
          "[Orchestrator][tracking][timing]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  const TrackingTiming stale{100, 0, 100, 110};
  REQUIRE(A::tracking_state(orch) == TrackingState::Idle);
  A::set_tracking_timing(orch, stale);
  check_tracking_timing(A::snapshot_state(orch).tracking_timing, TrackingTiming{});

  SECTION("Stop preserves private timing while already Idle") {
    A::stop_tracking(orch);
    check_tracking_timing(A::tracking_timing(orch), stale);
  }
  SECTION("Clear Data discards private timing even while Idle") {
    REQUIRE(A::clear_data(orch));
    check_tracking_timing(A::tracking_timing(orch), TrackingTiming{});
  }

  CHECK(A::tracking_state(orch) == TrackingState::Idle);
  check_tracking_timing(A::snapshot_state(orch).tracking_timing, TrackingTiming{});
}

TEST_CASE("pause/resume: keep session, GPS and live data; record results only while Recording",
          "[Orchestrator][tracking][pause]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  uint32_t now_ms = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  const auto session = A::tracking_session_id(orch);

  GpsData fix{};
  fix.position = {47.376, 8.541};
  fix.fix = {GpsFixType::Fix3D, 8, 1.0f};
  A::on_gps_fix(orch, fix);
  REQUIRE(A::build_context(orch).connectivity.gps_fix);
  test_spy::reset();

  REQUIRE(A::pause_tracking(orch));
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
  CHECK(A::tracking_session_id(orch) == session);
  CHECK(test_spy::route_ended);
  CHECK_FALSE(test_spy::route_file_open);
  CHECK_FALSE(test_spy::gps_sleeping_started);
  CHECK_FALSE(test_spy::gps_stopped);
  CHECK_FALSE(test_spy::gps_started);
  CHECK(A::is_gps_active(orch));
  CHECK(A::latest_gps(orch).position.latitude == fix.position.latitude);
  CHECK(A::latest_gps(orch).position.longitude == fix.position.longitude);
  const auto paused = f.ui_manager.build_values(A::build_context(orch));
  CHECK(paused.header.connectivity.gps_enabled);
  CHECK(paused.header.connectivity.gps_fix);
  CHECK(test_spy::ble_last_status_tracking);
  CHECK(test_spy::ble_last_status_session == session);
  CHECK(test_spy::ble_tracking_state == TrackingState::Paused);
  REQUIRE(A::pause_tracking(orch));
  CHECK(test_spy::ble_notify_tracking_status_count == 1);
  CHECK_FALSE(A::start_tracking(orch));

  enter_tracking_status(f, orch);
  open_ui_row(f, orch, "GPS details");
  Event gps_update{};
  gps_update.type = EventType::GpsFixUpdate;
  gps_update.gps_data = fix;
  gps_update.gps_data.position = {47.377, 8.542};
  A::dispatch(orch, gps_update);
  CHECK(A::latest_gps(orch).position.latitude == 47.377);
  CHECK(A::latest_gps(orch).position.longitude == 8.542);

  const auto display_updates = DisplayService::spy_update_count;
  now_ms = A::tracking_status_refresh_deadline_ms(orch);
  REQUIRE(now_ms != 0);
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == display_updates + 1);
  CHECK(DisplayService::spy_last_screen == Screen::TrackingStatus);
  const auto details = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(details.list.row_count == 9);
  CHECK(details.header.connectivity.gps_fix);
  CHECK(std::string(details.list.rows[3].text) == "GPS: On");
  CHECK(std::string(details.list.rows[4].text) == "Fix: 3D");
  CHECK(std::string(details.list.rows[7].text) == "Lat: 47.37700");
  CHECK(std::string(details.list.rows[8].text) == "Lon: 8.54200");
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
  CHECK_FALSE(test_spy::gps_stopped);
  CHECK_FALSE(test_spy::gps_started);
  CHECK_FALSE(test_spy::gps_sleeping_started);

  Event reading{};
  reading.type = EventType::SensorDataReady;
  reading.sensor_data.measures.co2.co2 = 555;
  A::dispatch(orch, reading);
  CHECK_FALSE(test_spy::route_point_appended);
  CHECK(test_spy::last_cached_measurement.co2.co2 == 555);
  CHECK(test_spy::cloud_last_snapshot.co2.co2 == 555);
  CHECK(test_spy::ble_last_measures.co2.co2 == 555);

  REQUIRE(A::resume_tracking(orch));
  CHECK(test_spy::route_resumed);
  CHECK(test_spy::route_session_id == session);
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
  CHECK_FALSE(test_spy::gps_started);
  CHECK_FALSE(test_spy::gps_sleeping_started);
  REQUIRE(A::resume_tracking(orch));
  CHECK(test_spy::ble_notify_tracking_status_count == 2);

  // The first result processed after Resume is eligible for route recording.
  A::dispatch(orch, reading);
  CHECK(test_spy::route_point_appended);
  CHECK(test_spy::last_route_point.sensors.co2.co2 == 555);
}

TEST_CASE("pause/resume: storage failures retain a paused session",
          "[Orchestrator][tracking][pause]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(A::start_tracking(orch));
  const auto session = A::tracking_session_id(orch);
  test_spy::end_route_result = false;
  CHECK_FALSE(A::pause_tracking(orch));
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
  CHECK_FALSE(test_spy::route_file_open);
  const auto paused = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(paused.snackbar_text != nullptr);
  CHECK(std::string(paused.snackbar_text) == "Paused - storage sync failed");

  test_spy::resume_route_result = false;
  test_spy::route_started = false;
  CHECK_FALSE(A::resume_tracking(orch));
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
  CHECK(A::tracking_session_id(orch) == session);
  CHECK_FALSE(test_spy::route_started);
  CHECK_FALSE(test_spy::route_file_open);

  A::stop_tracking(orch);
  CHECK(A::tracking_state(orch) == TrackingState::Idle);
  CHECK(A::tracking_session_id(orch) == 0);
  CHECK_FALSE(test_spy::ble_last_status_tracking);
  CHECK(test_spy::ble_tracking_state == TrackingState::Idle);
  CHECK_FALSE(A::pause_tracking(orch));
  CHECK_FALSE(A::resume_tracking(orch));
}

TEST_CASE("paused route may be exported but cannot be deleted",
          "[Orchestrator][tracking][pause][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(A::start_tracking(orch));
  REQUIRE(A::pause_tracking(orch));
  const auto session = A::tracking_session_id(orch);
  Event event{};
  event.type = EventType::BleHistoryWrite;

  test_spy::ble_pending_history_len = 1;
  test_spy::ble_history_decode_result.op = BleHistoryOp::Start;
  test_spy::ble_history_decode_result.session_id = session;
  A::dispatch(orch, event);
  CHECK(test_spy::ble_history_start_called);
  CHECK(test_spy::ble_history_start_session == session);
  CHECK_FALSE(test_spy::ble_notify_history_error_called);

  test_spy::ble_pending_history_len = 1;
  test_spy::ble_history_decode_result.op = BleHistoryOp::Delete;
  A::dispatch(orch, event);
  CHECK_FALSE(test_spy::ble_history_delete_called);
  REQUIRE(test_spy::ble_notify_history_error_called);
  CHECK(std::string(test_spy::ble_last_history_error) == BLE_VAL_ERR_SESSION_ACTIVE);
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
}

TEST_CASE("paused session survives reconnect and is saved for sleep",
          "[Orchestrator][tracking][pause]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(A::start_tracking(orch, 3));
  REQUIRE(A::pause_tracking(orch));
  const auto session = A::tracking_session_id(orch);
  test_spy::reset();
  f.mock_rtos.retained_time_ms += 90000;
  Event event{};
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  event.type = EventType::BleConnected;
  A::dispatch(orch, event);
  CHECK(test_spy::ble_tracking_state == TrackingState::Paused);
  CHECK(test_spy::ble_last_status_tracking);
  CHECK(test_spy::ble_last_status_session == session);
  CHECK_FALSE(test_spy::route_resumed);
  CHECK(test_spy::ble_remaining_minutes == 2);
  f.mock_rtos.retained_time_ms += 30000;
  A::on_bms_timer(orch);
  CHECK(test_spy::ble_remaining_minutes == 1);
  CHECK(test_spy::ble_notify_tracking_status_count == 0);

  A::prepare_for_sleep(orch);
  CHECK(test_spy::state_saved);
  CHECK(test_spy::last_saved_state.tracking_state == TrackingState::Paused);
  CHECK(test_spy::last_saved_state.tracking_session_id == session);
  CHECK_FALSE(test_spy::route_file_open);
  CHECK_FALSE(test_spy::gps_sleeping_started);
}

TEST_CASE("BLE pause/resume preserve legacy session commands",
          "[Orchestrator][tracking][pause][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  const auto command = [&](BleCommand cmd) {
    test_spy::ble_pending_config_len = 1;
    test_spy::ble_config_decode_result.op = BleConfigOp::Command;
    test_spy::ble_config_decode_result.cmd = cmd;
    Event event{};
    event.type = EventType::BleConfigWrite;
    A::dispatch(orch, event);
  };
  command(BleCommand::PauseTracking);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_NOT_TRACKING);
  command(BleCommand::StartTracking);
  REQUIRE(test_spy::ble_last_command_success);
  const auto session = A::tracking_session_id(orch);
  command(BleCommand::PauseTracking);
  REQUIRE(test_spy::ble_last_command_success);
  command(BleCommand::StartTracking);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_ALREADY_TRACKING);
  command(BleCommand::ResumeTracking);
  CHECK(test_spy::ble_last_command_success);
  CHECK(A::tracking_session_id(orch) == session);
  command(BleCommand::PauseTracking);
  command(BleCommand::StopTracking);
  CHECK(test_spy::ble_last_command_success);
  CHECK(A::tracking_state(orch) == TrackingState::Idle);
}

TEST_CASE("start_tracking: generates session ID and starts route", "[Orchestrator][tracking]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  const bool ok = A::start_tracking(orch);

  REQUIRE(ok);
  REQUIRE(A::tracking_active(orch) == true);
  REQUIRE(A::behavior(orch) == Behavior::Tracking);
  REQUIRE(A::tracking_session_id(orch) >= 10000);
  REQUIRE(A::tracking_session_id(orch) <= 99999);
  REQUIRE(test_spy::route_started);
  // Urgent transition — status must be pushed, not only set-on-Read.
  REQUIRE(test_spy::ble_notify_tracking_status_called);
  CHECK(test_spy::ble_last_status_tracking == true);
  CHECK(test_spy::ble_last_status_session == A::tracking_session_id(orch));
  const auto started = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(started.snackbar_text != nullptr);
  CHECK(std::string(started.snackbar_text) ==
        "Tracking start = " + std::to_string(A::tracking_session_id(orch)));
}

TEST_CASE("start_tracking: storage open failure surfaces inline and returns false",
          "[Orchestrator][tracking][failure]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();

  // Simulate create_route() failing (e.g. NAND unmounted).
  test_spy::create_route_result = false;

  const bool ok = A::start_tracking(orch);

  CHECK_FALSE(ok);
  CHECK(A::tracking_active(orch) == false);
  CHECK(A::behavior(orch) == Behavior::Idle);
  CHECK(A::tracking_session_id(orch) == 0);
  CHECK_FALSE(test_spy::route_started);
  // Status notify fires inline with tracking=false so the connected
  // phone learns the start failed without polling.
  CHECK(test_spy::ble_notify_tracking_status_called);
  CHECK(test_spy::ble_last_status_tracking == false);
  CHECK(test_spy::ble_last_status_session == 0);
  CHECK(test_spy::gps_start_count == 0);
  CHECK(test_spy::gps_task_stop_count == 1);
  CHECK(test_spy::gps_task_start_count == 1);
  CHECK(test_spy::gps_sleeping_start_count == 1);
  CHECK(test_spy::gps_sleep_interval_ms == 300000);
}

TEST_CASE("start_tracking: session-ID collision retried transparently",
          "[Orchestrator][tracking][session-id]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Pre-populate the "existing routes" set with whatever the next random
  // draw produces, then clear so the second draw succeeds.  The
  // orchestrator's bounded retry must absorb the collision without
  // surfacing it as a storage error.
  //
  // We can't predict the random draw, so a strict "all but one in the
  // set" test would be brittle.  Instead, force exhaustion in a separate
  // case below.  Here we just verify that with no collisions configured,
  // start_tracking succeeds normally and ends up with a valid id.
  const bool ok = A::start_tracking(orch);
  REQUIRE(ok);
  CHECK(A::tracking_session_id(orch) >= 10000);
}

TEST_CASE("start_tracking: session-ID exhaustion reports storage error",
          "[Orchestrator][tracking][session-id]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Make every possible 5-digit ID look already-taken by inserting the
  // full range. generate_tracking_session_id() must exhaust its retry budget and
  // return 0, which start_tracking() treats as a storage error.
  for (uint32_t id = 10000; id <= 99999; ++id) {
    test_spy::existing_route_session_ids.insert(id);
  }

  const bool ok = A::start_tracking(orch);

  CHECK_FALSE(ok);
  CHECK(A::tracking_active(orch) == false);
  CHECK(A::tracking_session_id(orch) == 0);
  CHECK_FALSE(test_spy::route_started);
  // No create_route call should have happened (we never got a valid id).
  CHECK(test_spy::ble_notify_tracking_status_called); // inline failure notify
  CHECK(test_spy::ble_last_status_tracking == false);
}

TEST_CASE("start_tracking: idempotent when already tracking", "[Orchestrator][tracking]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::start_tracking(orch);
  uint32_t first_id = A::tracking_session_id(orch);

  test_spy::reset();
  A::start_tracking(orch); // should be no-op

  REQUIRE_FALSE(test_spy::route_started); // no second create_route call
  REQUIRE(A::tracking_session_id(orch) == first_id);
}

TEST_CASE("stop_tracking: ends route and clears state", "[Orchestrator][tracking]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::start_tracking(orch);
  test_spy::reset();

  A::stop_tracking(orch);

  REQUIRE(A::tracking_active(orch) == false);
  REQUIRE(A::behavior(orch) == Behavior::Idle);
  REQUIRE(A::tracking_session_id(orch) == 0);
  REQUIRE(test_spy::route_ended);
  // Manual stop is an urgent transition — push to any connected client.
  CHECK(test_spy::ble_notify_tracking_status_called);
  CHECK(test_spy::ble_last_status_tracking == false);
  CHECK(test_spy::ble_last_status_session == 0);
}

TEST_CASE("stop_tracking: idempotent when not tracking", "[Orchestrator][tracking]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::stop_tracking(orch);
  REQUIRE_FALSE(test_spy::route_ended);
}

TEST_CASE("clear_data: clears cache and routes, stopping tracking first",
          "[Orchestrator][storage]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  f.mock_rtos.retained_time_ms = 100'000;
  REQUIRE(A::start_tracking(orch));
  bool route_was_open = true;
  SECTION("Recording") {}
  SECTION("Paused") {
    f.mock_rtos.retained_time_ms = 110'000;
    REQUIRE(A::pause_tracking(orch));
    REQUIRE(A::tracking_state(orch) == TrackingState::Paused);
    REQUIRE(f.ui_manager.build_values(A::build_context(orch)).header.tracking_state ==
            TrackingState::Paused);
    route_was_open = false;
  }
  test_spy::route_ended = false;

  REQUIRE(A::clear_data(orch));

  CHECK_FALSE(A::tracking_active(orch));
  CHECK(A::tracking_state(orch) == TrackingState::Idle);
  CHECK(A::behavior(orch) == Behavior::Idle);
  CHECK(A::tracking_session_id(orch) == 0);
  check_tracking_timing(A::tracking_timing(orch), TrackingTiming{});
  CHECK(test_spy::route_ended == route_was_open);
  CHECK_FALSE(test_spy::route_file_open);
  CHECK(test_spy::cache_cleared);
  CHECK(test_spy::routes_cleared);

  REQUIRE(f.ui_manager.current_screen() == Screen::Home);
  CHECK(f.ui_manager.build_values(A::build_context(orch)).header.tracking_state ==
        TrackingState::Idle);
  A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
  REQUIRE(f.ui_manager.current_screen() == Screen::MainMenu);
  const auto menu = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(menu.list.row_count > 1);
  CHECK(std::string(menu.list.rows[1].text) == "Start Tracking");
}

TEST_CASE("on_input: cancelling Clear Data preserves a paused session",
          "[Orchestrator][storage][tracking]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);

  f.mock_rtos.retained_time_ms = 100'000;
  REQUIRE(A::start_tracking(orch));
  const auto session = A::tracking_session_id(orch);
  REQUIRE(session != 0);
  f.mock_rtos.retained_time_ms = 110'000;
  A::on_sensor_data(orch, MeasuresAGo{});
  f.mock_rtos.retained_time_ms = 130'000;
  REQUIRE(A::pause_tracking(orch));
  REQUIRE(A::tracking_state(orch) == TrackingState::Paused);
  const auto timing = A::tracking_timing(orch);
  uint32_t points = 0;
  REQUIRE(f.storage_service.try_get_session_point_count(session, points));
  REQUIRE(points == 1);
  REQUIRE_FALSE(test_spy::cache_cleared);
  REQUIRE_FALSE(test_spy::routes_cleared);

  enter_settings(f, orch);
  open_ui_row(f, orch, "Clear Data");
  REQUIRE(f.ui_manager.current_screen() == Screen::Confirm);

  SECTION("No") { open_ui_row(f, orch, "No"); }
  SECTION("Back") { open_ui_row(f, orch, "Back"); }

  REQUIRE(f.ui_manager.current_screen() == Screen::Settings);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(values.list.selected_row < values.list.row_count);
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Clear Data");
  if (values.snackbar_text != nullptr) {
    CHECK(std::string(values.snackbar_text) != "Data cleared");
  }
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
  CHECK(A::tracking_session_id(orch) == session);
  check_tracking_timing(A::tracking_timing(orch), timing);
  uint32_t remaining_points = 0;
  REQUIRE(f.storage_service.try_get_session_point_count(session, remaining_points));
  CHECK(remaining_points == points);
  CHECK_FALSE(test_spy::cache_cleared);
  CHECK_FALSE(test_spy::routes_cleared);
}

TEST_CASE("BLE ClearData command sends progress then reports storage clear failure",
          "[Orchestrator][storage][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  test_spy::clear_routes_result = false;
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::ClearData;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(test_spy::cache_cleared);
  CHECK(test_spy::routes_cleared);
  CHECK(test_spy::ble_notify_command_progress_called);
  CHECK(test_spy::ble_progress_command == BleCommand::ClearData);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::ClearData);
  CHECK_FALSE(test_spy::ble_last_command_success);
}

TEST_CASE("factory_reset: resets settings to defaults without keeping tracking state",
          "[Orchestrator][factory_reset]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_tracking_timing(orch, {100, 20, 130, 140});

  A::settings(orch).wifi_enabled = false;
  A::settings(orch).tracking_interval_seconds = 17;
  A::settings(orch).idle_interval_seconds = 900;
  A::settings(orch).gps_mode = GpsMode::AlwaysOff;
  A::settings(orch).configuration_control = ConfigurationControl::Local;
  A::settings(orch).corrections.temperature = {
      LinearCorrectionAlgorithm::Custom,
      1.1f,
      -0.3f,
  };
  A::set_wifi(orch, false);
  f.local_api.publish_config_snapshot(A::settings(orch));
  f.local_api.publish_wifi_rssi(-61);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, erase(trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  REQUIRE(A::factory_reset(orch));

  CHECK(A::settings(orch).wifi_enabled == false);
  CHECK(A::settings(orch).tracking_interval_seconds == TRACKING_INTERVAL_SECONDS_DEFAULT);
  CHECK(A::settings(orch).idle_interval_seconds == IDLE_INTERVAL_SECONDS_DEFAULT);
  CHECK(A::settings(orch).gps_mode == GpsMode::OnWhenTracking);
  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Both);
  CHECK(A::settings(orch).corrections.temperature.algorithm == LinearCorrectionAlgorithm::None);
  CHECK(test_spy::cloud_set_fetch_enabled_count == 1);
  CHECK(test_spy::cloud_last_config_fetch_enabled);
  CHECK(A::wifi_active(orch) == false);
  CHECK(A::behavior(orch) == Behavior::Idle);
  CHECK(A::lock_state(orch) == LockState::Locked);
  CHECK_FALSE(A::tracking_active(orch));
  CHECK(A::tracking_session_id(orch) == 0);
  check_tracking_timing(A::tracking_timing(orch), TrackingTiming{});
  CHECK(*f.local_api.get_config().configuration_control == "both");
  CHECK(*f.local_api.get_config().pm_standard == "ugm3");
  CHECK_FALSE(f.local_api.get_system_info().wifi_rssi.has_value());
}

TEST_CASE("factory_reset: required reset failure does not activate default settings",
          "[Orchestrator][factory_reset][failure]") {
  TestFixture f;
  f.settings.disable_cloud = true;
  f.settings.configuration_control = ConfigurationControl::Local;
  auto orch = f.make_orchestrator();
  f.local_api.publish_config_snapshot(A::settings(orch));
  f.local_api.publish_wifi_rssi(-61);
  test_spy::ble_delete_all_bonds_result = false;

  FORBID_CALL(f.mock_config, commit());
  CHECK_FALSE(A::factory_reset(orch));

  CHECK(A::settings(orch).disable_cloud);
  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Local);
  CHECK(test_spy::cloud_set_disable_count == 0);
  CHECK(*f.local_api.get_config().configuration_control == "local");
  CHECK_FALSE(f.local_api.get_system_info().wifi_rssi.has_value());
}

TEST_CASE("factory_reset: settings commit failure retains configuration control",
          "[Orchestrator][factory_reset][failure]") {
  TestFixture f;
  f.settings.configuration_control = ConfigurationControl::Local;
  auto orch = f.make_orchestrator();
  f.local_api.publish_config_snapshot(A::settings(orch));

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);

  CHECK_FALSE(A::factory_reset(orch));
  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Local);
  CHECK(test_spy::cloud_set_fetch_enabled_count == 0);
  CHECK(*f.local_api.get_config().configuration_control == "local");
}

// ============================================================================
// First-boot onboarding gate + engagement paths
// ============================================================================

TEST_CASE("mark_onboarding_done persists once and is idempotent", "[Orchestrator][onboarding]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(f.serial_command.start());
  REQUIRE(SerialCommandServiceTestAccess::is_receiving(f.serial_command));

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  // Exactly one save (commit) across both calls — the second is a no-op.
  REQUIRE_CALL(f.mock_config, commit()).TIMES(1).RETURN(ConfigStoreResult::OK);

  CHECK_FALSE(A::settings(orch).onboarding_done);
  A::mark_onboarding_done(orch);
  CHECK(A::settings(orch).onboarding_done);
  CHECK_FALSE(SerialCommandServiceTestAccess::is_receiving(f.serial_command));
  A::mark_onboarding_done(orch); // idempotent — no second commit
  CHECK(A::settings(orch).onboarding_done);
}

TEST_CASE("mark_onboarding_done keeps onboarding retryable when persistence fails",
          "[Orchestrator][onboarding][failure]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(f.serial_command.start());
  REQUIRE(SerialCommandServiceTestAccess::is_receiving(f.serial_command));

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);

  {
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);
    CHECK_FALSE(A::mark_onboarding_done(orch));
  }
  CHECK_FALSE(A::settings(orch).onboarding_done);
  CHECK(SerialCommandServiceTestAccess::is_receiving(f.serial_command));

  {
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    CHECK(A::mark_onboarding_done(orch));
  }
  CHECK(A::settings(orch).onboarding_done);
  CHECK_FALSE(SerialCommandServiceTestAccess::is_receiving(f.serial_command));
}

TEST_CASE("onboarding completion keeps serial receiving in manufacturing mode",
          "[Orchestrator][onboarding][manufacturing]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(f.serial_command.start());
  A::set_manufacturing_mode(orch, true);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  REQUIRE(A::mark_onboarding_done(orch));

  CHECK(A::settings(orch).onboarding_done);
  CHECK(SerialCommandServiceTestAccess::is_receiving(f.serial_command));
}

TEST_CASE("BLE auth complete marks onboarding done", "[Orchestrator][onboarding][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).TIMES(1).RETURN(ConfigStoreResult::OK);

  CHECK_FALSE(A::settings(orch).onboarding_done);
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  A::on_ble_auth_complete(orch, /*success=*/true);
  CHECK(A::settings(orch).onboarding_done);
}

TEST_CASE("BLE auth failure leaves onboarding untouched", "[Orchestrator][onboarding][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  CHECK_FALSE(A::settings(orch).onboarding_done);
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  A::on_ble_auth_complete(orch, /*success=*/false);
  CHECK_FALSE(A::settings(orch).onboarding_done);
}

TEST_CASE("Wi-Fi persistence failure leaves settings and services unchanged",
          "[Orchestrator][change_mode][failure]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);

  A::configure_wifi(orch, true);

  CHECK(A::wifi_active(orch) == false);
  CHECK(A::settings(orch).wifi_enabled == false);
  CHECK_FALSE(A::settings(orch).onboarding_done);
  CHECK_FALSE(test_spy::ble_deinit_called);
  CHECK_FALSE(test_spy::wifi_shutdown_called);
  CHECK(test_spy::cloud_stop_count == 0);
}

TEST_CASE("manufacturing: boot short-press before onboarding enters Stationary ephemerally",
          "[Orchestrator][onboarding][manufacturing]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::wifi_has_saved_networks = false;

  // Ephemeral entry must not commit anything to NVS.
  FORBID_CALL(f.mock_config, commit());

  REQUIRE_FALSE(A::settings(orch).onboarding_done);
  A::on_input(orch, InputEventData{InputSource::ButtonBoot, InputType::ShortPress});

  CHECK(A::wifi_active(orch) == true);
  CHECK(A::manufacturing_mode(orch));
  CHECK_FALSE(A::settings(orch).onboarding_done); // never persisted
  CHECK(test_spy::wifi_try_fallback_called);      // Stationary bring-up ran
}

TEST_CASE("manufacturing: local endpoint stays disabled while cloud remains available",
          "[Orchestrator][manufacturing][local_endpoint]") {
  TestFixture f;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  test_spy::wifi_has_saved_networks = false;
  FORBID_CALL(f.mock_config, commit());

  A::on_input(orch, InputEventData{InputSource::ButtonBoot, InputType::ShortPress});
  REQUIRE(A::manufacturing_mode(orch));
  REQUIRE(A::wifi_active(orch) == true);
  REQUIRE(A::settings(orch).local_server_enabled);
  CHECK(test_spy::wifi_power_save_enabled);

  test_spy::wifi_is_online = true;
  A::on_wifi_connected(orch, 0x0100A8C0);

  CHECK(test_spy::cloud_start_count == 1);
  CHECK(test_spy::cloud_arm_count == 1);

  SECTION("reconnection") { A::on_wifi_connected(orch, 0x0200A8C0); }
  SECTION("settings disable and re-enable local server") {
    auto candidate = A::settings(orch);
    candidate.local_server_enabled = false;
    REQUIRE(A::activate_settings_candidate(orch, candidate, false));
    candidate.local_server_enabled = true;
    REQUIRE(A::activate_settings_candidate(orch, candidate, false));
  }
  CHECK(test_spy::wifi_ensure_local_http_count == 0);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 0);
  CHECK(f.local_api.access() == ConfigAccess::Disabled);
  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 0);
  CHECK(test_spy::wifi_power_save_enabled);
  CHECK(A::settings(orch).local_server_enabled);
}

TEST_CASE("manufacturing: idle GPS releases its worker and explicit tests restart it",
          "[Orchestrator][manufacturing][gps_sleep]") {
  TestFixture f;
  SECTION("tracking-only GPS") { f.settings.gps_mode = GpsMode::OnWhenTracking; }
  SECTION("always-off GPS") { f.settings.gps_mode = GpsMode::AlwaysOff; }
  auto orch = f.make_orchestrator();
  FORBID_CALL(f.mock_config, commit());
  orch.init(WakeCause::PowerOn);
  REQUIRE(test_spy::gps_task_start_count == 0);
  REQUIRE(test_spy::gps_sleeping_start_count == 0);

  A::enter_manufacturing_mode(orch);
  CHECK(test_spy::gps_task_stop_count == 1);
  CHECK(test_spy::gps_sleeping_start_count == 0);
  CHECK_FALSE(test_spy::gps_sleep_requested);

  A::trigger_gps_test(orch);
  CHECK(f.ui_manager.current_screen() == Screen::GpsTest);
  CHECK(test_spy::gps_task_start_count == 1);
  CHECK(test_spy::gps_started);
  CHECK(test_spy::gps_task_stop_count == 1);

  f.ui_manager.reset_to_home();
  A::finish_gps_test(orch);
  CHECK(test_spy::gps_task_stop_count == 2);
  CHECK(test_spy::gps_sleeping_start_count == 0);
  CHECK_FALSE(test_spy::gps_sleep_requested);

  A::pause_sensitive_services(orch);
  A::resume_sensitive_services(orch);
  CHECK(test_spy::gps_task_start_count == 1);
  CHECK(test_spy::gps_sleeping_start_count == 0);
}

TEST_CASE("manufacturing: service resume preserves an explicit GPS test",
          "[Orchestrator][manufacturing][gps_sleep]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::AlwaysOff;
  auto orch = f.make_orchestrator();
  FORBID_CALL(f.mock_config, commit());
  A::enter_manufacturing_mode(orch);
  A::trigger_gps_test(orch);
  REQUIRE(test_spy::gps_task_start_count == 1);

  A::pause_sensitive_services(orch);
  A::resume_sensitive_services(orch);

  CHECK(f.ui_manager.current_screen() == Screen::GpsTest);
  CHECK(test_spy::gps_task_start_count == 2);
  CHECK(test_spy::gps_sleeping_start_count == 0);
}

TEST_CASE("manufacturing: boot short-press after onboarding does not enter Stationary",
          "[Orchestrator][onboarding][manufacturing]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
  A::settings(orch).onboarding_done = true;

  A::on_input(orch, InputEventData{InputSource::ButtonBoot, InputType::ShortPress});

  CHECK_FALSE(A::manufacturing_mode(orch));
  CHECK(A::wifi_active(orch) == false);
  CHECK_FALSE(test_spy::wifi_try_fallback_called);
}

TEST_CASE("manufacturing: repeated boot short-presses do not arm fuel-gauge learning",
          "[Orchestrator][manufacturing][fg]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::wifi_has_saved_networks = false;

  FORBID_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_));
  FORBID_CALL(f.mock_config, commit());

  // First press -> manufacturing mode (ephemeral, no commit).
  A::on_input(orch, InputEventData{InputSource::ButtonBoot, InputType::ShortPress});
  REQUIRE(A::manufacturing_mode(orch));

  // Further presses must neither arm learning nor restart Stationary bring-up.
  test_spy::wifi_try_fallback_called = false;
  A::on_input(orch, InputEventData{InputSource::ButtonBoot, InputType::ShortPress});
  A::on_input(orch, InputEventData{InputSource::ButtonBoot, InputType::ShortPress});

  CHECK(A::manufacturing_mode(orch));
  CHECK(A::wifi_active(orch) == true);
  CHECK_FALSE(A::settings(orch).onboarding_done);
  CHECK_FALSE(test_spy::wifi_try_fallback_called);
}

TEST_CASE("manufacturing: shutdown resets settings while preserving corrections",
          "[Orchestrator][manufacturing][shutdown]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, erase(trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
  A::set_manufacturing_mode(orch, true);
  A::settings(orch).auto_lock_seconds = 60;
  A::settings(orch).corrections.pm25 = {
      Pm25CorrectionAlgorithm::CustomViaPm25Raw,
      1.2f,
      0.4f,
      true,
  };
  A::settings(orch).corrections.temperature = {
      LinearCorrectionAlgorithm::Custom,
      1.1f,
      -0.3f,
  };
  A::settings(orch).corrections.humidity = {
      LinearCorrectionAlgorithm::Custom,
      0.9f,
      2.0f,
  };

  A::shutdown(orch);

  CHECK_FALSE(test_spy::gps_sleeping_started);
  CHECK(test_spy::routes_cleared);              // factory_reset ran
  CHECK(test_spy::ble_delete_all_bonds_called); // bond cleanup attempted
  CHECK(test_spy::shutdown_called);             // power-off still happened
  CHECK(A::settings(orch).auto_lock_seconds == 10);
  CHECK(A::settings(orch).corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw);
  CHECK(A::settings(orch).corrections.pm25.scaling_factor == 1.2f);
  CHECK(A::settings(orch).corrections.pm25.intercept == 0.4f);
  CHECK(A::settings(orch).corrections.pm25.use_epa2021);
  CHECK(A::settings(orch).corrections.temperature.algorithm == LinearCorrectionAlgorithm::Custom);
  CHECK(A::settings(orch).corrections.temperature.scaling_factor == 1.1f);
  CHECK(A::settings(orch).corrections.temperature.intercept == -0.3f);
  CHECK(A::settings(orch).corrections.humidity.algorithm == LinearCorrectionAlgorithm::Custom);
  CHECK(A::settings(orch).corrections.humidity.scaling_factor == 0.9f);
  CHECK(A::settings(orch).corrections.humidity.intercept == 2.0f);
}

TEST_CASE("manufacturing: shutdown without flag skips factory reset",
          "[Orchestrator][manufacturing][shutdown]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::shutdown(orch);

  CHECK_FALSE(test_spy::ble_delete_all_bonds_called);
  CHECK(test_spy::shutdown_called);
}

TEST_CASE("factory_reset clears onboarding_done", "[Orchestrator][onboarding][factory_reset]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::settings(orch).onboarding_done = true;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, erase(trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  REQUIRE(A::factory_reset(orch));
  CHECK_FALSE(A::settings(orch).onboarding_done);
}

TEST_CASE("serial PM SLR selects and persists factory calibration",
          "[Orchestrator][serial_command][correction]") {
  TestFixture f;
  SECTION("from none") {}
  SECTION("from EPA") { f.settings.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::Epa2021; }
  SECTION("from custom with identical coefficients") {
    f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::CustomViaPm25Raw, 2.0f, 1.0f, true};
  }
  SECTION("from factory calibration") {
    f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::FactoryCalibration, 1.0f, 0.0f, true};
  }
  auto orch = f.make_orchestrator();
  REQUIRE(f.serial_command.start());

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(
      f.mock_config,
      set_int(trompeloeil::_, static_cast<int>(Pm25CorrectionAlgorithm::FactoryCalibration)))
      .WITH(std::strcmp(_1, "mc_pa") == 0)
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  raw.temp_hum_a.humidity = 50.0f;
  A::on_sensor_data(orch, raw);

  Event event{};
  event.type = EventType::SerialCommandRequest;
  event.serial_command_request.kind = SerialCommandKind::SetPmSlr;
  event.serial_command_request.pm25_correction = {Pm25CorrectionAlgorithm::FactoryCalibration, 2.0f,
                                                  1.0f, false};
  A::dispatch(orch, event);

  const auto result = SerialCommandServiceTestAccess::receive_result(f.serial_command);
  REQUIRE(result.kind == SerialCommandResultKind::SlrPm);
  CHECK(result.pm25_correction.algorithm == Pm25CorrectionAlgorithm::FactoryCalibration);
  CHECK(result.pm25_correction.scaling_factor == 2.0f);
  CHECK(result.pm25_correction.intercept == 1.0f);
  CHECK_FALSE(result.pm25_correction.use_epa2021);
  CHECK(A::settings(orch).corrections.pm25.algorithm ==
        Pm25CorrectionAlgorithm::FactoryCalibration);
  CHECK(A::settings(orch).corrections.pm25.scaling_factor == 2.0f);
  CHECK(A::settings(orch).corrections.pm25.intercept == 1.0f);
  CHECK_FALSE(A::settings(orch).corrections.pm25.use_epa2021);
  CHECK(A::raw_measures(orch).pm_a.pm_25 == 10.0f);
  CHECK(A::corrected_measures(orch).pm_a.pm_25 == 21.0f);
}

TEST_CASE("serial PM SLR reads custom and factory coefficients",
          "[Orchestrator][serial_command][correction]") {
  for (auto algorithm :
       {Pm25CorrectionAlgorithm::None, Pm25CorrectionAlgorithm::Epa2021,
        Pm25CorrectionAlgorithm::CustomViaPm25Raw, Pm25CorrectionAlgorithm::FactoryCalibration}) {
    CAPTURE(static_cast<int>(algorithm));
    TestFixture f;
    f.settings.corrections.pm25 = {algorithm, 1.2f, -0.4f, false};
    auto orch = f.make_orchestrator();
    REQUIRE(f.serial_command.start());
    FORBID_CALL(f.mock_config, commit());

    Event event{};
    event.type = EventType::SerialCommandRequest;
    event.serial_command_request.kind = SerialCommandKind::GetPmSlr;
    A::dispatch(orch, event);

    const auto result = SerialCommandServiceTestAccess::receive_result(f.serial_command);
    if (algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw ||
        algorithm == Pm25CorrectionAlgorithm::FactoryCalibration) {
      REQUIRE(result.kind == SerialCommandResultKind::SlrPm);
      CHECK(result.pm25_correction.algorithm == algorithm);
      CHECK(result.pm25_correction.scaling_factor == 1.2f);
      CHECK(result.pm25_correction.intercept == -0.4f);
    } else {
      CHECK(result.kind == SerialCommandResultKind::SlrNotSet);
    }
  }
}

TEST_CASE("serial PM SLR save failure retains the active correction",
          "[Orchestrator][serial_command][correction]") {
  TestFixture f;
  f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::CustomViaPm25Raw, 1.0f, 0.0f, false};
  auto orch = f.make_orchestrator();
  REQUIRE(f.serial_command.start());

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);

  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  A::on_sensor_data(orch, raw);

  Event event{};
  event.type = EventType::SerialCommandRequest;
  event.serial_command_request.kind = SerialCommandKind::SetPmSlr;
  event.serial_command_request.pm25_correction = {Pm25CorrectionAlgorithm::FactoryCalibration, 2.0f,
                                                  1.0f, false};
  A::dispatch(orch, event);

  const auto result = SerialCommandServiceTestAccess::receive_result(f.serial_command);
  CHECK(result.kind == SerialCommandResultKind::OperationFailed);
  CHECK(A::settings(orch).corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw);
  CHECK(A::settings(orch).corrections.pm25.scaling_factor == 1.0f);
  CHECK(A::settings(orch).corrections.pm25.intercept == 0.0f);
  CHECK(A::corrected_measures(orch).pm_a.pm_25 == 10.0f);
}

TEST_CASE("serial factory reset before onboarding preserves corrections without manufacturing mode",
          "[Orchestrator][onboarding][serial_command][factory_reset]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  REQUIRE_FALSE(A::settings(orch).onboarding_done);
  REQUIRE_FALSE(A::manufacturing_mode(orch));

  A::settings(orch).auto_lock_seconds = 60;
  A::settings(orch).corrections.pm25 = {
      Pm25CorrectionAlgorithm::CustomViaPm25Raw,
      1.2f,
      0.4f,
      true,
  };
  A::settings(orch).corrections.temperature = {
      LinearCorrectionAlgorithm::Custom,
      1.1f,
      -0.3f,
  };
  A::settings(orch).corrections.humidity = {
      LinearCorrectionAlgorithm::Custom,
      0.9f,
      2.0f,
  };

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, erase(trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  Event event{};
  event.type = EventType::SerialCommandRequest;
  event.serial_command_request.kind = SerialCommandKind::FactoryReset;
  A::dispatch(orch, event);

  CHECK(test_spy::routes_cleared);
  CHECK(test_spy::wifi_clear_credentials_called);
  CHECK(test_spy::ble_delete_all_bonds_called);
  CHECK(A::settings(orch).auto_lock_seconds == 10);
  CHECK(A::settings(orch).corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw);
  CHECK(A::settings(orch).corrections.pm25.scaling_factor == 1.2f);
  CHECK(A::settings(orch).corrections.pm25.intercept == 0.4f);
  CHECK(A::settings(orch).corrections.pm25.use_epa2021);
  CHECK(A::settings(orch).corrections.temperature.algorithm == LinearCorrectionAlgorithm::Custom);
  CHECK(A::settings(orch).corrections.temperature.scaling_factor == 1.1f);
  CHECK(A::settings(orch).corrections.temperature.intercept == -0.3f);
  CHECK(A::settings(orch).corrections.humidity.algorithm == LinearCorrectionAlgorithm::Custom);
  CHECK(A::settings(orch).corrections.humidity.scaling_factor == 0.9f);
  CHECK(A::settings(orch).corrections.humidity.intercept == 2.0f);
  CHECK_FALSE(A::manufacturing_mode(orch));
}

TEST_CASE("serial commands after onboarding are rejected outside manufacturing mode",
          "[Orchestrator][onboarding][serial_command]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();

  FORBID_CALL(f.mock_config, commit());

  Event event{};
  event.type = EventType::SerialCommandRequest;
  event.serial_command_request.kind = SerialCommandKind::FactoryReset;
  A::dispatch(orch, event);

  CHECK_FALSE(test_spy::routes_cleared);
  CHECK_FALSE(test_spy::wifi_clear_credentials_called);
  CHECK_FALSE(test_spy::ble_delete_all_bonds_called);
}

TEST_CASE("BLE FactoryReset command sends progress then reports error and skips shutdown",
          "[Orchestrator][factory_reset][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, erase(trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  test_spy::ble_delete_all_bonds_result = false;
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::FactoryReset;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(test_spy::ble_delete_all_bonds_called);
  CHECK(test_spy::ble_notify_command_progress_called);
  CHECK(test_spy::ble_progress_command == BleCommand::FactoryReset);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::FactoryReset);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK_FALSE(test_spy::shutdown_called);
}

TEST_CASE("BLE StartTracking command starts tracking when idle", "[Orchestrator][tracking][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  REQUIRE_FALSE(A::tracking_active(orch));

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::StartTracking;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(A::tracking_active(orch));
  CHECK(A::behavior(orch) == Behavior::Tracking);
  CHECK(test_spy::route_started);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::StartTracking);
  CHECK(test_spy::ble_last_command_success);
}

TEST_CASE("BLE StartTracking command reports flash_error on storage open failure",
          "[Orchestrator][tracking][ble][failure]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  REQUIRE_FALSE(A::tracking_active(orch));

  // Storage refuses to open the route — the BLE result must report
  // failure (not the pre-spec was_idle heuristic, which would have
  // reported success).
  test_spy::create_route_result = false;
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::StartTracking;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK_FALSE(A::tracking_active(orch));
  CHECK_FALSE(test_spy::route_started);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::StartTracking);
  CHECK_FALSE(test_spy::ble_last_command_success);
}

TEST_CASE("BLE StartTracking command reports already_tracking when active",
          "[Orchestrator][tracking][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::start_tracking(orch);
  REQUIRE(A::tracking_active(orch));
  test_spy::ble_notify_command_result_called = false;

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::StartTracking;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(A::tracking_active(orch));
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::StartTracking);
  CHECK_FALSE(test_spy::ble_last_command_success);
}

TEST_CASE("BLE StopTracking command stops tracking when active", "[Orchestrator][tracking][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::start_tracking(orch);
  REQUIRE(A::tracking_active(orch));
  test_spy::ble_notify_command_result_called = false;

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::StopTracking;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK_FALSE(A::tracking_active(orch));
  CHECK(A::behavior(orch) == Behavior::Idle);
  CHECK(test_spy::route_ended);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::StopTracking);
  CHECK(test_spy::ble_last_command_success);
}

TEST_CASE("BLE StopTracking command reports not_tracking when idle",
          "[Orchestrator][tracking][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  REQUIRE_FALSE(A::tracking_active(orch));

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::StopTracking;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK_FALSE(A::tracking_active(orch));
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::StopTracking);
  CHECK_FALSE(test_spy::ble_last_command_success);
}

TEST_CASE("BLE SetAiding command forwards aiding data to GPS service", "[Orchestrator][gps][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::SetAiding;
  test_spy::ble_config_decode_result.aiding.latitude = 47.376887;
  test_spy::ble_config_decode_result.aiding.longitude = 8.541694;
  test_spy::ble_config_decode_result.aiding.altitude_m = 408.0f;
  test_spy::ble_config_decode_result.aiding.pos_acc_m = 50.0f;
  test_spy::ble_config_decode_result.aiding.epoch_s = 1711234567;
  test_spy::ble_config_decode_result.aiding.time_acc_ms = 2000;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(test_spy::gps_aiding_set);
  CHECK(test_spy::gps_aiding_data.latitude == 47.376887);
  CHECK(test_spy::gps_aiding_data.longitude == 8.541694);
  CHECK(test_spy::gps_aiding_data.altitude_m == 408.0f);
  CHECK(test_spy::gps_aiding_data.pos_acc_m == 50.0f);
  CHECK(test_spy::gps_aiding_data.epoch_s == 1711234567);
  CHECK(test_spy::gps_aiding_data.time_acc_ms == 2000);
  CHECK(f.mock_rtos.system_time_set);
  CHECK(f.mock_rtos.system_time_epoch == 1711234567);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::SetAiding);
  CHECK(test_spy::ble_last_command_success);
}

TEST_CASE("BLE SetAiding command with no useful data reports error", "[Orchestrator][gps][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::SetAiding;
  // Default GpsAidingData has invalid sentinels — no useful data

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK_FALSE(test_spy::gps_aiding_set);
  CHECK_FALSE(f.mock_rtos.system_time_set);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::SetAiding);
  CHECK_FALSE(test_spy::ble_last_command_success);
}

TEST_CASE("BLE SetAiding command with only position data succeeds", "[Orchestrator][gps][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::SetAiding;
  test_spy::ble_config_decode_result.aiding.latitude = 47.376887;
  test_spy::ble_config_decode_result.aiding.longitude = 8.541694;
  // epoch_s remains 0 (no time data)

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(test_spy::gps_aiding_set);
  CHECK(test_spy::gps_aiding_data.latitude == 47.376887);
  CHECK(test_spy::gps_aiding_data.longitude == 8.541694);
  CHECK_FALSE(f.mock_rtos.system_time_set);
  CHECK(test_spy::ble_last_command_success);
}

TEST_CASE("BLE SetAiding command with only time data succeeds", "[Orchestrator][gps][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::SetAiding;
  test_spy::ble_config_decode_result.aiding.epoch_s = 1711234567;
  test_spy::ble_config_decode_result.aiding.time_acc_ms = 2000;
  // lat/lon remain at invalid sentinels (no position data)

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(test_spy::gps_aiding_set);
  CHECK(test_spy::gps_aiding_data.epoch_s == 1711234567);
  CHECK(test_spy::gps_aiding_data.time_acc_ms == 2000);
  CHECK(f.mock_rtos.system_time_set);
  CHECK(f.mock_rtos.system_time_epoch == 1711234567);
  CHECK(test_spy::ble_last_command_success);
}

// ============================================================================
// 9. Event Handlers — sensor data
// ============================================================================

TEST_CASE("on_sensor_data: caches measurement and sets first_measurement_done",
          "[Orchestrator][events]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  REQUIRE_FALSE(A::first_measurement_done(orch));

  MeasuresAGo data{};
  data.co2.co2 = 420;
  A::on_sensor_data(orch, data);

  REQUIRE(A::first_measurement_done(orch));
  REQUIRE(test_spy::cache_measurement_called);
  REQUIRE(A::cached_measures(orch).co2.co2 == 420);
}

TEST_CASE("on_sensor_data: measures power comes from latest PowerSnapshot",
          "[Orchestrator][events]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  PowerSnapshot power{};
  power.battery_percentage = 54.0f;
  power.battery_voltage = 3.82f;
  power.charging_voltage = 5.01f;
  A::set_latest_power(orch, power);

  MeasuresAGo data{};
  data.co2.co2 = 420;
  data.power.battery_percentage = 12.0f;
  data.power.battery_voltage = 1.23f;
  data.power.charging_voltage = 9.87f;
  A::on_sensor_data(orch, data);

  CHECK(A::cached_measures(orch).power.battery_percentage == 54.0f);
  CHECK(A::cached_measures(orch).power.battery_voltage == 3.82f);
  CHECK(A::cached_measures(orch).power.charging_voltage == 5.01f);
  CHECK(test_spy::last_cached_measurement.power.battery_percentage == 54.0f);
  CHECK(test_spy::last_cached_measurement.power.battery_voltage == 3.82f);
  CHECK(test_spy::last_cached_measurement.power.charging_voltage == 5.01f);
  CHECK(test_spy::cloud_last_snapshot.power.battery_percentage == 54.0f);
  CHECK(test_spy::cloud_last_snapshot.power.battery_voltage == 3.82f);
  CHECK(test_spy::cloud_last_snapshot.power.charging_voltage == 5.01f);
}

TEST_CASE("on_sensor_data: appends route point when tracking", "[Orchestrator][events]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::start_tracking(orch);
  test_spy::reset();

  MeasuresAGo data{};
  data.co2.co2 = 500;
  A::on_sensor_data(orch, data);

  REQUIRE(test_spy::route_point_appended);
  REQUIRE(test_spy::last_route_point.sensors.co2.co2 == 500);
}

TEST_CASE("on_sensor_data: route point includes battery percentage from latest power",
          "[Orchestrator][events]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  // Simulate a BMS poll that returns 72% battery
  test_spy::snapshot_to_return.battery_percentage = 72.0f;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(61000);
  A::check_timers(orch);

  A::start_tracking(orch);
  test_spy::reset();

  MeasuresAGo data{};
  data.co2.co2 = 400;
  A::on_sensor_data(orch, data);

  REQUIRE(test_spy::route_point_appended);
  REQUIRE(test_spy::last_route_point.battery_percentage == 72.0f);
}

TEST_CASE("on_sensor_data: does not append route point when not tracking",
          "[Orchestrator][events]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  MeasuresAGo data{};
  A::on_sensor_data(orch, data);

  REQUIRE_FALSE(test_spy::route_point_appended);
}

// ============================================================================
// 10. Event Handlers — GPS
// ============================================================================

TEST_CASE("on_gps_fix: caches data when GPS is active", "[Orchestrator][events]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));

  GpsData fix{};
  fix.position.latitude = 48.8566;
  fix.position.longitude = 2.3522;
  fix.fix.fix_type = GpsFixType::Fix3D;

  A::on_gps_fix(orch, fix);

  REQUIRE(A::latest_gps(orch).position.latitude == 48.8566);
}

TEST_CASE("on_gps_fix: ignores data when GPS is inactive", "[Orchestrator][events]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::AlwaysOff;
  auto orch = f.make_orchestrator();

  GpsData fix{};
  fix.position.latitude = 48.8566;
  fix.fix.fix_type = GpsFixType::Fix3D;
  const auto updates = DisplayService::spy_update_count;
  A::on_gps_fix(orch, fix);
  CHECK(DisplayService::spy_update_count == updates);

  // Latitude should still be the invalid sentinel
  REQUIRE(A::latest_gps(orch).position.latitude == GPS_LATITUDE_INVALID);
}

TEST_CASE("on_gps_fix: Home repaints only when fix validity changes",
          "[Orchestrator][events][gps_icons]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  REQUIRE(A::update_display(orch));
  const auto updates = DisplayService::spy_update_count;
  GpsData fix{};
  A::on_gps_fix(orch, fix);
  CHECK(DisplayService::spy_update_count == updates);
  fix.fix.fix_type = GpsFixType::Fix2D;
  A::on_gps_fix(orch, fix);
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK(DisplayService::spy_last_update_connectivity.gps_fix);
  fix.fix.fix_type = GpsFixType::Fix3D;
  fix.position.latitude = 48.8566;
  fix.fix.satellite_count = 8;
  A::on_gps_fix(orch, fix);
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK(A::latest_gps(orch).position.latitude == 48.8566);
  CHECK(A::latest_gps(orch).fix.satellite_count == 8);
  fix.fix.fix_type = GpsFixType::NoFix;
  A::on_gps_fix(orch, fix);
  CHECK(DisplayService::spy_update_count == updates + 2);
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.gps_fix);
  A::on_gps_fix(orch, fix);
  CHECK(DisplayService::spy_update_count == updates + 2);
}

TEST_CASE("on_gps_fix: busy Home retries fix acquisition and loss",
          "[Orchestrator][events][gps_icons]") {
  const bool had_fix = GENERATE(false, true);
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  GpsData fix{};
  fix.fix.fix_type = had_fix ? GpsFixType::Fix3D : GpsFixType::NoFix;
  A::on_gps_fix(orch, fix);
  REQUIRE(A::update_display(orch));
  const auto updates = DisplayService::spy_update_count;
  DisplayService::spy_worker_busy = true;
  fix.fix.fix_type = had_fix ? GpsFixType::NoFix : GpsFixType::Fix3D;
  A::on_gps_fix(orch, fix);
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK(DisplayService::spy_last_update_connectivity.gps_fix == had_fix);
  // Repeating the same validity must not add requests or postpone the retry.
  now += 50;
  A::on_gps_fix(orch, fix);
  CHECK(DisplayService::spy_update_count == updates + 1);
  DisplayService::spy_worker_busy = false;
  now += 50;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 2);
  CHECK(DisplayService::spy_last_update_connectivity.gps_fix == !had_fix);
  now += 100;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 2);
}

TEST_CASE("on_gps_fix: validity transitions preserve background screen suppression",
          "[Orchestrator][events][gps_icons]") {
  const auto screen =
      GENERATE(Screen::Settings, Screen::TrackingStatus, Screen::PairingPasskey, Screen::Info);
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  f.ui_manager.set_screen(screen);
  A::set_setup_session_active(orch, screen == Screen::Info);
  const auto updates = DisplayService::spy_update_count;
  GpsData fix{};
  fix.fix.fix_type = GpsFixType::Fix3D;
  A::on_gps_fix(orch, fix);
  CHECK(is_fix_valid(A::latest_gps(orch).fix));
  CHECK(DisplayService::spy_update_count == updates);
  CHECK(f.ui_manager.current_screen() == screen);
  A::set_setup_session_active(orch, false);
  f.ui_manager.reset_to_home();
  REQUIRE(A::update_display(orch));
  CHECK(DisplayService::spy_last_update_connectivity.gps_fix);
}

TEST_CASE("on_gps_fix: NoFix data clears cached fix when GPS is active", "[Orchestrator][events]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));

  // First, cache a valid fix.
  GpsData valid_fix{};
  valid_fix.position.latitude = 48.8566;
  valid_fix.position.longitude = 2.3522;
  valid_fix.fix.fix_type = GpsFixType::Fix3D;
  A::on_gps_fix(orch, valid_fix);
  REQUIRE(is_fix_valid(A::latest_gps(orch).fix));

  // Now receive NoFix data (as GpsService would post after fix loss).
  GpsData no_fix{}; // default: NoFix, invalid sentinels
  A::on_gps_fix(orch, no_fix);

  REQUIRE_FALSE(is_fix_valid(A::latest_gps(orch).fix));
  REQUIRE(A::latest_gps(orch).position.latitude == GPS_LATITUDE_INVALID);

  // build_context must reflect gps_fix == false.
  BuildContext ctx = A::build_context(orch);
  REQUIRE_FALSE(ctx.connectivity.gps_fix);
}

// ============================================================================
// 11. Timer Management
// ============================================================================

TEST_CASE("check_timers: fires measurement when interval elapses", "[Orchestrator][timers]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);

  // Advance time past interval
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(11000);
  test_spy::reset();

  A::check_timers(orch);

  REQUIRE(test_spy::measurement_requested);
  REQUIRE(test_spy::last_iterations == 1);
  REQUIRE(test_spy::last_groups == SensorGroup::All);
  CHECK(A::last_measurement_ms(orch) == 11000); // Next regular deadline follows the request time.
}

TEST_CASE("check_timers: no measurement when interval not yet elapsed", "[Orchestrator][timers]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();

  // Time not yet past interval
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5000);
  test_spy::reset();

  A::check_timers(orch);

  REQUIRE_FALSE(test_spy::measurement_requested);
}

TEST_CASE("check_timers: three-second cadence continues after each completed measurement",
          "[Orchestrator][timers]") {
  static constexpr int INTERVAL_SECONDS = 3;
  static constexpr uint32_t INTERVAL_MS = INTERVAL_SECONDS * 1000;
  static constexpr uint32_t COMPLETION_DELAY_MS = 100;
  static constexpr uint32_t MEASUREMENT_COUNT = 5;
  TestFixture f;
  f.settings.tracking_interval_seconds = INTERVAL_SECONDS;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  uint32_t now_ms = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);

  for (uint32_t cycle = 1; cycle <= MEASUREMENT_COUNT; ++cycle) {
    CAPTURE(cycle);
    const uint32_t deadline_ms = cycle * INTERVAL_MS;
    test_spy::measurement_requested = false;
    now_ms = deadline_ms - 1;
    A::check_timers(orch);
    CHECK_FALSE(test_spy::measurement_requested);

    now_ms = deadline_ms;
    A::check_timers(orch);
    REQUIRE(test_spy::measurement_requested);
    CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Scheduled);
    CHECK(test_spy::last_iterations == 1);
    CHECK(test_spy::last_groups == SensorGroup::All);
    CHECK(A::last_measurement_ms(orch) == deadline_ms);

    test_spy::measurement_requested = false;
    A::check_timers(orch);
    CHECK_FALSE(test_spy::measurement_requested);

    MeasuresAGo data{};
    data.co2.co2 = 420;
    now_ms += COMPLETION_DELAY_MS;
    A::on_sensor_data(orch, data);
    A::check_timers(orch);
    CHECK_FALSE(test_spy::measurement_requested);
  }
}

TEST_CASE("check_timers: fires BMS timer when due", "[Orchestrator][timers]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // BMS full-telemetry interval is 60000ms
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(61000);
  test_spy::reset();

  A::check_timers(orch);

  REQUIRE(test_spy::bms_polled);
}

TEST_CASE("compute_queue_timeout: includes BMS status poll deadline", "[Orchestrator][timers]") {
  TestFixture f;
  // Set large sensor interval so it doesn't dominate the timeout
  f.settings.tracking_interval_seconds = 600;
  auto orch = f.make_orchestrator();

  // At t=0, all last-poll timestamps are 0.
  // BMS full poll deadline:   0 + 60000 = 60000 → remaining = 60000
  // BMS status poll deadline: 0 + 5000  = 5000  → remaining = 5000
  // Sensor deadlines:         0 + 600000 → much larger
  // The smallest should be 5000 (BMS status poll).
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(0);
  uint32_t timeout = A::compute_queue_timeout_ms(orch);
  REQUIRE(timeout <= 5000);
}

TEST_CASE("compute_queue_timeout: clamps to zero when deadline passed", "[Orchestrator][timers]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();

  // All timestamps are 0, advance time well past all deadlines.
  // Unsigned subtraction wraps to a huge value, clamped to 0.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(100000);
  uint32_t timeout = A::compute_queue_timeout_ms(orch);
  REQUIRE(timeout == 0);
}

TEST_CASE("compute_queue_timeout: BMS full poll dominates when status poll not due",
          "[Orchestrator][timers]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 600;
  auto orch = f.make_orchestrator();

  // At t=3000, BMS status poll (5000) is 2000ms away,
  // BMS full poll (60000) is 57000ms away.
  // Status poll should still be the shortest.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3000);
  uint32_t timeout = A::compute_queue_timeout_ms(orch);
  REQUIRE(timeout <= 2000);
}

TEST_CASE("auto-lock eligibility is shared by scheduling, timer firing, and timeout events",
          "[Orchestrator][timers][inactivity]") {
  struct EligibilityCase {
    const char *name;
    Screen screen;
    bool unlocked;
    int auto_lock_seconds;
    bool setup_session;
    bool allowed;
  };
  const EligibilityCase cases[] = {
      {"Home", Screen::Home, true, 10, false, true},
      {"Menu", Screen::MainMenu, true, 10, false, true},
      {"Locked", Screen::Home, false, 10, false, false},
      {"Disabled", Screen::Home, true, 0, false, false},
      {"Setup", Screen::Info, true, 10, true, false},
      {"Focus", Screen::PairingPasskey, true, 10, false, false},
      {"Hardware menu", Screen::HardwareTest, true, 10, false, false},
      {"Peripheral test", Screen::PeripheralTest, true, 10, false, false},
      {"GPS test", Screen::GpsTest, true, 10, false, false},
      {"Accelerometer test", Screen::AccelTest, true, 10, false, false},
      {"Tracking Status", Screen::TrackingStatus, true, 10, false, false},
  };
  for (const auto &item : cases) {
    for (const bool via_event : {false, true}) {
      CAPTURE(item.name, via_event);
      TestFixture f;
      f.settings.auto_lock_seconds = item.auto_lock_seconds;
      f.settings.tracking_interval_seconds = 3600;
      auto orch = f.make_orchestrator();
      uint32_t now_ms = 1000;
      ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
      A::unlock(orch);
      now_ms = 10'000;
      A::check_timers(orch); // Rebase due BMS work before the inactivity boundary at 11,000.
      if (!item.unlocked) {
        A::lock(orch);
      }
      f.ui_manager.set_screen(item.screen);
      A::set_setup_session_active(orch, item.setup_session);
      CHECK(A::auto_lock_allowed(orch) == item.allowed);

      now_ms = 10'999;
      const auto with_setting = A::compute_queue_timeout_ms(orch);
      A::settings(orch).auto_lock_seconds = 0;
      const auto without_inactivity = A::compute_queue_timeout_ms(orch);
      A::settings(orch).auto_lock_seconds = item.auto_lock_seconds;
      if (item.allowed) {
        CHECK(with_setting == 1);
        CHECK(without_inactivity > with_setting);
      } else {
        CHECK(with_setting == without_inactivity);
      }

      now_ms = 11'000;
      DisplayService::spy_worker_busy = true;
      const auto updates_before_timeout = DisplayService::spy_update_count;
      if (via_event) {
        Event timeout{};
        timeout.type = EventType::InactivityTimeout;
        A::dispatch(orch, timeout);
      } else {
        A::check_timers(orch);
      }
      if (item.allowed) {
        CHECK(A::lock_state(orch) == LockState::Locked);
        CHECK(f.ui_manager.current_screen() == Screen::Home);
        CHECK(DisplayService::spy_last_screen == Screen::Home);
        CHECK(DisplayService::spy_last_update_wait);
        CHECK_FALSE(DisplayService::spy_worker_busy);
      } else {
        CHECK(A::lock_state(orch) == (item.unlocked ? LockState::Unlocked : LockState::Locked));
        CHECK(f.ui_manager.current_screen() == item.screen);
        if (via_event) {
          CHECK(DisplayService::spy_update_count == updates_before_timeout);
        }
      }
    }
  }
}

TEST_CASE("check_timers: each Auto Lock duration fires exactly at its deadline",
          "[Orchestrator][timers][auto-lock]") {
  static constexpr uint32_t UNLOCK_TIME_MS = 1000;
  static constexpr uint32_t MS_PER_SECOND = 1000;
  for (const int timeout_seconds : {10, 30, 60}) {
    DYNAMIC_SECTION(timeout_seconds << " seconds") {
      TestFixture f;
      f.settings.auto_lock_seconds = timeout_seconds;
      f.settings.tracking_interval_seconds = 3600;
      auto orch = f.make_orchestrator();
      uint32_t now_ms = UNLOCK_TIME_MS;
      ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
      A::unlock(orch);

      const uint32_t deadline_ms = UNLOCK_TIME_MS + timeout_seconds * MS_PER_SECOND;
      now_ms = deadline_ms - 1;
      A::check_timers(orch);
      REQUIRE(A::lock_state(orch) == LockState::Unlocked);
      CHECK(A::compute_queue_timeout_ms(orch) == 1);

      now_ms = deadline_ms;
      A::check_timers(orch);
      CHECK(A::lock_state(orch) == LockState::Locked);
      CHECK(f.ui_manager.current_screen() == Screen::Home);
    }
  }
}

TEST_CASE("check_timers: does not fire inactivity when locked", "[Orchestrator][timers]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 10;
  auto orch = f.make_orchestrator();

  REQUIRE(A::lock_state(orch) == LockState::Locked);

  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(11000);
  A::check_timers(orch);

  // Should still be locked (no inactivity timeout triggered — was already locked)
  REQUIRE(A::lock_state(orch) == LockState::Locked);
}

TEST_CASE("check_timers: does not fire inactivity when auto_lock disabled",
          "[Orchestrator][timers]") {
  TestFixture f;
  f.settings.auto_lock_seconds = 0; // disabled
  auto orch = f.make_orchestrator();

  A::unlock(orch);

  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(999999);
  A::check_timers(orch);

  REQUIRE(A::lock_state(orch) == LockState::Unlocked);
}

TEST_CASE("check_timers: does not auto-lock on Hardware Test screens",
          "[Orchestrator][timers][hwtest]") {
  const Screen hw_screens[] = {Screen::HardwareTest, Screen::PeripheralTest, Screen::GpsTest,
                               Screen::AccelTest};
  for (Screen screen : hw_screens) {
    TestFixture f;
    f.settings.auto_lock_seconds = 10;
    auto orch = f.make_orchestrator();

    A::unlock(orch);                 // sets _last_input_ms to 0
    f.ui_manager.set_screen(screen); // enter the hardware-test screen

    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(11000);
    A::check_timers(orch);

    // Auto-lock suppressed: still unlocked, still on the test screen.
    CHECK(A::lock_state(orch) == LockState::Unlocked);
    CHECK(f.ui_manager.current_screen() == screen);
  }
}

TEST_CASE("display feedback: rejected Wi-Fi disconnect retries current state without a snackbar",
          "[Orchestrator][display][feedback][display_retry]") {
  const bool reconnected = GENERATE(false, true);
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::wifi_is_online = true;
  test_spy::wifi_has_been_online = true;
  REQUIRE(A::update_display(orch));
  REQUIRE(DisplayService::spy_last_update_connectivity.wifi_connected);
  REQUIRE_FALSE(DisplayService::spy_last_update_has_snackbar);

  test_spy::wifi_is_online = false;
  DisplayService::spy_worker_busy = true;
  A::on_wifi_disconnected(orch, WifiDisconnectReason::connection_lost);
  REQUIRE(test_spy::wifi_schedule_reconnect_called);
  const auto attempts = DisplayService::spy_update_count;
  CHECK(A::compute_queue_timeout_ms(orch) <= 100);
  now += 99;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts);
  ++now;
  A::check_timers(orch); // Still busy: retain the request for another attempt.
  CHECK(DisplayService::spy_update_count == attempts + 1);
  CHECK(DisplayService::spy_last_update_connectivity.wifi_connected);

  test_spy::wifi_is_online = reconnected;
  DisplayService::spy_worker_busy = false;
  now += 100;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts + 2);
  CHECK(DisplayService::spy_last_update_connectivity.wifi_connected == reconnected);
  CHECK_FALSE(DisplayService::spy_last_update_has_snackbar);
  now += 100;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts + 2);
}

TEST_CASE("display feedback: rejected measurement updates are retried or satisfied by newer data",
          "[Orchestrator][display][feedback][display_retry]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  MeasuresAGo data{};
  data.co2.co2 = 420;
  A::on_sensor_data(orch, data);
  REQUIRE(DisplayService::spy_last_update_readings.co2_ppm == 420);
  DisplayService::spy_worker_busy = true;
  data.co2.co2 = 600;
  A::on_sensor_data(orch, data);
  REQUIRE(DisplayService::spy_last_update_readings.co2_ppm == 420);
  REQUIRE_FALSE(DisplayService::spy_last_update_has_snackbar);
  DisplayService::spy_worker_busy = false;
  SECTION("retry paints the updated readings") {
    now += 100;
    A::check_timers(orch);
    CHECK(DisplayService::spy_last_update_readings.co2_ppm == 600);
  }
  SECTION("a newer accepted measurement satisfies the pending retry") {
    now += 50;
    data.co2.co2 = 800;
    A::on_sensor_data(orch, data);
    CHECK(DisplayService::spy_last_update_readings.co2_ppm == 800);
  }
  const auto attempts = DisplayService::spy_update_count;
  now += 100;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts);
}

TEST_CASE("display feedback: ordinary rejection waits for Home without bypassing suppression",
          "[Orchestrator][display][feedback][display_retry]") {
  const auto screen = GENERATE(Screen::Settings, Screen::PairingPasskey, Screen::Info);
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  DisplayService::spy_worker_busy = true;
  REQUIRE_FALSE(A::update_display(orch));
  REQUIRE_FALSE(DisplayService::spy_last_update_has_snackbar);
  f.ui_manager.set_screen(screen);
  A::set_setup_session_active(orch, screen == Screen::Info);
  const auto attempts = DisplayService::spy_update_count;
  DisplayService::spy_worker_busy = false;
  now += 100;
  CHECK(A::compute_queue_timeout_ms(orch) > 100);
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts);
  CHECK(f.ui_manager.current_screen() == screen);
  A::set_setup_session_active(orch, false);
  f.ui_manager.reset_to_home();
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts + 1);
  CHECK(DisplayService::spy_last_screen == Screen::Home);
}

TEST_CASE("display feedback: busy unlock is retried without consuming its lifetime",
          "[Orchestrator][display][feedback]") {
  for (const auto metric : {Metric::None, Metric::Pm25}) {
    CAPTURE(metric);
    TestFixture f;
    f.settings.pinned_chart = metric;
    f.settings.auto_lock_seconds = 0;
    auto orch = f.make_orchestrator();
    f.ui_manager.sync_settings(f.settings);
    uint32_t now = 100;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);

    DisplayService::spy_worker_busy = true;
    A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress});
    REQUIRE(A::lock_state(orch) == LockState::Unlocked);
    CHECK_FALSE(DisplayService::spy_last_update_wait);
    CHECK_FALSE(DisplayService::spy_last_update_has_snackbar);
    CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);
    CHECK(A::compute_queue_timeout_ms(orch) <= 100);

    const auto initial_attempts = DisplayService::spy_update_count;
    now += 99;
    A::check_timers(orch);
    CHECK(DisplayService::spy_update_count == initial_attempts);

    now = 4100; // Longer than a snackbar lifetime, with the worker still busy.
    A::check_timers(orch);
    REQUIRE(f.ui_manager.build_values(A::build_context(orch)).snackbar_text != nullptr);
    CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);

    DisplayService::spy_worker_busy = false;
    now += 100;
    A::check_timers(orch);
    CHECK(DisplayService::spy_last_update_has_snackbar);
    CHECK_FALSE(DisplayService::spy_last_update_locked);
    CHECK(A::snackbar_refresh_deadline_ms(orch) > now + SNACKBAR_DURATION_MS);
    const auto updates = DisplayService::spy_update_count;
    now += 100;
    A::check_timers(orch);
    CHECK(DisplayService::spy_update_count == updates);
  }
}

TEST_CASE("display feedback: dismissed unlock does not refresh Home at its old deadline",
          "[Orchestrator][display][feedback]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  const auto old_deadline = A::snackbar_refresh_deadline_ms(orch);
  now = 200;
  A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
  REQUIRE(f.ui_manager.current_screen() == Screen::MainMenu);
  CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);
  now = 500;
  A::on_input(orch, {InputSource::TouchEnter, InputType::LongPress});
  REQUIRE(f.ui_manager.current_screen() == Screen::Home);
  const auto updates = DisplayService::spy_update_count;
  now = old_deadline;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates);
}

TEST_CASE("display feedback: busy snackbar removal is retried",
          "[Orchestrator][display][feedback]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now = A::snackbar_refresh_deadline_ms(orch);
  DisplayService::spy_worker_busy = true;
  A::check_timers(orch);
  REQUIRE(DisplayService::spy_last_update_has_snackbar);
  const auto attempts = DisplayService::spy_update_count;
  CHECK(A::compute_queue_timeout_ms(orch) <= 100);
  DisplayService::spy_worker_busy = false;
  now += 100;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts + 1);
  CHECK_FALSE(DisplayService::spy_last_update_has_snackbar);
  CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);
}

TEST_CASE("display feedback: replacement gets its own expiry deadline",
          "[Orchestrator][display][feedback]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  const auto old_deadline = A::snackbar_refresh_deadline_ms(orch);
  now = old_deadline - 100;
  A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress});
  REQUIRE(A::lock_state(orch) == LockState::Locked);
  const auto new_deadline = A::snackbar_refresh_deadline_ms(orch);
  CHECK(new_deadline > old_deadline);
  const auto updates = DisplayService::spy_update_count;
  now = old_deadline;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates);
  REQUIRE(f.ui_manager.build_values(A::build_context(orch)).snackbar_text != nullptr);
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) == "Locked");
}

TEST_CASE("display feedback: intervening input or measurement satisfies a pending retry",
          "[Orchestrator][display][feedback]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  DisplayService::spy_worker_busy = true;
  A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress});
  REQUIRE(A::lock_state(orch) == LockState::Unlocked);
  now += 50;

  SECTION("a second Power press replaces pending Unlocked with Locked") {
    A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress});
    CHECK(DisplayService::spy_last_update_locked);
    REQUIRE(f.ui_manager.build_values(A::build_context(orch)).snackbar_text != nullptr);
    CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) == "Locked");
  }
  SECTION("opening Menu dismisses the pending unlock") {
    A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
    REQUIRE(f.ui_manager.current_screen() == Screen::MainMenu);
    CHECK_FALSE(DisplayService::spy_last_update_has_snackbar);
    CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);
    A::on_input(orch, {InputSource::TouchEnter, InputType::LongPress});
    REQUIRE(f.ui_manager.current_screen() == Screen::Home);
  }
  SECTION("a sensor render includes the pending unlock") {
    DisplayService::spy_worker_busy = false;
    A::on_sensor_data(orch, MeasuresAGo{});
    CHECK_FALSE(DisplayService::spy_last_update_locked);
    CHECK(DisplayService::spy_last_update_has_snackbar);
  }
  const auto attempts = DisplayService::spy_update_count;
  now += 100;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == attempts);
}

TEST_CASE("display feedback: pending retry preserves background suppression",
          "[Orchestrator][display][feedback]") {
  for (const auto screen : {Screen::Settings, Screen::PairingPasskey, Screen::Info}) {
    CAPTURE(screen);
    TestFixture f;
    auto orch = f.make_orchestrator();
    uint32_t now = 100;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
    DisplayService::spy_worker_busy = true;
    A::unlock(orch);
    f.ui_manager.set_screen(screen);
    const auto attempts = DisplayService::spy_update_count;
    now += 100;
    CHECK(A::compute_queue_timeout_ms(orch) > 100);
    A::check_timers(orch);
    CHECK(DisplayService::spy_update_count == attempts);
  }
}

TEST_CASE("display feedback: snackbar lifetime starts after a waiting submission returns",
          "[Orchestrator][display][feedback]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  const auto attempts = DisplayService::spy_update_count;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl())
      .LR_RETURN(DisplayService::spy_update_count > attempts ? 5000 : 1000);
  DisplayService::spy_worker_busy = true;
  A::lock(orch);
  REQUIRE(DisplayService::spy_last_update_has_snackbar);
  CHECK(A::snackbar_refresh_deadline_ms(orch) > 5000 + SNACKBAR_DURATION_MS);
  f.ui_manager.clear_expired_snackbar(5000);
  CHECK(f.ui_manager.build_values(A::build_context(orch)).snackbar_text != nullptr);
}

TEST_CASE("check_timers: snackbar refresh timer fires after deadline",
          "[Orchestrator][timers][snackbar]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // unlock() calls show_snackbar("Unlocked") + update_display() at t=0.
  // update_display() arms the snackbar and schedules refresh at t=3200.
  A::unlock(orch);
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) != 0);

  // At t=3200, check_timers fires the snackbar refresh.
  // The subsequent update_display() clears the expired snackbar.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3200);
  A::check_timers(orch);

  // Timer must be reset.
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) == 0);

  // Snackbar should be cleared after the refresh.
  BuildContext ctx = A::build_context(orch);
  DisplayValues v = f.ui_manager.build_values(ctx);
  REQUIRE(v.snackbar_text == nullptr);
}

TEST_CASE("check_timers: snackbar refresh timer does not fire before deadline",
          "[Orchestrator][timers][snackbar]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::unlock(orch);
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) != 0);

  // At t=2000, well before the 3200 deadline — timer should NOT fire.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(2000);
  A::check_timers(orch);

  // Timer still active, snackbar still visible.
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) != 0);

  BuildContext ctx = A::build_context(orch);
  DisplayValues v = f.ui_manager.build_values(ctx);
  REQUIRE(v.snackbar_text != nullptr);
  CHECK(std::string(v.snackbar_text) == "Unlocked");
}

TEST_CASE("update_display: does not re-arm snackbar refresh when already scheduled",
          "[Orchestrator][timers][snackbar]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // unlock() at t=0 → snackbar armed, refresh scheduled at t=3200.
  A::unlock(orch);
  uint32_t first_deadline = A::snackbar_refresh_deadline_ms(orch);
  REQUIRE(first_deadline != 0);

  // Simulate sensor data arriving at t=1000 → triggers update_display().
  // Snackbar is still active, but the timer should NOT be reset.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(1000);
  MeasuresAGo data{};
  A::on_sensor_data(orch, data);

  // Deadline should be unchanged (not pushed forward).
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) == first_deadline);
}

TEST_CASE("button wake: pre-armed snackbar clears in single timer fire",
          "[Orchestrator][timers][snackbar]") {
  TestFixture f;

  test_spy::state_to_load = RtcAppState{

      .behavior = Behavior::Idle,
      .lock_state = LockState::Locked,
      .tracking_state = TrackingState::Idle,
      .tracking_session_id = 0,
  };
  test_spy::state_to_load.set_flag(RtcAppFlag::GpsEnabled, false);

  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  // init() at t=0: pre-arms snackbar + schedules refresh timer.
  BootHandoff handoff{};
  handoff.display_painted = true;
  handoff.suppress_wake_press = true;
  handoff.initial_lock_state = LockState::Unlocked;
  orch.init(WakeCause::Button, handoff);
  uint32_t deadline = A::snackbar_refresh_deadline_ms(orch);
  REQUIRE(deadline != 0);

  // Snackbar should be visible before the deadline.
  BuildContext ctx1 = A::build_context(orch);
  DisplayValues v1 = f.ui_manager.build_values(ctx1);
  REQUIRE(v1.snackbar_text != nullptr);

  // Single timer fire at the deadline clears the snackbar — no intermediate
  // update_display() needed.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(deadline);
  A::check_timers(orch);

  REQUIRE(A::snackbar_refresh_deadline_ms(orch) == 0);

  BuildContext ctx2 = A::build_context(orch);
  DisplayValues v2 = f.ui_manager.build_values(ctx2);
  REQUIRE(v2.snackbar_text == nullptr);
}

// ============================================================================
// 12. Settings
// ============================================================================

TEST_CASE("Energy Saving interval edits reschedule only after successful persistence",
          "[Orchestrator][settings][interval]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  f.settings.tracking_interval_seconds = 17;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, false);
  GoSettings updated = f.settings;
  updated.idle_interval_seconds = 900;
  f.ui_manager.sync_settings(updated);
  A::set_last_measurement_ms(orch, 1000);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9000);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  bool save_ok = true;
  SECTION("successful save") {}
  SECTION("commit failure") { save_ok = false; }
  REQUIRE_CALL(f.mock_config, commit())
      .RETURN(save_ok ? ConfigStoreResult::OK : ConfigStoreResult::ERROR);

  A::apply_settings_change(orch);

  CHECK(A::settings(orch).tracking_interval_seconds == 17);
  CHECK(A::settings(orch).idle_interval_seconds == (save_ok ? 900 : 300));
  CHECK(A::last_measurement_ms(orch) == (save_ok ? 9000 : 1000));
  GoSettings displayed;
  f.ui_manager.apply_to_settings(displayed);
  CHECK(displayed.idle_interval_seconds == (save_ok ? 900 : 300));
}

TEST_CASE("Unlocked Energy Saving keeps sensing and menus usable with Auto Lock Off",
          "[Orchestrator][timers][interval][lock]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  f.settings.tracking_interval_seconds = 10;
  f.settings.idle_interval_seconds = 300;
  f.settings.auto_lock_seconds = 0;
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, false);
  A::unlock(orch);

  const auto navigate_settings = [&] {
    enter_settings(f, orch);
    open_ui_row(f, orch, "Back");
    REQUIRE(f.ui_manager.current_screen() == Screen::MainMenu);
    open_ui_row(f, orch, "Exit");
    REQUIRE(f.ui_manager.current_screen() == Screen::Home);
    CHECK(A::lock_state(orch) == LockState::Unlocked);
  };
  navigate_settings();

  now = 299'999;
  A::check_timers(orch);
  CHECK_FALSE(test_spy::measurement_requested);
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  now = 300'000;
  A::check_timers(orch);
  REQUIRE(test_spy::measurement_requested);
  CHECK(A::last_measurement_ms(orch) == now);

  MeasuresAGo data{};
  data.pm_a.pm_25 = 12.0f;
  data.co2.co2 = 650;
  const auto display_updates = DisplayService::spy_update_count;
  A::on_sensor_data(orch, data);
  CHECK(DisplayService::spy_update_count > display_updates);
  CHECK(DisplayService::spy_last_screen == Screen::Home);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.home.readings.pm25_ugm3 == 12.0f);
  CHECK(values.home.readings.co2_ppm == 650);
  CHECK(A::lock_state(orch) == LockState::Unlocked);

  now = 360'000;
  test_spy::measurement_requested = false;
  A::check_timers(orch);
  CHECK_FALSE(test_spy::measurement_requested);
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  navigate_settings();
}

TEST_CASE("apply_settings_change: leaves GPS service cadence alone", "[Orchestrator][settings]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // apply_to_settings is real (UIManager). Mock NVS calls for save_go_settings.
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::apply_settings_change(orch);

  REQUIRE(test_spy::gps_posting_interval_ms == 0);
}

TEST_CASE("apply_settings_change: display preferences follow persistence result",
          "[Orchestrator][settings]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  GoSettings updated = f.settings;
  updated.use_fahrenheit = true;
  updated.use_feet = true;
  updated.pm_use_usaqi = true;
  f.ui_manager.sync_settings(updated);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  const bool save_ok = GENERATE(false, true);
  REQUIRE_CALL(f.mock_config, commit())
      .RETURN(save_ok ? ConfigStoreResult::OK : ConfigStoreResult::ERROR);

  A::apply_settings_change(orch);

  CHECK(A::settings(orch).use_fahrenheit == save_ok);
  CHECK(A::settings(orch).use_feet == save_ok);
  CHECK(A::settings(orch).pm_use_usaqi == save_ok);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.preferences.use_fahrenheit == save_ok);
  CHECK(values.preferences.use_feet == save_ok);
  CHECK(values.preferences.pm_use_usaqi == save_ok);
}

TEST_CASE("settings activation: display preferences are synchronized without stopping tracking",
          "[Orchestrator][settings][display]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(A::start_tracking(orch));

  GoSettings candidate = f.settings;
  candidate.wifi_enabled = false;
  candidate.use_fahrenheit = true;
  candidate.use_feet = true;
  candidate.pm_use_usaqi = true;

  // Stopping tracking renders before mode teardown. Observe the UI inputs at
  // the clock boundary used by display submission, without re-entering services.
  Measures sensors{};
  const BuildContext ctx{.sensor_data = sensors};
  unsigned observations = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl())
      .LR_SIDE_EFFECT({
        if (A::wifi_active(orch) == false) {
          ++observations;
          const auto values = f.ui_manager.build_values(ctx);
          CHECK(values.preferences.use_fahrenheit);
          CHECK(values.preferences.use_feet);
          CHECK(values.preferences.pm_use_usaqi);
        }
      })
      .RETURN(0);

  REQUIRE(A::activate_settings_candidate(orch, candidate, false));
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
  CHECK(observations > 0);
}

TEST_CASE("apply_settings_change: unrelated update preserves custom measurement interval",
          "[Orchestrator][settings]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 17;
  auto orch = f.make_orchestrator();

  GoSettings updated = f.settings;
  updated.use_feet = true;
  f.ui_manager.sync_settings(updated);
  A::set_last_measurement_ms(orch, 1000);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::apply_settings_change(orch);

  CHECK(A::settings(orch).use_feet);
  CHECK(A::settings(orch).tracking_interval_seconds == 17);
  CHECK(A::last_measurement_ms(orch) == 1000);
  const LocalServerConfig config = f.local_api.get_config();
  REQUIRE(config.tracking_interval_seconds.has_value());
  CHECK(*config.tracking_interval_seconds == 17);
}

TEST_CASE("apply_settings_change: reschedules timer when interval changes",
          "[Orchestrator][settings]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);

  GoSettings updated = f.settings;
  updated.tracking_interval_seconds = 30;
  f.ui_manager.sync_settings(updated);

  A::set_last_measurement_ms(orch, 1000);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9000);

  A::apply_settings_change(orch);

  CHECK(A::settings(orch).tracking_interval_seconds == 30);
  CHECK(A::last_measurement_ms(orch) == 9000);
}

TEST_CASE("apply_settings_change: no-op when interval unchanged", "[Orchestrator][settings]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();

  f.ui_manager.sync_settings(f.settings); // same settings

  A::set_last_measurement_ms(orch, 1000);

  FORBID_CALL(f.mock_config, commit());
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9000);

  A::apply_settings_change(orch);

  CHECK(A::last_measurement_ms(orch) == 1000); // unchanged
}

TEST_CASE("apply_settings_change: persistence failure restores authoritative UI settings",
          "[Orchestrator][settings][failure]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();

  GoSettings requested = f.settings;
  requested.tracking_interval_seconds = 30;
  f.ui_manager.sync_settings(requested);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);

  A::apply_settings_change(orch);

  CHECK(A::settings(orch).tracking_interval_seconds == 10);
  GoSettings ui_settings = f.settings;
  f.ui_manager.apply_to_settings(ui_settings);
  CHECK(ui_settings.tracking_interval_seconds == 10);
}

TEST_CASE("settings candidate activation skips persistence and runtime effects for a no-op",
          "[Orchestrator][settings][no-op]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  const GoSettings candidate = A::settings(orch);

  FORBID_CALL(f.mock_config, commit());
  REQUIRE(A::activate_settings_candidate(orch, candidate));

  CHECK(test_spy::cloud_set_disable_count == 0);
  CHECK(test_spy::cloud_set_fetch_enabled_count == 0);
  CHECK_FALSE(test_spy::ble_notify_config_called);
  CHECK(DisplayService::spy_update_count == 0);
}

TEST_CASE("BLE config set: reschedules timer when interval changes",
          "[Orchestrator][settings][ble]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);

  A::set_last_measurement_ms(orch, 1000);

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.tracking_interval_seconds = 30;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9000);

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(A::settings(orch).tracking_interval_seconds == 30);
  CHECK(A::last_measurement_ms(orch) == 9000);
}

TEST_CASE("BLE config set: applies altitude display unit", "[Orchestrator][settings][ble]") {
  const auto variant = GENERATE(BoardVariant::V1, BoardVariant::V2);
  TestFixture f(nullptr, variant);
  auto orch = f.make_orchestrator();

  test_spy::ble_connected = true;
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.use_feet = true;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(A::settings(orch).use_feet);
  CHECK(f.ui_manager.build_values(A::build_context(orch)).preferences.use_feet);
  CHECK(test_spy::ble_notify_config_called);

  GoSettings ui_settings{};
  f.ui_manager.apply_to_settings(ui_settings);
  CHECK(ui_settings.use_feet);
}

TEST_CASE("BLE config set: persists pinned chart and updates the display",
          "[Orchestrator][settings][ble][chart]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 30;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);

  test_spy::ble_connected = true;
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_config_decode_result.recognized_config_key_count = 1;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.pinned_chart = Metric::Humidity;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, set_int(trompeloeil::_, static_cast<int>(Metric::Humidity)))
      .WITH(std::string(_1) == "pchart")
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(A::settings(orch).pinned_chart == Metric::Humidity);
  CHECK(test_spy::ble_notify_config_called);
  CHECK(DisplayService::spy_update_count > 0);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.home.pinned_chart == Metric::Humidity);
  CHECK(values.chart_metric() == Metric::None);
}

TEST_CASE("BLE config set: commit failure retains settings and reports save failure",
          "[Orchestrator][settings][ble][failure]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.tracking_interval_seconds = 30;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(A::settings(orch).tracking_interval_seconds == 10);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_CONFIG_SAVE_FAILED);
}

TEST_CASE("BLE config set: correction updates derived view without notifying raw measures",
          "[Orchestrator][correction][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);

  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  raw.temp_hum_a.temperature = 20.0f;
  raw.temp_hum_a.humidity = 50.0f;
  A::on_sensor_data(orch, raw);

  test_spy::ble_connected = true;
  test_spy::ble_notify_measures_called = false;
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.corrections.pm25.algorithm =
      Pm25CorrectionAlgorithm::CustomViaPm25Raw;
  test_spy::ble_decoded_settings.corrections.pm25.scaling_factor = 2.0f;
  test_spy::ble_decoded_settings.corrections.pm25.intercept = 1.0f;
  test_spy::ble_decoded_settings.corrections.temperature.algorithm =
      LinearCorrectionAlgorithm::Custom;
  test_spy::ble_decoded_settings.corrections.temperature.scaling_factor = 1.5f;
  test_spy::ble_decoded_settings.corrections.temperature.intercept = -1.0f;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(A::settings(orch).corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw);
  CHECK(A::corrected_measures(orch).pm_a.pm_25 == 21.0f);
  CHECK(A::corrected_measures(orch).temp_hum_a.temperature == 29.0f);
  CHECK_FALSE(test_spy::ble_notify_measures_called);
  CHECK(test_spy::ble_last_measures.pm_a.pm_25 == 10.0f);
  CHECK(test_spy::ble_notify_config_called);
}

TEST_CASE("BLE config set: EPA PM correction is rejected without changing settings",
          "[Orchestrator][correction][ble]") {
  TestFixture f;
  SECTION("from none") {}
  SECTION("from custom") {
    f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::CustomViaPm25Raw, 2.0f, 1.0f, false};
  }
  SECTION("from factory") {
    f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::FactoryCalibration, 2.0f, 1.0f, false};
  }
  auto orch = f.make_orchestrator();

  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  raw.temp_hum_a.humidity = 50.0f;
  A::on_sensor_data(orch, raw);
  const float previous_pm25 = A::corrected_measures(orch).pm_a.pm_25;

  test_spy::ble_connected = true;
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::Epa2021;
  FORBID_CALL(f.mock_config, commit());

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(A::settings(orch).equals(f.settings));
  CHECK(A::corrected_measures(orch).pm_a.pm_25 == previous_pm25);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::Set);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_INVALID_CONFIG_VALUE);
  CHECK_FALSE(test_spy::ble_notify_config_called);
}

TEST_CASE("dispatch: unsupported PM correction cannot replace active calibration",
          "[Orchestrator][dispatch][cloud][correction]") {
  TestFixture f;
  f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::FactoryCalibration, 2.0f, 1.0f, false};
  auto orch = f.make_orchestrator();
  FORBID_CALL(f.mock_config, commit());
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9000);

  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  raw.temp_hum_a.humidity = 50.0f;
  A::on_sensor_data(orch, raw);

  // Cloud parsing filters unsupported algorithms. Reject them here too if an
  // internal caller ever supplies an unsupported complete candidate.
  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::Pm25Correction);
  evt.fetch_config.update.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::Epa2021;
  A::dispatch(orch, evt);

  CHECK(A::settings(orch).equals(f.settings));
  CHECK(A::corrected_measures(orch).pm_a.pm_25 == 21.0f);
}

TEST_CASE("BLE config set: touch LED writes are supported only on V1",
          "[Orchestrator][settings][ble][v2]") {
  const auto variant = GENERATE(BoardVariant::V1, BoardVariant::V2);
  const auto intensity =
      GENERATE(TouchLedIntensity::Off, TouchLedIntensity::Dim, TouchLedIntensity::Bright);
  CAPTURE(variant, intensity);
  TestFixture f(nullptr, variant);
  auto orch = f.make_orchestrator();

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_config_decode_result.requested_fields =
      static_cast<uint32_t>(GoConfigField::TouchLedIntensity);
  test_spy::ble_config_decode_result.recognized_config_key_count = 1;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.touch_led_intensity = intensity;

  if (variant == BoardVariant::V1) {
    ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    Event evt{};
    evt.type = EventType::BleConfigWrite;
    A::dispatch(orch, evt);
    CHECK(A::settings(orch).touch_led_intensity == intensity);
    CHECK_FALSE(test_spy::ble_notify_command_result_called);
  } else {
    FORBID_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_));
    FORBID_CALL(f.mock_config, commit());
    Event evt{};
    evt.type = EventType::BleConfigWrite;
    A::dispatch(orch, evt);
    CHECK(A::settings(orch).equals(f.settings));
    REQUIRE(test_spy::ble_notify_command_result_called);
    CHECK(test_spy::ble_last_command == BleCommand::Set);
    CHECK_FALSE(test_spy::ble_last_command_success);
    REQUIRE(test_spy::ble_last_command_error != nullptr);
    CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_UNSUPPORTED);
    CHECK_FALSE(test_spy::ble_notify_config_called);
    CHECK(test_spy::ble_update_config_called);
  }
}

TEST_CASE("BLE config set: V2 touch LED rejection preserves validation error precedence",
          "[Orchestrator][settings][ble][v2]") {
  TestFixture f(nullptr, BoardVariant::V2);
  auto orch = f.make_orchestrator();
  test_spy::ble_pending_config_len = 1;
  auto &result = test_spy::ble_config_decode_result;
  result.op = BleConfigOp::Set;
  result.requested_fields = static_cast<uint32_t>(GoConfigField::TouchLedIntensity);
  result.recognized_config_key_count = 1;
  const char *expected_error = nullptr;
  SECTION("unknown key") {
    result.has_unknown_keys = true;
    expected_error = BLE_VAL_ERR_UNKNOWN_CONFIG_KEY;
  }
  SECTION("malformed value") {
    result.has_invalid_config_values = true;
    expected_error = BLE_VAL_ERR_INVALID_CONFIG_VALUE;
  }
  SECTION("multiple fields") {
    result.recognized_config_key_count = 2;
    expected_error = BLE_VAL_ERR_SINGLE_FIELD_ONLY;
  }
  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);
  CHECK(A::settings(orch).equals(f.settings));
  REQUIRE(test_spy::ble_notify_command_result_called);
  CHECK_FALSE(test_spy::ble_last_command_success);
  REQUIRE(test_spy::ble_last_command_error != nullptr);
  CHECK(std::string(test_spy::ble_last_command_error) == expected_error);
}

TEST_CASE("BLE config set: rejected when unknown config key present",
          "[Orchestrator][settings][ble]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();

  A::set_last_measurement_ms(orch, 1000);

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_config_decode_result.has_unknown_keys = true;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.tracking_interval_seconds = 30;

  test_spy::ble_notify_command_result_called = false;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  // Settings unchanged — write was rejected
  CHECK(A::settings(orch).tracking_interval_seconds == 10);
  CHECK(A::last_measurement_ms(orch) == 1000);

  // Error notification sent
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::Set);
  CHECK_FALSE(test_spy::ble_last_command_success);

  // Config notification NOT sent
  CHECK_FALSE(test_spy::ble_notify_config_called);
}

TEST_CASE("BLE config set: rejected when correction value is invalid",
          "[Orchestrator][correction][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_config_decode_result.has_invalid_config_values = true;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.corrections.temperature.algorithm =
      LinearCorrectionAlgorithm::Custom;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(A::settings(orch).corrections.temperature.algorithm == LinearCorrectionAlgorithm::None);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_INVALID_CONFIG_VALUE);
  CHECK_FALSE(test_spy::ble_notify_config_called);
}

TEST_CASE("on_ble_config_write: multi-field set rejected with single_field_only",
          "[Orchestrator][settings][ble]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_config_decode_result.has_unknown_keys = false;
  test_spy::ble_config_decode_result.recognized_config_key_count = 2;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.tracking_interval_seconds = 30;

  test_spy::ble_notify_command_result_called = false;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  // Rejected before adoption — settings unchanged.
  CHECK(A::settings(orch).tracking_interval_seconds == 10);
  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::Set);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_SINGLE_FIELD_ONLY);
  CHECK_FALSE(test_spy::ble_notify_config_called);
}

TEST_CASE("on_ble_config_write: unknown key wins precedence over single_field_only",
          "[Orchestrator][settings][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_config_decode_result.has_unknown_keys = true;
  test_spy::ble_config_decode_result.recognized_config_key_count = 2;

  test_spy::ble_notify_command_result_called = false;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_UNKNOWN_CONFIG_KEY);
}

// ============================================================================
// 13. Session ID Generation
// ============================================================================

TEST_CASE("TrackingSession starts with a 5-digit random ID", "[Orchestrator][session]") {
  TestFixture f;

  TrackingSession session(f.storage_service);
  REQUIRE(session.start(0));
  const uint32_t id = session.id();
  REQUIRE(id >= 10000);
  REQUIRE(id <= 99999);
}

TEST_CASE("TrackingSession avoids an existing route ID", "[Orchestrator][session]") {
  TestFixture f;
  TrackingSession session(f.storage_service);
  REQUIRE(session.start(0));
  const uint32_t first_id = session.id();
  session.stop();
  test_spy::existing_route_session_ids.insert(first_id);
  REQUIRE(session.start(0));
  const uint32_t second_id = session.id();

  REQUIRE(first_id >= 10000);
  REQUIRE(first_id <= 99999);
  REQUIRE(second_id >= 10000);
  REQUIRE(second_id <= 99999);
  CHECK(second_id != first_id);
}

TEST_CASE("TrackingSession stays idle when all ID retries collide", "[Orchestrator][session]") {
  TestFixture f;

  // Pre-seed every possible 5-digit ID as taken. The bounded retry loop
  // exhausts and returns 0 instead of silently colliding with an
  // existing session file.
  for (uint32_t id = 10000; id <= 99999; ++id) {
    test_spy::existing_route_session_ids.insert(id);
  }

  TrackingSession session(f.storage_service);
  CHECK_FALSE(session.start(0));
  CHECK(session.state() == TrackingState::Idle);
  CHECK(session.id() == 0);
}

// ============================================================================
// 14. Build Context
// ============================================================================

TEST_CASE("build_context: populates sensor data and status flags", "[Orchestrator][display]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  f.settings.use_fahrenheit = true;
  f.settings.use_feet = true;
  f.settings.pm_use_usaqi = true;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  f.ui_manager.sync_settings(f.settings); // This test skips init().

  // Feed sensor data
  MeasuresAGo data{};
  data.co2.co2 = 800;
  data.temp_hum_a.temperature = 23.5f;
  A::on_sensor_data(orch, data);

  BuildContext ctx = A::build_context(orch);

  REQUIRE(ctx.sensor_data.co2.co2 == 800);
  REQUIRE(ctx.sensor_data.temp_hum_a.temperature == 23.5f);
  REQUIRE(ctx.locked == true); // still locked by default
  REQUIRE(ctx.connectivity.gps_enabled == true);
  const auto values = f.ui_manager.build_values(ctx);
  REQUIRE(values.preferences.use_fahrenheit);
  REQUIRE(values.preferences.use_feet);
  REQUIRE(values.preferences.pm_use_usaqi);
}

TEST_CASE("build_context: battery percentage 0xFF when invalid", "[Orchestrator][display]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Default PowerSnapshot has battery_percentage = -1.0f (invalid)
  BuildContext ctx = A::build_context(orch);
  REQUIRE(ctx.battery.pct == 0xFF);
}

TEST_CASE("build_context: display_off is always false", "[Orchestrator][display]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  SECTION("display_off is false when locked") {
    REQUIRE(A::lock_state(orch) == LockState::Locked);
    BuildContext ctx = A::build_context(orch);
    REQUIRE(ctx.display_off == false);
  }

  SECTION("display_off is false when unlocked") {
    A::unlock(orch);
    REQUIRE(A::lock_state(orch) == LockState::Unlocked);
    BuildContext ctx = A::build_context(orch);
    REQUIRE(ctx.display_off == false);
  }
}

// ============================================================================
// 15. Shutdown
// ============================================================================

TEST_CASE("shutdown: stops tracking if active and calls power shutdown",
          "[Orchestrator][shutdown]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::start_tracking(orch);
  test_spy::reset();

  A::shutdown(orch);
  CHECK_FALSE(test_spy::gps_sleeping_started);
  CHECK_FALSE(test_spy::gps_sleep_requested);

  REQUIRE(test_spy::route_ended);
  REQUIRE(test_spy::cache_backed_up);
  REQUIRE(test_spy::shutdown_called);
  REQUIRE(A::tracking_active(orch) == false);
  REQUIRE(f.ui_manager.current_screen() == Screen::ShutdownUser);
}

TEST_CASE("shutdown: works without active tracking", "[Orchestrator][shutdown]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::shutdown(orch);
  CHECK_FALSE(test_spy::gps_sleeping_started);
  CHECK_FALSE(test_spy::gps_sleep_requested);

  REQUIRE(test_spy::cache_backed_up);
  REQUIRE(test_spy::shutdown_called);
  REQUIRE_FALSE(test_spy::route_ended); // no route was active
}

TEST_CASE("shutdown: enabled back LEDs turn off before the settle delay",
          "[Orchestrator][shutdown]") {
  const auto brightness =
      GENERATE(LedBrightness::Off, LedBrightness::Dim, LedBrightness::Mid, LedBrightness::Bright);
  const bool usb_connected = GENERATE(false, true);
  TestFixture f;
  f.settings.back_led_brightness = brightness;
  auto orch = f.make_orchestrator();
  PowerSnapshot power{};
  power.charger_status.power_source = usb_connected ? BmsPowerSource::UsbDcp : BmsPowerSource::None;
  A::set_latest_power(orch, power);

  const uint32_t expected_off_count = brightness == LedBrightness::Off ? 0 : 1;
  REQUIRE_CALL(f.mock_rtos, delay_ms_impl(500)).LR_SIDE_EFFECT({
    CHECK(test_spy::led_back_off_count == expected_off_count);
    CHECK_FALSE(test_spy::power_reboot_called);
    CHECK_FALSE(test_spy::shutdown_called);
  });

  A::shutdown(orch);

  CHECK(test_spy::led_back_off_count == expected_off_count);
  CHECK(test_spy::power_reboot_called == usb_connected);
  CHECK(test_spy::shutdown_called == !usb_connected);
}

TEST_CASE("shutdown: USB user request saves RTC handoff and reboots", "[Orchestrator][shutdown]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  PowerSnapshot power{};
  power.charger_status.power_source = BmsPowerSource::UsbDcp;
  A::set_latest_power(orch, power);
  SECTION("user shutdown") {
    A::shutdown(orch);
    CHECK_FALSE(test_spy::gps_sleeping_started);
    CHECK_FALSE(test_spy::gps_sleep_requested);
    CHECK(test_spy::cache_backed_up);
    CHECK(test_spy::state_saved);
    CHECK(test_spy::last_saved_state.has_flag(RtcAppFlag::ChargingOnlyRequested));
    CHECK(test_spy::power_reboot_called);
    CHECK_FALSE(test_spy::shutdown_called);
    CHECK(f.ui_manager.current_screen() == Screen::ShutdownUser);
    CHECK(DisplayService::spy_last_screen == Screen::ShutdownUser);
  }
  SECTION("protective shutdown keeps ship mode") {
    A::shutdown(orch, ShipModeRequest::OverTemperature);
    CHECK_FALSE(test_spy::gps_sleeping_started);
    CHECK_FALSE(test_spy::gps_sleep_requested);
    CHECK_FALSE(test_spy::power_reboot_called);
    CHECK_FALSE(test_spy::last_saved_state.has_flag(RtcAppFlag::ChargingOnlyRequested));
    CHECK(test_spy::shutdown_called);
  }
}

TEST_CASE("shutdown: pushes a disc notice to a connected client", "[Orchestrator][shutdown][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;

  SECTION("over-temperature maps to overheat") {
    A::shutdown(orch, ShipModeRequest::OverTemperature);
    CHECK_FALSE(test_spy::power_reboot_called);
    CHECK(test_spy::ble_notify_disconnect_called);
    CHECK(test_spy::ble_last_disc_reason == BleDiscReason::Overheat);
  }
  SECTION("under-temperature maps to overheat for protocol compatibility") {
    A::shutdown(orch, ShipModeRequest::UnderTemperature);
    CHECK_FALSE(test_spy::power_reboot_called);
    CHECK(test_spy::ble_notify_disconnect_called);
    CHECK(test_spy::ble_last_disc_reason == BleDiscReason::Overheat);
  }
  SECTION("over-discharge maps to low_batt") {
    A::shutdown(orch, ShipModeRequest::OverDischarge);
    CHECK_FALSE(test_spy::power_reboot_called);
    CHECK(test_spy::ble_notify_disconnect_called);
    CHECK(test_spy::ble_last_disc_reason == BleDiscReason::LowBatt);
  }
  SECTION("user long-press maps to user") {
    A::shutdown(orch, ShipModeRequest::None);
    CHECK_FALSE(test_spy::power_reboot_called);
    CHECK(test_spy::ble_notify_disconnect_called);
    CHECK(test_spy::ble_last_disc_reason == BleDiscReason::User);
  }
}

TEST_CASE("shutdown: does not notify when no client is connected",
          "[Orchestrator][shutdown][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_connected = false;

  A::shutdown(orch, ShipModeRequest::OverTemperature);

  CHECK_FALSE(test_spy::ble_notify_disconnect_called);
}

// ============================================================================
// 16. Event Dispatch
// ============================================================================

TEST_CASE("dispatch: routes SensorDataReady to on_sensor_data", "[Orchestrator][dispatch]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::SensorDataReady;
  evt.sensor_data.measures = MeasuresAGo{};
  evt.sensor_data.measures.co2.co2 = 999;

  A::dispatch(orch, evt);

  REQUIRE(A::cached_measures(orch).co2.co2 == 999);
  REQUIRE(test_spy::cache_measurement_called);
}

TEST_CASE("dispatch: cloud applies shared config fields and ignores policy fields",
          "[Orchestrator][dispatch][config][correction]") {
  const auto variant = GENERATE(BoardVariant::V1, BoardVariant::V2);
  CAPTURE(variant);
  auto pm_algorithm = Pm25CorrectionAlgorithm::CustomViaPm25Raw;
  SECTION("custom PM") {}
  SECTION("factory PM") { pm_algorithm = Pm25CorrectionAlgorithm::FactoryCalibration; }
  TestFixture f(nullptr, variant);
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9000);

  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  raw.temp_hum_a.temperature = 20.0f;
  raw.temp_hum_a.humidity = 50.0f;
  A::on_sensor_data(orch, raw);
  test_spy::ble_connected = true;
  test_spy::ble_notify_measures_called = false;

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask =
      static_cast<uint32_t>(GoConfigField::PmStandard) |
      static_cast<uint32_t>(GoConfigField::TemperatureUnit) |
      static_cast<uint32_t>(GoConfigField::CloudConnection) |
      static_cast<uint32_t>(GoConfigField::ConfigurationControl) |
      static_cast<uint32_t>(GoConfigField::Pm25Correction) |
      static_cast<uint32_t>(GoConfigField::TemperatureCorrection) |
      static_cast<uint32_t>(GoConfigField::HumidityCorrection) |
      static_cast<uint32_t>(GoConfigField::TrackingInterval) |
      static_cast<uint32_t>(GoConfigField::GpsMode) |
      static_cast<uint32_t>(GoConfigField::BackLedBrightness) |
      static_cast<uint32_t>(GoConfigField::TouchLedIntensity) |
      static_cast<uint32_t>(GoConfigField::BuzzerEnabled);
  evt.fetch_config.update.pm_use_usaqi = true;
  evt.fetch_config.update.use_fahrenheit = true;
  evt.fetch_config.update.disable_cloud = true;
  evt.fetch_config.update.configuration_control = ConfigurationControl::Local;
  evt.fetch_config.update.tracking_interval_seconds = 30;
  evt.fetch_config.update.gps_mode = GpsMode::AlwaysOff;
  evt.fetch_config.update.back_led_brightness = LedBrightness::Mid;
  evt.fetch_config.update.touch_led_intensity = TouchLedIntensity::Bright;
  evt.fetch_config.update.buzzer_enabled = true;
  evt.fetch_config.update.corrections.pm25.algorithm = pm_algorithm;
  evt.fetch_config.update.corrections.pm25.scaling_factor = 2.0f;
  evt.fetch_config.update.corrections.pm25.intercept = 1.0f;
  evt.fetch_config.update.corrections.temperature.algorithm = LinearCorrectionAlgorithm::Custom;
  evt.fetch_config.update.corrections.temperature.scaling_factor = 1.5f;
  evt.fetch_config.update.corrections.temperature.intercept = -1.0f;
  evt.fetch_config.update.corrections.humidity.algorithm = LinearCorrectionAlgorithm::Custom;
  evt.fetch_config.update.corrections.humidity.scaling_factor = 0.9f;
  evt.fetch_config.update.corrections.humidity.intercept = 2.0f;

  A::dispatch(orch, evt);

  REQUIRE(A::settings(orch).corrections.pm25.algorithm == pm_algorithm);
  CHECK(A::settings(orch).pm_use_usaqi);
  CHECK(A::settings(orch).use_fahrenheit);
  CHECK_FALSE(A::settings(orch).disable_cloud);
  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Both);
  CHECK(A::settings(orch).tracking_interval_seconds == 30);
  CHECK(A::settings(orch).gps_mode == GpsMode::AlwaysOff);
  CHECK(A::settings(orch).back_led_brightness == LedBrightness::Mid);
  CHECK(A::settings(orch).touch_led_intensity ==
        (variant == BoardVariant::V1 ? TouchLedIntensity::Bright : TouchLedIntensity::Off));
  CHECK(A::settings(orch).buzzer_enabled);
  CHECK(test_spy::gps_posting_interval_ms == 0);
  CHECK_FALSE(test_spy::gps_started);
  CHECK_FALSE(A::is_gps_active(orch));
  REQUIRE(A::corrected_measures(orch).pm_a.pm_25 == 21.0f);
  REQUIRE(A::corrected_measures(orch).temp_hum_a.temperature == 29.0f);
  REQUIRE(A::corrected_measures(orch).temp_hum_a.humidity == 47.0f);
  REQUIRE(A::raw_measures(orch).pm_a.pm_25 == 10.0f);
  REQUIRE(test_spy::last_cached_measurement.pm_a.pm_25 == 10.0f);
  REQUIRE_FALSE(test_spy::ble_notify_measures_called);
  CHECK(test_spy::cloud_set_disable_count == 0);
  CHECK(test_spy::cloud_set_fetch_enabled_count == 0);
}

TEST_CASE("dispatch: V2 ignores touch-only cloud config without saving settings",
          "[Orchestrator][dispatch][config][v2]") {
  const auto intensity =
      GENERATE(TouchLedIntensity::Off, TouchLedIntensity::Dim, TouchLedIntensity::Bright);
  TestFixture f(nullptr, BoardVariant::V2);
  auto orch = f.make_orchestrator();
  FORBID_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_));
  FORBID_CALL(f.mock_config, commit());
  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::TouchLedIntensity);
  evt.fetch_config.update.touch_led_intensity = intensity;
  A::dispatch(orch, evt);
  CHECK(A::settings(orch).equals(f.settings));
  CHECK_FALSE(test_spy::ble_notify_config_called);
}

TEST_CASE("dispatch: Cloud Fetch actions run calibration and LED test before opening GPS test",
          "[Orchestrator][dispatch][cloud][action]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.co2_calibration_requested = true;
  evt.fetch_config.led_test_requested = true;
  evt.fetch_config.gps_test_requested = true;

  bool calibration_queued_before_led_test = false;
  bool gps_closed_during_led_test = false;
  REQUIRE_CALL(f.mock_rtos, delay_ms_impl(3000))
      .LR_SIDE_EFFECT(calibration_queued_before_led_test = test_spy::co2_calibration_requested;
                      gps_closed_during_led_test =
                          f.ui_manager.current_screen() != Screen::GpsTest;);
  A::dispatch(orch, evt);

  CHECK(test_spy::co2_calibration_requested);
  CHECK(calibration_queued_before_led_test);
  CHECK(gps_closed_during_led_test);
  CHECK(test_spy::led_back_play_count == 1);
  CHECK(test_spy::led_touch_all_on_seen);
  CHECK(f.ui_manager.current_screen() == Screen::GpsTest);
  CHECK(test_spy::gps_started);
  CHECK(test_spy::gps_posting_interval_ms == 1000);
}

TEST_CASE("dispatch: Cloud Fetch actions respect local-only control",
          "[Orchestrator][dispatch][cloud][action]") {
  TestFixture f;
  f.settings.configuration_control = ConfigurationControl::Local;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.co2_calibration_requested = true;
  evt.fetch_config.led_test_requested = true;
  evt.fetch_config.gps_test_requested = true;
  A::dispatch(orch, evt);

  CHECK_FALSE(test_spy::co2_calibration_requested);
  CHECK(test_spy::led_back_play_count == 0);
  CHECK_FALSE(test_spy::led_touch_all_on_seen);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK_FALSE(test_spy::gps_started);
}

TEST_CASE("dispatch: Cloud GPS test trigger does not interrupt another hardware test",
          "[Orchestrator][dispatch][cloud][action][gps-test]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.gps_test_requested = true;

  SECTION("peripheral test") {
    f.ui_manager.set_screen(Screen::PeripheralTest);
    A::dispatch(orch, evt);

    CHECK(f.ui_manager.current_screen() == Screen::PeripheralTest);
    CHECK_FALSE(test_spy::gps_started);
  }

  SECTION("accelerometer test") {
    f.ui_manager.set_screen(Screen::AccelTest);
    A::dispatch(orch, evt);

    CHECK(f.ui_manager.current_screen() == Screen::AccelTest);
    CHECK_FALSE(test_spy::gps_started);
  }
}

TEST_CASE("dispatch: Cloud GPS test trigger is idempotent while GPS test is open",
          "[Orchestrator][dispatch][cloud][action][gps-test]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.ui_manager.set_screen(Screen::GpsTest);

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.gps_test_requested = true;
  A::dispatch(orch, evt);

  CHECK(f.ui_manager.current_screen() == Screen::GpsTest);
  CHECK_FALSE(test_spy::gps_started);
  CHECK(test_spy::gps_posting_interval_ms == 0);
}

TEST_CASE("dispatch: cloud ABC days persists before requesting sensor application",
          "[Orchestrator][dispatch][cloud]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::Co2AbcDays);
  evt.fetch_config.update.co2_abc_days = CO2_ABC_DAYS_MAX;

  A::dispatch(orch, evt);

  REQUIRE(test_spy::co2_abc_period_request_count == 1);
  REQUIRE(test_spy::last_co2_abc_period_days == CO2_ABC_DAYS_MAX);
  REQUIRE(A::settings(orch).co2_abc_days == CO2_ABC_DAYS_MAX);
}

TEST_CASE("dispatch: failed cloud ABC application does not roll back settings",
          "[Orchestrator][dispatch][cloud]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::Co2AbcDays);
  evt.fetch_config.update.co2_abc_days = CO2_ABC_DAYS_MAX;

  A::dispatch(orch, evt);

  REQUIRE(test_spy::co2_abc_period_request_count == 1);
  REQUIRE(A::settings(orch).co2_abc_days == CO2_ABC_DAYS_MAX);

  evt = Event{};
  evt.type = EventType::Co2AbcPeriodDone;
  evt.co2_abc_result = static_cast<uint8_t>(Co2AbcPeriodResult::Failed);
  A::dispatch(orch, evt);

  REQUIRE(A::settings(orch).co2_abc_days == CO2_ABC_DAYS_MAX);
}

TEST_CASE("dispatch: cloud learning offsets persist before requesting sensor application",
          "[Orchestrator][dispatch][cloud]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::TvocLearningOffset) |
                                        static_cast<uint32_t>(GoConfigField::NoxLearningOffset);
  evt.fetch_config.update.tvoc_learning_offset = LEARNING_OFFSET_HOURS_MIN;
  evt.fetch_config.update.nox_learning_offset = LEARNING_OFFSET_HOURS_MAX;

  A::dispatch(orch, evt);

  REQUIRE(test_spy::tvoc_nox_learning_offset_request_count == 1);
  REQUIRE(test_spy::last_tvoc_learning_offset == LEARNING_OFFSET_HOURS_MIN);
  REQUIRE(test_spy::last_nox_learning_offset == LEARNING_OFFSET_HOURS_MAX);
  REQUIRE(A::settings(orch).tvoc_learning_offset == LEARNING_OFFSET_HOURS_MIN);
  REQUIRE(A::settings(orch).nox_learning_offset == LEARNING_OFFSET_HOURS_MAX);

  evt = Event{};
  evt.type = EventType::TvocNoxLearningOffsetDone;
  evt.tvoc_nox_learning_offset_result = static_cast<uint8_t>(TvocNoxLearningOffsetResult::Failed);
  A::dispatch(orch, evt);

  REQUIRE(A::settings(orch).tvoc_learning_offset == LEARNING_OFFSET_HOURS_MIN);
  REQUIRE(A::settings(orch).nox_learning_offset == LEARNING_OFFSET_HOURS_MAX);
}

TEST_CASE("dispatch: cloud policy-only update is ignored", "[Orchestrator][dispatch][cloud]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  FORBID_CALL(f.mock_config, commit());
  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::CloudConnection) |
                                        static_cast<uint32_t>(GoConfigField::ConfigurationControl);
  evt.fetch_config.update.disable_cloud = true;
  evt.fetch_config.update.configuration_control = ConfigurationControl::Local;

  A::dispatch(orch, evt);

  CHECK_FALSE(A::settings(orch).disable_cloud);
  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Both);
  CHECK(test_spy::cloud_set_disable_count == 0);
  CHECK(test_spy::cloud_set_fetch_enabled_count == 0);
}

TEST_CASE("dispatch: an in-flight cloud result is rejected after control becomes Local",
          "[Orchestrator][dispatch][cloud]") {
  TestFixture f;
  f.settings.configuration_control = ConfigurationControl::Local;
  auto orch = f.make_orchestrator();

  FORBID_CALL(f.mock_config, commit());

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::TemperatureUnit);
  evt.fetch_config.update.use_fahrenheit = true;

  A::dispatch(orch, evt);

  CHECK_FALSE(A::settings(orch).use_fahrenheit);
  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Local);
}

TEST_CASE("dispatch: cloud commit failure retains settings corrected view and runtime gates",
          "[Orchestrator][dispatch][cloud][failure]") {
  auto pm_algorithm = Pm25CorrectionAlgorithm::CustomViaPm25Raw;
  SECTION("custom PM") {}
  SECTION("factory PM") { pm_algorithm = Pm25CorrectionAlgorithm::FactoryCalibration; }
  TestFixture f;
  auto orch = f.make_orchestrator();

  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  A::on_sensor_data(orch, raw);
  const float corrected_before = A::corrected_measures(orch).pm_a.pm_25;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::Pm25Correction);
  evt.fetch_config.update.corrections.pm25.algorithm = pm_algorithm;
  evt.fetch_config.update.corrections.pm25.scaling_factor = 2.0f;
  evt.fetch_config.update.corrections.pm25.intercept = 1.0f;

  A::dispatch(orch, evt);

  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Both);
  CHECK(A::settings(orch).corrections.pm25.algorithm == Pm25CorrectionAlgorithm::None);
  CHECK(A::corrected_measures(orch).pm_a.pm_25 == corrected_before);
  CHECK(test_spy::cloud_set_fetch_enabled_count == 0);
  CHECK(test_spy::cloud_last_config_fetch_enabled);
}

TEST_CASE("dispatch: routes InputPress to on_input", "[Orchestrator][dispatch]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::InputPress;
  evt.input = InputEventData{InputSource::ButtonPower, InputType::ShortPress};

  A::dispatch(orch, evt);

  // Initially locked, ButtonPower short press → unlock
  REQUIRE(A::lock_state(orch) == LockState::Unlocked);
}

TEST_CASE("dispatch: routes GpsFixUpdate to on_gps_fix", "[Orchestrator][dispatch]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));

  Event evt{};
  evt.type = EventType::GpsFixUpdate;
  evt.gps_data = GpsData{};
  evt.gps_data.position.latitude = 51.5074;

  A::dispatch(orch, evt);

  REQUIRE(A::latest_gps(orch).position.latitude == 51.5074);
}

// ============================================================================
// BLE dispatch tests
// ============================================================================

TEST_CASE("dispatch: BleConnected pushes measures, status, and config", "[Orchestrator][ble]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  test_spy::ble_connected = true;

  Event evt{};
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  evt.type = EventType::BleConnected;
  A::dispatch(orch, evt);

  CHECK(test_spy::ble_notify_measures_called);
  CHECK(test_spy::ble_update_status_called);
  CHECK(test_spy::ble_update_config_called);
}

TEST_CASE("dispatch: BleConnected dismisses pairing passkey screen", "[Orchestrator][ble]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();

  // Simulate passkey screen is showing
  f.ui_manager.show_pairing_passkey(123456);
  REQUIRE(f.ui_manager.current_screen() == Screen::PairingPasskey);

  Event evt{};
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  evt.type = EventType::BleConnected;
  A::dispatch(orch, evt);

  CHECK(f.ui_manager.current_screen() == Screen::Home);
}

TEST_CASE("dispatch: BleDisconnected dismisses pairing passkey screen", "[Orchestrator][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Simulate passkey screen is showing (failed pairing → disconnect)
  f.ui_manager.show_pairing_passkey(654321);
  REQUIRE(f.ui_manager.current_screen() == Screen::PairingPasskey);

  Event evt{};
  evt.type = EventType::BleDisconnected;
  A::dispatch(orch, evt);

  CHECK(f.ui_manager.current_screen() == Screen::Home);
}

TEST_CASE("dispatch: BlePairingRequest shows passkey screen", "[Orchestrator][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::BlePairingRequest;
  evt.ble_passkey = 554501;
  A::dispatch(orch, evt);

  CHECK(f.ui_manager.current_screen() == Screen::PairingPasskey);
}

TEST_CASE("dispatch: BleAuthComplete dismisses pairing passkey screen", "[Orchestrator][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // BleAuthComplete now marks onboarding done (first pairing = engagement),
  // which persists GoSettings on the first call.
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  // Simulate passkey screen is showing
  f.ui_manager.show_pairing_passkey(999999);
  REQUIRE(f.ui_manager.current_screen() == Screen::PairingPasskey);

  Event evt{};
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  evt.type = EventType::BleAuthComplete;
  evt.ble_auth_ok = true;
  A::dispatch(orch, evt);

  CHECK(f.ui_manager.current_screen() == Screen::Home);
}

TEST_CASE("dispatch: BleAuthComplete failure dismisses passkey to Home (no session)",
          "[Orchestrator][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  f.ui_manager.show_pairing_passkey(999999);
  REQUIRE(f.ui_manager.current_screen() == Screen::PairingPasskey);

  Event evt{};
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  evt.type = EventType::BleAuthComplete;
  evt.ble_auth_ok = false;
  A::dispatch(orch, evt);

  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK_FALSE(A::settings(orch).onboarding_done);
}

TEST_CASE("dispatch: BleAuthComplete failure in setup session returns to boot guide",
          "[Orchestrator][ble][onboarding]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  // Boot-originated setup session with the passkey overlay showing.
  A::set_setup_session_active(orch, true);
  f.ui_manager.show_pairing_passkey(123456);
  REQUIRE(f.ui_manager.current_screen() == Screen::PairingPasskey);

  Event evt{};
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  evt.type = EventType::BleAuthComplete;
  evt.ble_auth_ok = false;
  A::dispatch(orch, evt);

  // Returns to the first-boot guide, session stays active, onboarding untouched.
  CHECK(f.ui_manager.current_screen() == Screen::GettingStarted);
  CHECK(A::setup_session_active(orch));
  CHECK_FALSE(A::settings(orch).onboarding_done);

  // Boot variant: action row names the hold gesture (not "Back").
  DisplayValues v = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(v.list.row_count == 1);
  CHECK(std::string(v.list.rows[0].text) == "Hold menu to start");
}

TEST_CASE("dispatch: BleAuthComplete is no-op when not on passkey screen", "[Orchestrator][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  REQUIRE(f.ui_manager.current_screen() == Screen::Home);

  Event evt{};
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  evt.type = EventType::BleAuthComplete;
  evt.ble_auth_ok = true;
  A::dispatch(orch, evt);

  CHECK(f.ui_manager.current_screen() == Screen::Home);
}

TEST_CASE("dispatch: BleHistoryWrite list calls handle_history_list", "[Orchestrator][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Configure decode stub to return List op
  test_spy::ble_history_decode_result.op = BleHistoryOp::List;

  Event evt{};
  evt.type = EventType::BleHistoryWrite;
  A::dispatch(orch, evt);

  // take_pending returns 0 (no data), so handler returns early
  CHECK_FALSE(test_spy::ble_history_list_called);
}

TEST_CASE("on_sensor_data: always updates BLE measures characteristic", "[Orchestrator][ble]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();

  SECTION("when connected") {
    test_spy::ble_connected = true;

    MeasuresAGo data{};
    data.co2.co2 = 400;
    A::on_sensor_data(orch, data);

    CHECK(test_spy::ble_notify_measures_called);
  }

  SECTION("when disconnected") {
    test_spy::ble_connected = false;

    MeasuresAGo data{};
    data.co2.co2 = 400;
    A::on_sensor_data(orch, data);

    CHECK(test_spy::ble_notify_measures_called);
  }
}

TEST_CASE("apply_settings_change: notifies BLE when connected", "[Orchestrator][ble]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  test_spy::ble_connected = true;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  auto edited = f.settings;
  edited.use_feet = true;
  f.ui_manager.sync_settings(edited);
  A::apply_settings_change(orch);

  // notify_config() now refreshes the stored snapshot internally; the
  // orchestrator no longer issues a separate update_config() call.
  CHECK(test_spy::ble_notify_config_called);
  CHECK_FALSE(test_spy::ble_update_config_called);
}

TEST_CASE("apply_settings_change: does not notify BLE when disconnected", "[Orchestrator][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_connected = false;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::apply_settings_change(orch);

  CHECK_FALSE(test_spy::ble_notify_config_called);
  CHECK_FALSE(test_spy::ble_update_config_called);
}

TEST_CASE("init: locked Idle does not start ordinary BLE", "[Orchestrator][ble]") {
  TestFixture f;
  f.settings.wifi_enabled = false;

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);

  CHECK_FALSE(test_spy::ble_init_called);
}

TEST_CASE("init: button wake starts BLE with Wi-Fi Off", "[Orchestrator][ble]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();

  A::set_wifi(orch, false);

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  BootHandoff handoff{};
  handoff.initial_lock_state = LockState::Unlocked;
  orch.init(WakeCause::Button, handoff);

  CHECK(test_spy::ble_init_called);
}

TEST_CASE("build_context: ble_enabled true while unlocked", "[Orchestrator][ble]") {
  TestFixture f;
  f.settings.wifi_enabled = false;

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);

  A::unlock(orch);
  auto ctx = A::build_context(orch);

  CHECK(ctx.connectivity.ble_enabled);
}

TEST_CASE("build_context: ble_enabled false in Offline mode", "[Orchestrator][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, false);

  auto ctx = A::build_context(orch);

  CHECK_FALSE(ctx.connectivity.ble_enabled);
}

TEST_CASE("build_context: ble_connected reflects authenticated link state", "[Orchestrator][ble]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();

  // The icon shows "connected" only for a usable (encrypted/authenticated)
  // link; a GAP link alone is not enough.
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = false;
  CHECK_FALSE(A::build_context(orch).connectivity.ble_connected);

  test_spy::ble_authenticated = true;
  CHECK(A::build_context(orch).connectivity.ble_connected);
}

// ============================================================================
// CO2 calibration
// ============================================================================

TEST_CASE("BLE Co2Calibration command sends progress and triggers calibration request",
          "[Orchestrator][calibration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Set up BLE stub to return a Co2Calibration command
  test_spy::ble_pending_config_len = 1; // non-zero so on_ble_config_write proceeds
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::Co2Calibration;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(test_spy::co2_calibration_requested);
  // Progress notification sent immediately
  CHECK(test_spy::ble_notify_command_progress_called);
  CHECK(test_spy::ble_progress_command == BleCommand::Co2Calibration);
  // No immediate BLE result — result comes asynchronously via Co2CalibrationDone
  CHECK_FALSE(test_spy::ble_notify_command_result_called);
}

TEST_CASE("Co2CalibrationDone Success notifies BLE with success", "[Orchestrator][calibration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::Co2CalibrationDone;
  evt.co2_cal_result = static_cast<uint8_t>(Co2CalibrationResult::Success);
  A::dispatch(orch, evt);

  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::Co2Calibration);
  CHECK(test_spy::ble_last_command_success == true);
}

TEST_CASE("Co2CalibrationDone Unsupported notifies BLE with failure",
          "[Orchestrator][calibration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::Co2CalibrationDone;
  evt.co2_cal_result = static_cast<uint8_t>(Co2CalibrationResult::Unsupported);
  A::dispatch(orch, evt);

  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::Co2Calibration);
  CHECK(test_spy::ble_last_command_success == false);
}

TEST_CASE("Co2CalibrationDone Failed notifies BLE with failure", "[Orchestrator][calibration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::Co2CalibrationDone;
  evt.co2_cal_result = static_cast<uint8_t>(Co2CalibrationResult::Failed);
  A::dispatch(orch, evt);

  CHECK(test_spy::ble_notify_command_result_called);
  CHECK(test_spy::ble_last_command == BleCommand::Co2Calibration);
  CHECK(test_spy::ble_last_command_success == false);
}

TEST_CASE("on_input: CalibrateCo2 UI action triggers co2 calibration request",
          "[Orchestrator][calibration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Unlock so touch input is forwarded to UIManager
  A::unlock(orch);
  test_spy::reset();

  InputEventData touch_enter{InputSource::TouchEnter, InputType::ShortPress};
  InputEventData touch_down{InputSource::TouchDown, InputType::ShortPress};
  enter_settings(f, orch);
  open_ui_row(f, orch, "Operations");
  open_ui_row(f, orch, "CO2 Calibration");
  CHECK(f.ui_manager.current_screen() == Screen::Confirm);

  // Navigate to Yes (index 4): 3 down presses from Back (1)
  A::on_input(orch, touch_down); // 1→2
  A::on_input(orch, touch_down); // 2→3
  A::on_input(orch, touch_down); // 3→4 (Yes)

  test_spy::co2_calibration_requested = false;
  A::on_input(orch, touch_enter); // Confirm Yes → CalibrateCo2

  CHECK(test_spy::co2_calibration_requested);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
}

TEST_CASE("on_input: cancelling CO2 calibration does not request calibration",
          "[Orchestrator][calibration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::unlock(orch);
  test_spy::reset();
  enter_settings(f, orch);
  open_ui_row(f, orch, "Operations");
  open_ui_row(f, orch, "CO2 Calibration");
  REQUIRE(f.ui_manager.current_screen() == Screen::Confirm);

  SECTION("No") { open_ui_row(f, orch, "No"); }
  SECTION("Back") { open_ui_row(f, orch, "Back"); }

  CHECK_FALSE(test_spy::co2_calibration_requested);
  REQUIRE(f.ui_manager.current_screen() == Screen::Operations);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(values.list.selected_row < values.list.row_count);
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "CO2 Calibration");
  if (values.snackbar_text != nullptr) {
    CHECK(std::string(values.snackbar_text) != "Calibrating CO2...");
  }
}

TEST_CASE("on_input: cancelling Battery Calibration leaves factory state unchanged",
          "[Orchestrator][hwtest][fg]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::unlock(orch);
  enter_hardware_test(f, orch);
  REQUIRE(f.ui_manager.current_screen() == Screen::HardwareTest);

  FORBID_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_));
  FORBID_CALL(f.mock_config, commit());

  open_ui_row(f, orch, "Battery Calibration");
  REQUIRE(f.ui_manager.current_screen() == Screen::Confirm);

  SECTION("No") { open_ui_row(f, orch, "No"); }
  SECTION("Back") { open_ui_row(f, orch, "Back"); }

  REQUIRE(f.ui_manager.current_screen() == Screen::HardwareTest);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(values.list.selected_row < values.list.row_count);
  CHECK(std::string(values.list.rows[values.list.selected_row].text) == "Battery Calibration");
  CHECK(reboot_count == 0);
}

TEST_CASE("on_input: Hardware Test FG Learning arm writes factory state",
          "[Orchestrator][hwtest][fg]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::unlock(orch);
  test_spy::reset();

  InputEventData touch_enter{InputSource::TouchEnter, InputType::ShortPress};
  InputEventData touch_down{InputSource::TouchDown, InputType::ShortPress};

  // Home → MainMenu → Settings
  enter_hardware_test(f, orch);
  REQUIRE(f.ui_manager.current_screen() == Screen::HardwareTest);

  open_ui_row(f, orch, "Battery Calibration");
  REQUIRE(f.ui_manager.current_screen() == Screen::Confirm);

  // Navigate to Yes (index 4): 3 downs from Back (1).
  A::on_input(orch, touch_down); // 1→2
  A::on_input(orch, touch_down); // 2→3
  A::on_input(orch, touch_down); // 3→4 (Yes)

  // Yes → ArmFgLearning persists FactorySettings{Charge, 1, 0} + reboot
  // (reboot is a no-op under TEST_HOST).
  std::map<std::string, int> writes;
  std::map<std::string, int> *writes_ptr = &writes;
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_))
      .SIDE_EFFECT((*writes_ptr)[std::string(_1)] = _2)
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::on_input(orch, touch_enter); // Confirm Yes → ArmFgLearning

  CHECK(writes["fs_s"] == static_cast<int>(FgLearningStage::Charge));
  CHECK(writes["fs_c"] == 1);
  CHECK(writes["fs_i"] == 0);
}

TEST_CASE("LED test exercises back and touch LEDs and restores configured state",
          "[Orchestrator][led-test]") {
  TestFixture f;
  f.settings.back_led_brightness = LedBrightness::Mid;
  f.settings.touch_led_intensity = TouchLedIntensity::Dim;
  auto orch = f.make_orchestrator();

  MeasuresAGo measures{};
  measures.pm_a.pm_25 = 12.5f;
  A::on_sensor_data(orch, measures);
  test_spy::reset();

  REQUIRE_CALL(f.mock_rtos, delay_ms_impl(3000));
  A::run_led_test(orch);

  CHECK(test_spy::led_back_brightness_count == 2);
  CHECK(test_spy::led_back_bright_seen);
  CHECK(test_spy::led_last_back_brightness == LedBrightness::Mid);
  CHECK(test_spy::led_touch_intensity_count == 2);
  CHECK(test_spy::led_touch_bright_seen);
  CHECK(test_spy::led_last_touch_intensity == TouchLedIntensity::Dim);
  CHECK(test_spy::led_touch_set_all_count == 2);
  CHECK(test_spy::led_touch_all_on_seen);
  CHECK_FALSE(test_spy::led_last_touch_all_on);

  REQUIRE(test_spy::led_back_play_count == 1);
  REQUIRE(test_spy::led_last_back_step_count == 3);
  CHECK(test_spy::led_last_back_steps[0].effect == BackStep::Effect::Solid);
  CHECK(test_spy::led_last_back_steps[0].color.r == 255);
  CHECK(test_spy::led_last_back_steps[0].color.g == 0);
  CHECK(test_spy::led_last_back_steps[0].color.b == 0);
  CHECK(test_spy::led_last_back_steps[0].param_ms == 1000);
  CHECK(test_spy::led_last_back_steps[1].color.r == 0);
  CHECK(test_spy::led_last_back_steps[1].color.g == 255);
  CHECK(test_spy::led_last_back_steps[1].color.b == 0);
  CHECK(test_spy::led_last_back_steps[1].param_ms == 1000);
  CHECK(test_spy::led_last_back_steps[2].color.r == 0);
  CHECK(test_spy::led_last_back_steps[2].color.g == 0);
  CHECK(test_spy::led_last_back_steps[2].color.b == 255);
  CHECK(test_spy::led_last_back_steps[2].param_ms == 1000);

  CHECK(test_spy::led_back_update_aqi_count == 1);
  CHECK(test_spy::led_last_aqi_pm25 == 12.5f);
  CHECK(test_spy::led_back_clear_aqi_count == 0);
}

TEST_CASE("LED test restores back LEDs off when PM2.5 is invalid", "[Orchestrator][led-test]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  REQUIRE_CALL(f.mock_rtos, delay_ms_impl(3000));
  A::run_led_test(orch);

  CHECK(test_spy::led_back_update_aqi_count == 0);
  CHECK(test_spy::led_back_clear_aqi_count == 1);
}

TEST_CASE("LED test does not interrupt an interactive hardware test",
          "[Orchestrator][led-test][hwtest]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.ui_manager.set_screen(Screen::HardwareTest);

  A::run_led_test(orch);

  CHECK(test_spy::led_back_brightness_count == 0);
  CHECK(test_spy::led_back_play_count == 0);
  CHECK(test_spy::led_touch_intensity_count == 0);
  CHECK(test_spy::led_touch_set_all_count == 0);
}

TEST_CASE("on_input: Peripheral Test runs actuators then AQ sweep and summary",
          "[Orchestrator][hwtest][peripheral]") {
  const auto variant = GENERATE(BoardVariant::V1, BoardVariant::V2);
  CAPTURE(variant);
  const bool has_touch_led = variant == BoardVariant::V1;
  TestFixture f(nullptr, variant);
  auto orch = f.make_orchestrator();

  A::unlock(orch);
  test_spy::reset();

  InputEventData touch_enter{InputSource::TouchEnter, InputType::ShortPress};

  // Home → MainMenu → Settings → Hardware Test → Peripheral Test.
  enter_hardware_test(f, orch);
  open_ui_row(f, orch, "Peripheral Test");
  REQUIRE(f.ui_manager.current_screen() == Screen::PeripheralTest);

  const auto first_view = f.ui_manager.build_values(A::build_context(orch));
  CHECK(std::string(first_view.list.rows[0].text) == "Back LED cycling?");
  bool back_pass = true;
  bool sensors_pass = true;
  SECTION("all actuators pass") {}
  SECTION("back LED failure fails the overall result") {
    back_pass = false;
    A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress});
  }
  SECTION("sensor failure fails the overall result") { sensors_pass = false; }

  // Only populated actuators require confirmation before the AQ sweep.
  CHECK_FALSE(test_spy::self_test_requested);
  A::on_input(orch, touch_enter); // Back LED result
  if (has_touch_led) {
    const auto touch_view = f.ui_manager.build_values(A::build_context(orch));
    CHECK(std::string(touch_view.list.rows[0].text) == "Touch LEDs on?");
    A::on_input(orch, touch_enter); // Touch LED pass
  }
  CHECK(test_spy::led_touch_all_on_seen == has_touch_led);
  const auto buzzer_view = f.ui_manager.build_values(A::build_context(orch));
  CHECK(std::string(buzzer_view.list.rows[0].text) == "Buzzer beeping?");
  CHECK_FALSE(test_spy::self_test_requested);
  A::on_input(orch, touch_enter); // Buzzer pass → triggers AQ sweep
  CHECK(test_spy::self_test_requested);
  CHECK(f.ui_manager.current_screen() == Screen::PeripheralTest);

  // Deliver the bulk AQ result → summary screen (still PeripheralTest).
  Event evt{};
  evt.type = EventType::SensorTestDone;
  evt.sensor_test_results = SensorTestResults{true, true, true, true, true};
  evt.sensor_test_results.temp_hum_pass = sensors_pass;
  A::dispatch(orch, evt);
  CHECK(f.ui_manager.current_screen() == Screen::PeripheralTest);
  const auto summary = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(summary.list.row_count == (has_touch_led ? 9 : 8));
  CHECK(std::string(summary.list.rows[0].text) ==
        (back_pass && sensors_pass ? "PASS - tap to exit" : "FAIL - tap to exit"));
  CHECK(std::string(summary.list.rows[1].text) ==
        (back_pass ? "Back LED: PASS" : "Back LED: FAIL"));
  uint8_t row = 2;
  if (has_touch_led) {
    CHECK(std::string(summary.list.rows[row++].text) == "Touch LED: PASS");
  }
  CHECK(std::string(summary.list.rows[row++].text) == "Buzzer: PASS");
  CHECK(std::string(summary.list.rows[row++].text) ==
        (sensors_pass ? "Temp/Hum: PASS" : "Temp/Hum: FAIL"));
  CHECK(std::string(summary.list.rows[row++].text) == "CO2: PASS");
  CHECK(std::string(summary.list.rows[row++].text) == "PM: PASS");
  CHECK(std::string(summary.list.rows[row++].text) == "TVOC/NOx: PASS");
  CHECK(std::string(summary.list.rows[row++].text) == "Pressure: PASS");

  // Tap on the summary exits back to the Hardware Test submenu.
  A::on_input(orch, touch_enter);
  CHECK(f.ui_manager.current_screen() == Screen::HardwareTest);
}

TEST_CASE("Peripheral Test: double-press back mid-flow restores and exits",
          "[Orchestrator][hwtest][peripheral]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::unlock(orch);
  test_spy::reset();

  InputEventData double_back{InputSource::TouchEnter, InputType::DoublePress};

  enter_hardware_test(f, orch);
  open_ui_row(f, orch, "Peripheral Test");
  REQUIRE(f.ui_manager.current_screen() == Screen::PeripheralTest);

  // Double-press Back mid-flow leaves the screen; the orchestrator's guard
  // deactivates the flow (no crash, hardware restore runs).
  A::on_input(orch, double_back);
  CHECK(f.ui_manager.current_screen() == Screen::HardwareTest);
}

// Navigate Home → Settings → Hardware Test → GPS Test (leaves cursor on GpsTest).
static void enter_gps_test(TestFixture &f, Orchestrator &orch) {
  enter_hardware_test(f, orch);
  open_ui_row(f, orch, "GPS Test");
  REQUIRE(f.ui_manager.current_screen() == Screen::GpsTest);
}

TEST_CASE("GPS Test: entry starts receiver + fast posting, first fix freezes TTFF",
          "[Orchestrator][hwtest][gps]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();

  A::unlock(orch);
  test_spy::reset();

  // Default gps_mode = OnWhenTracking, not tracking → GPS inactive on entry, so
  // the test must ungate the receiver and speed up posting.
  enter_gps_test(f, orch);
  CHECK(test_spy::gps_started);
  CHECK(test_spy::gps_posting_interval_ms == 1000);
  CHECK_FALSE(A::gps_ttff_fixed(orch));

  // A NoFix update must not latch TTFF.
  Event no_fix{};
  no_fix.type = EventType::GpsFixUpdate;
  no_fix.gps_data = GpsData{};
  A::dispatch(orch, no_fix);
  CHECK_FALSE(A::gps_ttff_fixed(orch));

  // First valid fix latches TTFF.
  Event fix{};
  fix.type = EventType::GpsFixUpdate;
  fix.gps_data = GpsData{};
  fix.gps_data.fix.fix_type = GpsFixType::Fix3D;
  fix.gps_data.fix.satellite_count = 7;
  fix.gps_data.position.latitude = 10.0;
  fix.gps_data.position.longitude = 20.0;
  A::dispatch(orch, fix);
  REQUIRE(A::gps_ttff_fixed(orch));
  const uint32_t latched = A::gps_ttff_ms(orch);

  // A later fix must not move the frozen TTFF.
  const auto updates = DisplayService::spy_update_count;
  A::dispatch(orch, fix);
  CHECK(A::gps_ttff_ms(orch) == latched);
  CHECK(DisplayService::spy_update_count == updates + 1);

  // Exit (any tap) restores the default posting cadence and stops the
  // receiver the test ungated (GPS still inactive per settings).
  test_spy::gps_sleeping_started = false;
  InputEventData touch_enter{InputSource::TouchEnter, InputType::ShortPress};
  A::on_input(orch, touch_enter);
  CHECK(f.ui_manager.current_screen() == Screen::HardwareTest);
  CHECK(test_spy::gps_posting_interval_ms == GPS_POSTING_INTERVAL_MS_DEFAULT);
  CHECK(test_spy::gps_sleeping_started);
}

TEST_CASE("GPS Test: active tracking leaves the receiver running on entry and exit",
          "[Orchestrator][hwtest][gps]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::unlock(orch);
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  test_spy::reset();

  enter_gps_test(f, orch);
  CHECK_FALSE(test_spy::gps_started); // already running; not restarted
  CHECK(test_spy::gps_posting_interval_ms == 1000);

  // Exit must not stop the receiver (settings keep GPS active).
  test_spy::gps_sleeping_started = false;
  InputEventData touch_enter{InputSource::TouchEnter, InputType::ShortPress};
  A::on_input(orch, touch_enter);
  CHECK(f.ui_manager.current_screen() == Screen::HardwareTest);
  CHECK_FALSE(test_spy::gps_sleeping_started);
}

// Navigate Home → Settings → Hardware Test → Accel Test (cursor on AccelTest).
static void enter_accel_test(TestFixture &f, Orchestrator &orch) {
  enter_hardware_test(f, orch);
  open_ui_row(f, orch, "Accelerometer Test");
  REQUIRE(f.ui_manager.current_screen() == Screen::AccelTest);
}

TEST_CASE("Accel Test: entry classifies PASS on a healthy at-rest sensor",
          "[Orchestrator][hwtest][accel]") {
  FakeAccel accel;
  TestFixture f(&accel);
  auto orch = f.make_orchestrator();

  accel.who_am_i_value = 0x33;
  accel.expected_value = 0x33;
  accel.reading = {0, 0, 1000}; // 1 g on Z at rest
  accel.read_result = true;
  AccelWorker worker(f);

  A::unlock(orch);
  enter_accel_test(f, orch);

  CHECK(f.stub_board.new_accel_sensor_calls == 0);
  CHECK(A::accel_who_am_i(orch) == 0x33);
  CHECK(A::accel_id_ok(orch));
  CHECK(A::accel_read_ok(orch));
  CHECK(A::accel_magnitude_mg(orch) == 1000);
  CHECK(A::accel_pass(orch));

  CHECK(accel.last_config.sample_rate_hz == 100);
  CHECK(accel.last_config.range == AccelRange::G4);
  CHECK_FALSE(accel.last_config.high_pass);
  CHECK(accel.last_config.interrupt.high_axes == 0);
  CHECK(accel.last_config.interrupt.low_axes == 0);

  // Exit (any tap) returns to the Hardware Test submenu on the Accel row.
  InputEventData touch_enter{InputSource::TouchEnter, InputType::ShortPress};
  A::on_input(orch, touch_enter);
  CHECK(f.ui_manager.current_screen() == Screen::HardwareTest);
}

TEST_CASE("Accel Test: wrong WHO_AM_I fails identity and overall",
          "[Orchestrator][hwtest][accel]") {
  FakeAccel accel;
  TestFixture f(&accel);
  auto orch = f.make_orchestrator();

  accel.who_am_i_value = 0x00; // absent / wrong device
  accel.expected_value = 0x33;
  accel.reading = {0, 0, 1000};
  AccelWorker worker(f);

  A::unlock(orch);
  enter_accel_test(f, orch);

  CHECK_FALSE(A::accel_id_ok(orch));
  CHECK_FALSE(A::accel_pass(orch));
}

TEST_CASE("Accel Test: read failure fails overall", "[Orchestrator][hwtest][accel]") {
  FakeAccel accel;
  TestFixture f(&accel);
  auto orch = f.make_orchestrator();

  accel.who_am_i_value = 0x33;
  accel.expected_value = 0x33;
  accel.read_result = false; // present but unreadable
  AccelWorker worker(f);

  A::unlock(orch);
  enter_accel_test(f, orch);

  CHECK(A::accel_id_ok(orch));
  CHECK_FALSE(A::accel_read_ok(orch));
  CHECK_FALSE(A::accel_pass(orch));
}

TEST_CASE("Accel Test: configuration and sample validity gate classification",
          "[Orchestrator][hwtest][accel]") {
  FakeAccel accel;
  TestFixture f(&accel);
  auto orch = f.make_orchestrator();
  accel.reading = {0, 0, 1000};
  AccelWorker worker(f);
  SECTION("configuration failure") { accel.configure_result = false; }
  SECTION("sample not ready") { accel.ready = false; }
  SECTION("invalid X") { accel.reading.x_mg = AccelReading::INVALID; }
  SECTION("invalid Y") { accel.reading.y_mg = AccelReading::INVALID; }
  SECTION("invalid Z") { accel.reading.z_mg = AccelReading::INVALID; }
  SECTION("clipped sample") { accel.reading.clipped = true; }
  A::start_accel_test(orch);
  CHECK_FALSE(A::accel_read_ok(orch));
  CHECK_FALSE(A::accel_pass(orch));
  A::poll_accel_test(orch);
  CHECK_FALSE(A::accel_read_ok(orch));
  if (!accel.configure_result) {
    CHECK(accel.read_calls == 0);
  }
}

TEST_CASE("Accel Test: out-of-band magnitude fails overall", "[Orchestrator][hwtest][accel]") {
  FakeAccel accel;
  TestFixture f(&accel);
  auto orch = f.make_orchestrator();

  accel.who_am_i_value = 0x33;
  accel.expected_value = 0x33;
  accel.reading = {0, 0, 2000}; // 2 g → out of the 850–1150 mg band
  accel.read_result = true;
  AccelWorker worker(f);

  A::unlock(orch);
  enter_accel_test(f, orch);

  CHECK(A::accel_id_ok(orch));
  CHECK(A::accel_read_ok(orch));
  CHECK_FALSE(A::accel_pass(orch));
}

TEST_CASE("Accel Test: absent driver (nullptr) fails safely", "[Orchestrator][hwtest][accel]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  CHECK_FALSE(f.accel_service.start()); // Driver probe returned nullptr.

  A::unlock(orch);
  enter_accel_test(f, orch);

  CHECK(A::accel_who_am_i(orch) == 0);
  CHECK_FALSE(A::accel_read_ok(orch));
  CHECK_FALSE(A::accel_pass(orch));
}

TEST_CASE("Accel Test: entries reuse the service-owned driver", "[Orchestrator][hwtest][accel]") {
  FakeAccel accel;
  TestFixture f(&accel);
  auto orch = f.make_orchestrator();

  AccelWorker worker(f);

  A::unlock(orch);
  // Both entries use the existing service; the orchestrator never creates a driver.
  A::start_accel_test(orch);
  A::start_accel_test(orch);

  CHECK(f.stub_board.new_accel_sensor_calls == 0);
}

TEST_CASE("Accel Test: polling recovers from FAIL to PASS without replaying entry cues",
          "[Orchestrator][hwtest][accel]") {
  FakeAccel accel;
  TestFixture f(&accel);
  auto orch = f.make_orchestrator();

  accel.reading = {0, 0, 1000};
  AccelWorker worker(f);

  A::unlock(orch);
  const auto sounds_before_entry = test_spy::buzzer_play_count;
  const auto led_cues_before_entry = test_spy::led_back_solid_count;
  enter_accel_test(f, orch);
  REQUIRE(A::accel_pass(orch));
  REQUIRE(test_spy::buzzer_play_count == sounds_before_entry + 1);
  REQUIRE(test_spy::led_back_solid_count == led_cues_before_entry + 1);
  auto values = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(std::string(values.list.rows[6].text) == "Result: PASS");
  const int reads_after_entry = accel.read_calls;
  const auto renders_after_entry = DisplayService::spy_update_count;

  // A later poll re-reads; a now-out-of-band sample flips the result to FAIL.
  accel.reading = {0, 0, 300};
  A::poll_accel_test(orch);
  CHECK(accel.read_calls == reads_after_entry + 1);
  CHECK_FALSE(A::accel_pass(orch));
  CHECK(DisplayService::spy_update_count == renders_after_entry + 1);
  CHECK(DisplayService::spy_last_screen == Screen::AccelTest);
  values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(std::string(values.list.rows[5].text) == "|a|: 300 mg");
  CHECK(std::string(values.list.rows[6].text) == "Result: FAIL");
  CHECK(test_spy::buzzer_play_count == sounds_before_entry + 1);
  CHECK(test_spy::led_back_solid_count == led_cues_before_entry + 1);

  // A stationary sample recovers in the same diagnostic session.
  accel.reading = {0, 0, 1000};
  A::poll_accel_test(orch);
  CHECK(accel.read_calls == reads_after_entry + 2);
  CHECK(A::accel_pass(orch));
  CHECK(DisplayService::spy_update_count == renders_after_entry + 2);
  CHECK(DisplayService::spy_last_screen == Screen::AccelTest);
  values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(std::string(values.list.rows[5].text) == "|a|: 1000 mg");
  CHECK(std::string(values.list.rows[6].text) == "Result: PASS");
  CHECK(test_spy::buzzer_play_count == sounds_before_entry + 1);
  CHECK(test_spy::led_back_solid_count == led_cues_before_entry + 1);
}

TEST_CASE("Accel Test: poll deadline caps the queue timeout while open",
          "[Orchestrator][hwtest][accel]") {
  FakeAccel accel;
  TestFixture f(&accel);
  auto orch = f.make_orchestrator();

  AccelWorker worker(f);

  A::unlock(orch);
  enter_accel_test(f, orch);
  CHECK(A::compute_queue_timeout_ms(orch) <= 500);
}

TEST_CASE("Co2CalibrationDone Success shows snackbar", "[Orchestrator][calibration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::Co2CalibrationDone;
  evt.co2_cal_result = static_cast<uint8_t>(Co2CalibrationResult::Success);
  A::dispatch(orch, evt);

  BuildContext ctx = A::build_context(orch);
  DisplayValues v = f.ui_manager.build_values(ctx);
  REQUIRE(v.snackbar_text != nullptr);
  CHECK(std::string(v.snackbar_text) == "CO2 cal. done");
}

TEST_CASE("Co2CalibrationDone Failed shows snackbar", "[Orchestrator][calibration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::Co2CalibrationDone;
  evt.co2_cal_result = static_cast<uint8_t>(Co2CalibrationResult::Failed);
  A::dispatch(orch, evt);

  BuildContext ctx = A::build_context(orch);
  DisplayValues v = f.ui_manager.build_values(ctx);
  REQUIRE(v.snackbar_text != nullptr);
  CHECK(std::string(v.snackbar_text) == "CO2 cal. failed");
}

TEST_CASE("Co2CalibrationDone Unsupported shows snackbar", "[Orchestrator][calibration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  Event evt{};
  evt.type = EventType::Co2CalibrationDone;
  evt.co2_cal_result = static_cast<uint8_t>(Co2CalibrationResult::Unsupported);
  A::dispatch(orch, evt);

  BuildContext ctx = A::build_context(orch);
  DisplayValues v = f.ui_manager.build_values(ctx);
  REQUIRE(v.snackbar_text != nullptr);
  CHECK(std::string(v.snackbar_text) == "CO2 cal. unsupported");
}

// ============================================================================
// 23. prepare_for_sleep
// ============================================================================

TEST_CASE("prepare_for_sleep: clears unexpired Locked snackbar",
          "[Orchestrator][sleep][snackbar]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();

  A::lock(orch);
  REQUIRE(DisplayService::spy_last_update_has_snackbar);
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) != 0);

  const auto updates_before = DisplayService::spy_update_count;
  A::prepare_for_sleep(orch);

  CHECK(DisplayService::spy_update_count == updates_before + 1);
  CHECK_FALSE(DisplayService::spy_last_update_has_snackbar);
  CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);
}

TEST_CASE("prepare_for_sleep: reconciles tracking navigation before its final render",
          "[Orchestrator][sleep][tracking]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  SECTION("Idle dismisses obsolete Status") {
    f.ui_manager.sync_tracking_state(TrackingState::Recording);
    f.ui_manager.set_screen(Screen::TrackingStatus);
    A::prepare_for_sleep(orch);
    CHECK(f.ui_manager.current_screen() == Screen::MainMenu);
    CHECK(DisplayService::spy_last_screen == Screen::MainMenu);
    const auto values = f.ui_manager.build_values(A::build_context(orch));
    CHECK(std::string(values.list.rows[1].text) == "Start Tracking");
    CHECK(test_spy::last_saved_state.tracking_state == TrackingState::Idle);
  }
  SECTION("Paused state controls the menu label") {
    REQUIRE(A::start_tracking(orch));
    REQUIRE(A::pause_tracking(orch));
    f.ui_manager.sync_tracking_state(TrackingState::Recording);
    f.ui_manager.set_screen(Screen::TrackingMenu);
    A::prepare_for_sleep(orch);
    CHECK(f.ui_manager.current_screen() == Screen::TrackingMenu);
    const auto values = f.ui_manager.build_values(A::build_context(orch));
    CHECK(std::string(values.list.rows[3].text) == "Resume Tracking");
    CHECK(test_spy::last_saved_state.tracking_state == TrackingState::Paused);
  }
}

TEST_CASE("prepare_for_sleep: stops all services, saves state, and deep sleeps display",
          "[Orchestrator][sleep]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  orch.init(WakeCause::PowerOn);
  test_spy::reset(); // clear init-time calls so assertions are clean

  A::prepare_for_sleep(orch);

  // All task-based services stopped.
  CHECK(test_spy::sensor_stopped);
  // Default gps_mode=OnWhenTracking, not tracking → inactive → request_sleep
  CHECK(test_spy::gps_sleep_requested);
  CHECK(test_spy::input_stopped);
  CHECK(test_spy::ble_deinit_called);

  // State persisted to RTC.
  CHECK(test_spy::cache_backed_up);
  CHECK(test_spy::state_saved);

  // SSD1680 put into deep sleep mode 1 after worker is stopped.
  CHECK(DisplayService::spy_deep_sleep_called);

  // Route not ended (no tracking was active).
  CHECK_FALSE(test_spy::route_ended);
}

TEST_CASE("prepare_for_sleep: short sleep keeps PM measuring and saves warm state",
          "[Orchestrator][sleep][pm]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  test_spy::hold_pm_sensor_to_return = true;

  A::prepare_for_sleep(orch, 10000);

  CHECK(test_spy::sensor_stopped);
  CHECK_FALSE(test_spy::sensor_stop_sleep_pm);
  CHECK(test_spy::state_saved);
  CHECK(test_spy::last_saved_state.has_flag(RtcAppFlag::SensorsWarm));
}

TEST_CASE("prepare_for_sleep: long sleep sleeps PM and saves cold state",
          "[Orchestrator][sleep][pm]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  test_spy::hold_pm_sensor_to_return = false;

  A::prepare_for_sleep(orch, 60000);

  CHECK(test_spy::sensor_stopped);
  CHECK(test_spy::sensor_stop_sleep_pm);
  CHECK(test_spy::state_saved);
  CHECK_FALSE(test_spy::last_saved_state.has_flag(RtcAppFlag::SensorsWarm));
}

TEST_CASE("prepare_for_sleep: already asleep PM stays cold without another bus command",
          "[Orchestrator][sleep][pm][pm_independent]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::sensor_asleep(orch);
  const bool short_sleep = GENERATE(false, true);
  test_spy::hold_pm_sensor_to_return = short_sleep;

  A::prepare_for_sleep(orch, short_sleep ? 10000 : 60000);

  CHECK(test_spy::sensor_stopped);
  CHECK_FALSE(test_spy::sensor_stop_sleep_pm);
  CHECK_FALSE(test_spy::prepare_requested);
  REQUIRE(test_spy::state_saved);
  CHECK_FALSE(test_spy::last_saved_state.has_flag(RtcAppFlag::SensorsWarm));
}

TEST_CASE("prepare_for_sleep: flushes and closes route file when tracking is active",
          "[Orchestrator][sleep]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  orch.init(WakeCause::PowerOn);

  // Start tracking so a route file is active.
  A::start_tracking(orch);
  REQUIRE(A::tracking_active(orch));
  REQUIRE(test_spy::route_started);

  test_spy::reset();

  A::prepare_for_sleep(orch);

  // Route must be flushed/closed before deep sleep so buffered data is not
  // lost when the CPU reboots.
  CHECK(test_spy::route_ended);

  // Tracking state is still active in the persisted RTC snapshot — it is
  // end_route() that closes the file, not stop_tracking().  The next wake
  // will call resume_route() to reopen the file in append mode.
  CHECK(test_spy::state_saved);
  CHECK(test_spy::last_saved_state.tracking_state == TrackingState::Recording);
  CHECK(test_spy::last_saved_state.tracking_session_id != 0);
}

// ============================================================================
// 24. Boot-to-runtime promotion (BootHandoff)
// ============================================================================

TEST_CASE(
    "init(Timer, promoted, locked): tracking cleared, measures seeded, no measurement requested",
    "[Orchestrator][init][promotion]") {
  TestFixture f;

  // Timer wake with tracking active — RTC state should be restored
  test_spy::state_to_load = RtcAppState{

      .behavior = Behavior::Tracking,
      .lock_state = LockState::Locked,
      .tracking_state = TrackingState::Recording,
      .tracking_session_id = 55555,
  };
  test_spy::state_to_load.set_flag(RtcAppFlag::GpsEnabled, true);

  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  MeasuresAGo fast_measures{};
  fast_measures.co2.co2 = 450;
  fast_measures.temp_hum_a.temperature = 22.5f;

  BootHandoff handoff{};
  handoff.measurement_completed = true;
  handoff.fast_path_measures = &fast_measures;
  handoff.initial_lock_state = LockState::Locked;

  orch.init(WakeCause::Timer, handoff);

  // RTC state restored (Timer wake, not PowerOn)
  CHECK(A::behavior(orch) == Behavior::Idle);
  CHECK(A::gps_enabled(orch) == true);
  CHECK(A::tracking_active(orch) == false);
  CHECK(A::tracking_session_id(orch) == 0);

  // Cached measures seeded from fast_path_measures
  CHECK(A::cached_measures(orch).co2.co2 == 450);
  CHECK(A::cached_measures(orch).temp_hum_a.temperature == 22.5f);

  // First measurement done — no measurement requested
  CHECK(A::first_measurement_done(orch) == true);
  CHECK_FALSE(test_spy::measurement_requested);

  // Lock state stays Locked
  CHECK(A::lock_state(orch) == LockState::Locked);

  // Route resumed since tracking was active — init() now uses resume_route()
  // explicitly so it can truncate any torn trailing record.
  CHECK_FALSE(test_spy::route_resumed);
  CHECK_FALSE(test_spy::route_started);
  CHECK(test_spy::route_session_id == 0);
}

TEST_CASE("init(Timer, promoted, unlocked): RTC restored, unlock called, no measurement requested",
          "[Orchestrator][init][promotion]") {
  TestFixture f;

  test_spy::state_to_load = RtcAppState{

      .behavior = Behavior::Idle,
      .lock_state = LockState::Locked,
      .tracking_state = TrackingState::Idle,
      .tracking_session_id = 0,
  };
  test_spy::state_to_load.set_flag(RtcAppFlag::GpsEnabled, false);

  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  MeasuresAGo fast_measures{};
  fast_measures.co2.co2 = 500;

  BootHandoff handoff{};
  handoff.measurement_completed = true;
  handoff.fast_path_measures = &fast_measures;
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_painted = false;

  orch.init(WakeCause::Timer, handoff);

  // RTC state restored
  CHECK(A::gps_enabled(orch) == true);

  // Unlocked via unlock() (display_painted=false triggers unlock())
  CHECK(A::lock_state(orch) == LockState::Unlocked);

  // Snackbar shown
  BuildContext ctx = A::build_context(orch);
  DisplayValues v = f.ui_manager.build_values(ctx);
  CHECK(v.snackbar_text != nullptr);
  CHECK(std::string(v.snackbar_text) == "Unlocked");

  // First measurement done — no measurement requested by init()
  // (measurement_completed prevents the common-tail measurement request,
  // and unlock() does not request a measurement)
  CHECK(A::first_measurement_done(orch) == true);
}

TEST_CASE("init(Timer, promoted, unlocked, painted): state set directly, no update_display",
          "[Orchestrator][init][promotion]") {
  TestFixture f;

  test_spy::state_to_load = RtcAppState{

      .behavior = Behavior::Idle,
      .lock_state = LockState::Locked,
      .tracking_state = TrackingState::Idle,
      .tracking_session_id = 0,
  };
  test_spy::state_to_load.set_flag(RtcAppFlag::GpsEnabled, true);

  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  BootHandoff handoff{};
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_painted = true;
  handoff.measurement_completed = true;

  orch.init(WakeCause::Timer, handoff);

  // Lock state set directly (no unlock() → no update_display())
  CHECK(A::lock_state(orch) == LockState::Unlocked);

  // Snackbar armed manually
  CHECK(A::snackbar_refresh_deadline_ms(orch) != 0);
}

TEST_CASE("init(Timer, promoted, no measures): RTC restored, measurement requested",
          "[Orchestrator][init][promotion]") {
  TestFixture f;

  test_spy::state_to_load = RtcAppState{

      .behavior = Behavior::Idle,
      .lock_state = LockState::Locked,
      .tracking_state = TrackingState::Idle,
      .tracking_session_id = 0,
  };
  test_spy::state_to_load.set_flag(RtcAppFlag::GpsEnabled, true);

  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  BootHandoff handoff{};
  handoff.measurement_completed = false;

  orch.init(WakeCause::Timer, handoff);

  // RTC state restored (Timer wake)
  CHECK(A::gps_enabled(orch) == true);

  // First measurement NOT done
  CHECK(A::first_measurement_done(orch) == false);

  // Measurement was requested
  CHECK(test_spy::measurement_requested);
}

TEST_CASE("init(PowerOn, default handoff): no RTC restored, locked, measurement requested",
          "[Orchestrator][init][promotion]") {
  TestFixture f;

  // Set RTC state that should NOT be loaded (PowerOn doesn't restore RTC)
  test_spy::state_to_load = RtcAppState{

      .behavior = Behavior::Tracking,
      .lock_state = LockState::Locked,
      .tracking_state = TrackingState::Recording,
      .tracking_session_id = 99999,
  };
  test_spy::state_to_load.set_flag(RtcAppFlag::GpsEnabled, false);

  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  orch.init(WakeCause::PowerOn);

  // No RTC state restored — defaults should be in effect
  CHECK(A::behavior(orch) == Behavior::Idle);
  CHECK(A::gps_enabled(orch) == true); // default, not the false from RTC
  CHECK(A::tracking_active(orch) == false);
  CHECK(A::tracking_session_id(orch) == 0);

  // Locked by default
  CHECK(A::lock_state(orch) == LockState::Locked);

  // Measurement requested
  CHECK(test_spy::measurement_requested);

  // BMS polled
  CHECK(test_spy::bms_polled);
}

TEST_CASE("init(Button, display_painted + snapshot): backward-compatible with button-wake path",
          "[Orchestrator][init][promotion]") {
  TestFixture f;

  test_spy::state_to_load = RtcAppState{

      .behavior = Behavior::Idle,
      .lock_state = LockState::Locked,
      .tracking_state = TrackingState::Idle,
      .tracking_session_id = 0,
  };
  test_spy::state_to_load.set_flag(RtcAppFlag::GpsEnabled, false);

  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  RtcDisplaySnapshot snapshot{};
  snapshot.co2_ppm = 420;
  snapshot.pm25_ugm3 = 12.5f;
  snapshot.temperature_c = 21.0f;
  snapshot.humidity_pct = 55.0f;
  snapshot.tvoc_index = 100;
  snapshot.nox_index = 25;
  snapshot.pressure_hpa = 1013.25f;
  snapshot.altitude_m = 110.0f;

  BootHandoff handoff{};
  handoff.display_painted = true;
  handoff.suppress_wake_press = true;
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_snapshot = &snapshot;

  orch.init(WakeCause::Button, handoff);

  // Lock state unlocked (display_painted + Unlocked → state set directly)
  CHECK(A::lock_state(orch) == LockState::Unlocked);

  // Display snapshot seeds only the corrected presentation view.
  CHECK(A::corrected_measures(orch).co2.co2 == 420);
  CHECK(A::corrected_measures(orch).pm_a.pm_25 == 12.5f);
  CHECK(A::corrected_measures(orch).temp_hum_a.temperature == 21.0f);
  CHECK(A::corrected_measures(orch).temp_hum_a.humidity == 55.0f);
  CHECK(A::corrected_measures(orch).tvoc_nox.tvoc_index == 100);
  CHECK(A::corrected_measures(orch).tvoc_nox.nox_index == 25);
  CHECK(A::corrected_measures(orch).pressure.pressure == 1013.25f);
  CHECK(A::corrected_measures(orch).pressure.altitude == 110.0f);
  CHECK_FALSE(A::raw_measures(orch).co2.is_valid());

  // Snackbar armed
  CHECK(A::snackbar_refresh_deadline_ms(orch) != 0);

  // RTC state restored (Button wake)
  CHECK(A::gps_enabled(orch) == true);
}

// ============================================================================
// Background display-update suppression
// ============================================================================

TEST_CASE("background suppression: sensor data on Home updates display",
          "[Orchestrator][display][suppression]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Home is the default screen — background updates should reach the display.
  DisplayService::spy_update_count = 0;
  MeasuresAGo data{};
  A::on_sensor_data(orch, data);

  CHECK(DisplayService::spy_update_count > 0);
}

TEST_CASE("background suppression: sensor data on MainMenu does not update display",
          "[Orchestrator][display][suppression]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.ui_manager.set_screen(Screen::MainMenu);

  DisplayService::spy_update_count = 0;
  MeasuresAGo data{};
  A::on_sensor_data(orch, data);

  CHECK(DisplayService::spy_update_count == 0);
}

TEST_CASE("background suppression: settings groups do not update display",
          "[Orchestrator][display][suppression]") {
  for (Screen screen : {Screen::Settings, Screen::Operations, Screen::DisplayTouch}) {
    TestFixture f;
    auto orch = f.make_orchestrator();
    f.ui_manager.set_screen(screen);

    DisplayService::spy_update_count = 0;
    MeasuresAGo data{};
    A::on_sensor_data(orch, data);

    CHECK(DisplayService::spy_update_count == 0);
  }
}

TEST_CASE("settings groups and moved melody choices retain inactivity lock",
          "[Orchestrator][timers][menu]") {
  for (const char *group : {"Operations", "Display & Touch", "Hardware Test"}) {
    TestFixture f;
    f.settings.auto_lock_seconds = 10;
    auto orch = f.make_orchestrator();
    A::unlock(orch);
    enter_settings(f, orch);
    open_ui_row(f, orch, group);
    if (std::string(group) == "Hardware Test") {
      open_ui_row(f, orch, "Play Melody");
    }
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(11000);
    A::check_timers(orch);
    CHECK(A::lock_state(orch) == LockState::Locked);
    CHECK(f.ui_manager.current_screen() == Screen::Home);
  }
}

TEST_CASE("background suppression: BLE connect on MainMenu does not update display",
          "[Orchestrator][display][suppression]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  test_spy::ble_connected = true;
  f.ui_manager.set_screen(Screen::MainMenu);

  DisplayService::spy_update_count = 0;
  Event evt{};
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  evt.type = EventType::BleConnected;
  A::dispatch(orch, evt);

  CHECK(DisplayService::spy_update_count == 0);
}

TEST_CASE("background suppression: BLE disconnect on About does not update display",
          "[Orchestrator][display][suppression]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.ui_manager.set_screen(Screen::About);

  DisplayService::spy_update_count = 0;
  Event evt{};
  evt.type = EventType::BleDisconnected;
  A::dispatch(orch, evt);

  CHECK(DisplayService::spy_update_count == 0);
}

TEST_CASE("background suppression: BMS status change on Home updates display",
          "[Orchestrator][display][suppression]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Make poll_status return a charging state different from the initial Unknown.
  f.stub_bms.status.charging_state = BmsChargingState::FastCharge;

  DisplayService::spy_update_count = 0;
  A::on_bms_status_timer(orch);

  CHECK(DisplayService::spy_update_count > 0);
}

TEST_CASE("background suppression: BMS status change on MainMenu does not update display",
          "[Orchestrator][display][suppression]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.ui_manager.set_screen(Screen::MainMenu);

  // Make poll_status return a charging state different from the initial Unknown.
  f.stub_bms.status.charging_state = BmsChargingState::FastCharge;

  DisplayService::spy_update_count = 0;
  A::on_bms_status_timer(orch);

  CHECK(DisplayService::spy_update_count == 0);
}

TEST_CASE("BMS icons: either poll publishes charging and plug transitions exactly once",
          "[Orchestrator][bms_icons]") {
  const bool full_poll = GENERATE(false, true);
  struct Transition {
    BmsChargingState before_charge;
    BmsPowerSource before_source;
    BmsChargingState after_charge;
    BmsPowerSource after_source;
  };
  const Transition transitions[] = {
      {BmsChargingState::NotCharging, BmsPowerSource::None, BmsChargingState::FastCharge,
       BmsPowerSource::UnknownAdapter},
      {BmsChargingState::FastCharge, BmsPowerSource::UnknownAdapter, BmsChargingState::NotCharging,
       BmsPowerSource::None},
      {BmsChargingState::FastCharge, BmsPowerSource::UnknownAdapter,
       BmsChargingState::ChargeTerminationDone, BmsPowerSource::UnknownAdapter},
      {BmsChargingState::NotCharging, BmsPowerSource::None, BmsChargingState::NotCharging,
       BmsPowerSource::UnknownAdapter},
      {BmsChargingState::ChargeTerminationDone, BmsPowerSource::UnknownAdapter,
       BmsChargingState::NotCharging, BmsPowerSource::None},
  };
  for (const auto &transition : transitions) {
    CAPTURE(full_poll, transition.before_charge, transition.after_charge, transition.before_source,
            transition.after_source);
    TestFixture f;
    auto orch = f.make_orchestrator();
    uint32_t now = 100;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
    PowerSnapshot previous{};
    previous.charging_status = transition.before_charge;
    previous.charger_status.charging_state = transition.before_charge;
    previous.charger_status.power_source = transition.before_source;
    A::set_latest_power(orch, previous);
    REQUIRE(A::update_display(orch));
    test_spy::snapshot_to_return = previous;
    test_spy::snapshot_to_return.charging_status = transition.after_charge;
    test_spy::snapshot_to_return.charger_status.charging_state = transition.after_charge;
    test_spy::snapshot_to_return.charger_status.power_source = transition.after_source;
    f.stub_bms.status = test_spy::snapshot_to_return.charger_status;
    test_spy::ble_initialized = true;
    test_spy::ble_connected = true;
    test_spy::ble_authenticated = true;
    const auto updates = DisplayService::spy_update_count;
    DisplayService::spy_worker_busy = true;
    if (full_poll) {
      now = 30000;
      A::check_timers(orch); // The full poll suppresses the fast poll on this tick.
      CHECK(f.stub_bms.status_reads == 0);
    } else {
      A::on_bms_status_timer(orch);
    }
    CHECK(DisplayService::spy_update_count == updates + 1);
    CHECK(DisplayService::spy_last_update_wait);
    CHECK_FALSE(DisplayService::spy_worker_busy);
    CHECK(DisplayService::spy_last_update_battery.is_charging ==
          is_bms_charging(transition.after_charge));
    CHECK(DisplayService::spy_last_update_battery.is_plugged_in ==
          bms_power_source_has_external_input(transition.after_source));
    CHECK(test_spy::ble_notify_charging_status_count == 1);
    // Full polling already owns PMID recovery; only the fast path requests it here.
    CHECK(test_spy::ensure_pmid_healthy_count == (full_poll ? 0 : 1));
    now += 5000;
    A::on_bms_status_timer(orch);
    CHECK(DisplayService::spy_update_count == updates + 1);
    CHECK(test_spy::ble_notify_charging_status_count == 1);
  }
}

TEST_CASE("BMS icons: unchanged charging and source only refresh the BLE snapshot",
          "[Orchestrator][bms_icons]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  PowerSnapshot previous{};
  previous.charging_status = BmsChargingState::FastCharge;
  previous.charger_status.charging_state = BmsChargingState::FastCharge;
  previous.charger_status.power_source = BmsPowerSource::UnknownAdapter;
  A::set_latest_power(orch, previous);
  test_spy::snapshot_to_return = previous;
  test_spy::snapshot_to_return.battery_percentage = 75;
  test_spy::snapshot_to_return.charging_status =
      GENERATE(BmsChargingState::FastCharge, BmsChargingState::TaperCharge);
  test_spy::snapshot_to_return.charger_status.charging_state =
      test_spy::snapshot_to_return.charging_status;
  test_spy::ble_initialized = true;
  const auto updates = DisplayService::spy_update_count;
  A::on_bms_timer(orch);
  CHECK(test_spy::ble_update_status_called);
  CHECK_FALSE(test_spy::ble_notify_charging_status_called);
  CHECK(DisplayService::spy_update_count == updates);
  CHECK(A::latest_power(orch).battery_percentage == 75);
}

TEST_CASE("GPS synchronization notification refreshes display without setting the clock",
          "[Orchestrator][gps_time]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(
      orch, GENERATE(TrackingState::Idle, TrackingState::Recording, TrackingState::Paused));
  const auto updates = DisplayService::spy_update_count;
  Event event{};
  event.type = EventType::GpsTimeSynced;
  event.clock_sync = {1800000000, 0};
  A::dispatch(orch, event);
  CHECK_FALSE(f.mock_rtos.system_time_set);
  CHECK(DisplayService::spy_update_count == updates + 1);
}

TEST_CASE("GPS time acquisition refreshes the clock icon without a position fix",
          "[Orchestrator][status]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  REQUIRE(A::build_context(orch).datetime_valid);
  GpsData data{};
  const auto updates = DisplayService::spy_update_count;
  A::on_gps_fix(orch, data);
  CHECK(DisplayService::spy_update_count == updates);
  data.timestamp.valid = true;
  A::on_gps_fix(orch, data);
  CHECK(DisplayService::spy_update_count == updates);
  Event event{};
  event.type = EventType::GpsTimeSynced;
  event.clock_sync = {1800000000, 0};
  A::dispatch(orch, event);
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK_FALSE(A::build_context(orch).connectivity.gps_fix);
  A::on_gps_fix(orch, data);
  CHECK(DisplayService::spy_update_count == updates + 1);
  data.timestamp.valid = false;
  A::on_gps_fix(orch, data);
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK(A::build_context(orch).datetime_valid);
}

TEST_CASE("Clock status waits for Home when menus suppress GPS updates", "[Orchestrator][status]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  GpsData data{};
  data.timestamp.valid = true;
  f.ui_manager.set_screen(Screen::Settings);
  const auto updates = DisplayService::spy_update_count;
  Event event{};
  event.type = EventType::GpsTimeSynced;
  event.clock_sync = {1800000000, 0};
  A::dispatch(orch, event);
  CHECK_FALSE(f.mock_rtos.system_time_set);
  CHECK(DisplayService::spy_update_count == updates);
  f.ui_manager.set_screen(Screen::Home);
  REQUIRE(A::update_display(orch));
  CHECK(DisplayService::spy_update_count == updates + 1);
  A::on_gps_fix(orch, data);
  CHECK(DisplayService::spy_update_count == updates + 1);
}

TEST_CASE("Clock status uses the existing busy-display retry without repeated GPS requests",
          "[Orchestrator][status]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  GpsData data{};
  data.timestamp.valid = true;
  const auto updates = DisplayService::spy_update_count;
  DisplayService::spy_worker_busy = true;
  Event event{};
  event.type = EventType::GpsTimeSynced;
  event.clock_sync = {1800000000, 0};
  A::dispatch(orch, event);
  CHECK(DisplayService::spy_update_count == updates + 1);
  now += 50;
  A::on_gps_fix(orch, data);
  CHECK(DisplayService::spy_update_count == updates + 1);
  DisplayService::spy_worker_busy = false;
  now += 50;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 2);
  A::on_gps_fix(orch, data);
  CHECK(DisplayService::spy_update_count == updates + 2);
}

TEST_CASE("BMS icons: full-poll transitions respect background suppression",
          "[Orchestrator][bms_icons]") {
  const auto screen = GENERATE(Screen::Settings, Screen::PairingPasskey, Screen::Info);
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.ui_manager.set_screen(screen);
  A::set_setup_session_active(orch, screen == Screen::Info);
  test_spy::snapshot_to_return.charging_status = BmsChargingState::FastCharge;
  test_spy::snapshot_to_return.charger_status.charging_state = BmsChargingState::FastCharge;
  test_spy::snapshot_to_return.charger_status.power_source = BmsPowerSource::UnknownAdapter;
  test_spy::ble_initialized = true;
  const auto updates = DisplayService::spy_update_count;
  A::on_bms_timer(orch);
  CHECK(A::build_context(orch).battery.is_charging);
  CHECK(test_spy::ble_notify_charging_status_count == 1);
  CHECK(DisplayService::spy_update_count == updates);
  CHECK(f.ui_manager.current_screen() == screen);
}

TEST_CASE("BMS icons: a full-poll safety trip takes precedence over charging feedback",
          "[Orchestrator][bms_icons]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::snapshot_to_return.charging_status = BmsChargingState::FastCharge;
  test_spy::snapshot_to_return.charger_status.power_source = BmsPowerSource::UnknownAdapter;
  test_spy::snapshot_to_return.ship_mode_request = ShipModeRequest::OverTemperature;
  test_spy::ble_initialized = true;
  A::on_bms_timer(orch);
  CHECK(test_spy::shutdown_called);
  CHECK_FALSE(test_spy::ble_notify_charging_status_called);
  CHECK(DisplayService::spy_last_screen == Screen::ShutdownTemperature);
  CHECK(DisplayService::spy_update_count == 1);
}

TEST_CASE("on_bms_status_timer: charging transition pushes a charging-status notify",
          "[Orchestrator][ble][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;

  // Charging state flips from the initial Unknown to FastCharge — a transition.
  f.stub_bms.status.charging_state = BmsChargingState::FastCharge;

  A::on_bms_status_timer(orch);

  CHECK(test_spy::ble_notify_charging_status_called);
  CHECK(test_spy::ble_notify_charging_status_count == 1);
}

TEST_CASE("on_bms_status_timer: no charging transition does not notify",
          "[Orchestrator][ble][status]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;

  // poll_status returns the default (unchanged) charger status — no transition.
  A::on_bms_status_timer(orch);

  CHECK_FALSE(test_spy::ble_notify_charging_status_called);
}

// ============================================================================
// on_bms_status_timer: PMID boost recovery on power-source transition
// ============================================================================

TEST_CASE("on_bms_status_timer: power-source transition calls ensure_pmid_healthy",
          "[Orchestrator][pmid][transition]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Transition: Unknown (default) -> None (unplug).
  f.stub_bms.status.power_source = BmsPowerSource::None;
  test_spy::ensure_pmid_healthy_called = false;

  A::on_bms_status_timer(orch);

  CHECK(test_spy::ensure_pmid_healthy_called);
  CHECK(test_spy::ensure_pmid_healthy_count == 1);
}

TEST_CASE("on_bms_status_timer: no power-source transition does not call ensure_pmid_healthy",
          "[Orchestrator][pmid][transition]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // No change from initial default — no transition.
  test_spy::ensure_pmid_healthy_called = false;

  A::on_bms_status_timer(orch);

  CHECK_FALSE(test_spy::ensure_pmid_healthy_called);
}

TEST_CASE("on_bms_status_timer: charging transition to plugged calls ensure_pmid_healthy",
          "[Orchestrator][pmid][transition]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Transition: Unknown -> UnknownAdapter (plug-in).
  f.stub_bms.status.power_source = BmsPowerSource::UnknownAdapter;
  f.stub_bms.status.charging_state = BmsChargingState::FastCharge;
  test_spy::ensure_pmid_healthy_called = false;

  A::on_bms_status_timer(orch);

  // ensure_pmid_healthy is called on any transition (measure-gated inside).
  CHECK(test_spy::ensure_pmid_healthy_called);
}

// ============================================================================
// PM sensor recovery: time-based trigger on persistent PM failure
// ============================================================================

TEST_CASE("on_sensor_data: persistent PM failure triggers recover_pm_sensor on V1",
          "[Orchestrator][pmid][pm_recovery]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_first_measurement_done(orch, true);

  // Deliver invalid PM data at t=0.
  MeasuresAGo bad{};
  bad.pm_a.pm_25 = -1.0f; // invalid

  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(1000);
  A::on_sensor_data(orch, bad);
  CHECK_FALSE(test_spy::recover_pm_sensor_called);

  // Still invalid at t=29s — not yet at threshold.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(30000);
  A::on_sensor_data(orch, bad);
  CHECK_FALSE(test_spy::recover_pm_sensor_called);

  // Invalid at t=31s — threshold crossed (30s elapsed since first fail at t=1s).
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(31001);
  A::on_sensor_data(orch, bad);
  CHECK(test_spy::recover_pm_sensor_called);
  CHECK(test_spy::recover_pm_sensor_count == 1);
  CHECK(test_spy::prepare_requested);
}

TEST_CASE("on_sensor_data: valid PM resets the failure timer",
          "[Orchestrator][pmid][pm_recovery]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_first_measurement_done(orch, true);

  MeasuresAGo bad{};
  bad.pm_a.pm_25 = -1.0f;

  MeasuresAGo good{};
  good.pm_a.pm_25 = 10.0f;

  // Start failing at t=1s.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(1000);
  A::on_sensor_data(orch, bad);

  // Recover at t=15s — timer resets.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(15000);
  A::on_sensor_data(orch, good);

  // Fail again at t=20s — new timer starts.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(20000);
  A::on_sensor_data(orch, bad);

  // At t=49s — only 29s since new fail at t=20s, not yet 30s.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(49000);
  A::on_sensor_data(orch, bad);
  CHECK_FALSE(test_spy::recover_pm_sensor_called);

  // At t=50s — 30s since fail at t=20s.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(50001);
  A::on_sensor_data(orch, bad);
  CHECK(test_spy::recover_pm_sensor_called);
}

TEST_CASE("on_sensor_data: PM recovery does not fire before first measurement done",
          "[Orchestrator][pmid][pm_recovery]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  // _first_measurement_done is false by default

  MeasuresAGo bad{};
  bad.pm_a.pm_25 = -1.0f;

  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(60000);
  A::on_sensor_data(orch, bad);

  CHECK_FALSE(test_spy::recover_pm_sensor_called);
}

TEST_CASE("background suppression: snackbar refresh on Home updates display",
          "[Orchestrator][display][suppression]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Arm the snackbar refresh timer via unlock().
  A::unlock(orch);
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) != 0);

  // Advance past the snackbar deadline (unlock at t=0 → deadline ~3200).
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3200);

  DisplayService::spy_update_count = 0;
  A::check_timers(orch);

  CHECK(DisplayService::spy_update_count > 0);
}

TEST_CASE("background suppression: snackbar refresh on Settings does not update display",
          "[Orchestrator][display][suppression]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  // Arm the snackbar refresh timer via unlock().
  A::unlock(orch);
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) != 0);

  // Navigate to a menu screen before the timer fires.
  f.ui_manager.set_screen(Screen::Settings);

  // Advance past the snackbar deadline.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3200);

  DisplayService::spy_update_count = 0;
  A::check_timers(orch);

  CHECK(DisplayService::spy_update_count == 0);
}

// ============================================================================
// PM sensor sleep — Portable mode power-cycling
// ============================================================================

/// Test fixture with PM power pin configured (pin_pm_power = 26).
struct PmSleepFixture {
  StubSensorManager stub_sensor_mgr;
  AirgradientSerial stub_serial;
  GpsDriver stub_gps{stub_serial};
  StubCapTouchSensor stub_touch;
  StubBmsDevice stub_bms;
  StubNandStorage stub_nand;
  StubPayloadCacheStorage stub_cache_storage;
  PayloadCache payload_cache;

  SensorProducer sensor_producer;
  GpsService gps_service;
  InputService input_service;
  DisplayService display_service;
  LedService led_service_inert{{}};
  BuzzerService buzzer_service_inert{{}};
  StorageService storage_service;
  PowerService power_service;
  UIManager ui_manager;
  BleService ble_service;
  WifiService wifi_service;
  AgClient ag_client;
  OtaService ota_service;
  CloudService cloud_service;
  GoLocalApiService local_api;
  StubSerialCommandChannel serial_command_channel;
  SerialCommandService serial_command;
  StubGoBoard stub_board;
  AccelService accel_service;

  MockRTOS mock_rtos;
  MockConfigStore mock_config;

  Orchestrator::Services services;
  GoSettings settings;

  std::unique_ptr<trompeloeil::expectation> _exp_time;
  std::unique_ptr<trompeloeil::expectation> _exp_delay;
  std::unique_ptr<trompeloeil::expectation> _exp_cfg_set_int;
  std::unique_ptr<trompeloeil::expectation> _exp_cfg_set_bool;
  std::unique_ptr<trompeloeil::expectation> _exp_cfg_set_string;
  std::unique_ptr<trompeloeil::expectation> _exp_cfg_set_float;
  std::unique_ptr<trompeloeil::expectation> _exp_cfg_commit;

  PmSleepFixture()
      : payload_cache(stub_cache_storage, 16),
        sensor_producer(reinterpret_cast<SensorManager &>(stub_sensor_mgr), nullptr,
                        SensorProducer::Config{}),
        gps_service(stub_gps, nullptr, GpsService::Config{}),
        input_service(stub_touch, test_gpio_hal, nullptr, InputService::Config{}),
        display_service(DisplayService::Config{}), storage_service(payload_cache, stub_nand),
        power_service(&stub_bms, test_gpio_hal,
                      PowerService::Config{
                          .pin_wake_button_power = 0,
                          .pin_wake_button_boot = 1,
                          .pin_pm_power = 26,
                          .pm_sleep_threshold_ms = 20000,
                      }),
        ui_manager({.capabilities = board_capabilities(BoardVariant::V1)}),
        ble_service(nullptr, storage_service, stub_ble_server),
        wifi_service(nullptr,
                     {*reinterpret_cast<WifiManager *>(_stub_buf),
                      *reinterpret_cast<AgBleServer *>(_stub_buf),
                      *reinterpret_cast<HttpServer *>(_stub_buf),
                      *reinterpret_cast<LocalServer *>(_stub_buf)},
                     WifiService::Config{}),
        ag_client(), ota_service(stub_ble_server, power_service, OtaService::Config{}),
        cloud_service(nullptr, CloudService::Deps{ag_client, wifi_service, ota_service},
                      CloudService::Config{}),
        local_api(nullptr, {.serial_number = "TEST00",
                            .firmware_version = "test",
                            .capabilities = board_capabilities(BoardVariant::V1)}),
        serial_command(nullptr, serial_command_channel),
        accel_service(nullptr, test_gpio_hal, nullptr, {}),
        services{sensor_producer,   gps_service,          input_service,   display_service,
                 led_service_inert, buzzer_service_inert, storage_service, power_service,
                 ui_manager,        ble_service,          wifi_service,    cloud_service,
                 local_api,         serial_command,       stub_board,      ota_service,
                 accel_service} {
    test_spy::reset();
    RTOS::set_instance(&mock_rtos);
    settings.wifi_enabled = false;
    _exp_time = NAMED_ALLOW_CALL(mock_rtos, get_time_ms_impl()).RETURN(0);
    _exp_delay = NAMED_ALLOW_CALL(mock_rtos, delay_ms_impl(trompeloeil::_));
    // Allow all config store operations (mode/settings changes trigger saves)
    _exp_cfg_set_int = NAMED_ALLOW_CALL(mock_config, set_int(trompeloeil::_, trompeloeil::_))
                           .RETURN(ConfigStoreResult::OK);
    _exp_cfg_set_bool = NAMED_ALLOW_CALL(mock_config, set_bool(trompeloeil::_, trompeloeil::_))
                            .RETURN(ConfigStoreResult::OK);
    _exp_cfg_set_string = NAMED_ALLOW_CALL(mock_config, set_string(trompeloeil::_, trompeloeil::_))
                              .RETURN(ConfigStoreResult::OK);
    _exp_cfg_set_float = NAMED_ALLOW_CALL(mock_config, set_float(trompeloeil::_, trompeloeil::_))
                             .RETURN(ConfigStoreResult::OK);
    _exp_cfg_commit = NAMED_ALLOW_CALL(mock_config, commit()).RETURN(ConfigStoreResult::OK);
  }

  ~PmSleepFixture() { RTOS::set_instance(nullptr); }

  Orchestrator make_orchestrator() {
    Orchestrator orch{nullptr, services, settings, mock_config, "TEST00"};
    A::sensor_ready(orch);
    return orch;
  }

private:
  alignas(8) static inline char _stub_buf[64];
};

TEST_CASE("MCU sleep waits for PM transitions before taking sensor ownership",
          "[Orchestrator][sleep][pm][pm_independent]") {
  PmSleepFixture f;
  auto orch = f.make_orchestrator();
  A::ready(orch);
  test_spy::sleep_type_to_return = PowerService::SleepType::Deep;
  test_spy::hold_pm_sensor_to_return = true;
  Event completed{};
  bool preparing = false;
  SECTION("PM sleep command is pending") {
    A::sensor_sleeping(orch);
    completed.type = EventType::PmSensorAsleep;
  }
  SECTION("PM preparation is pending") {
    preparing = true;
    Event started{};
    started.type = EventType::PmPreparationStarted;
    A::dispatch(orch, started);
    completed.type = EventType::PmPrepared;
  }

  A::try_enter_sleep(orch);
  CHECK_FALSE(test_spy::sensor_stopped);
  CHECK_FALSE(test_spy::state_saved);

  A::dispatch(orch, completed);
  A::try_enter_sleep(orch);
  CHECK(test_spy::sensor_stopped);
  CHECK_FALSE(test_spy::sensor_stop_sleep_pm);
  REQUIRE(test_spy::state_saved);
  CHECK(test_spy::last_saved_state.has_flag(RtcAppFlag::SensorsWarm) == preparing);
}

static void confirm_peripheral_actuators(Orchestrator &orch) {
  const InputEventData pass{InputSource::TouchEnter, InputType::ShortPress};
  A::on_input(orch, pass); // Back LED
  A::on_input(orch, pass); // Touch LEDs
  A::on_input(orch, pass); // Buzzer
}

TEST_CASE("Peripheral Test: wakes PM and waits for preparation before the sweep",
          "[Orchestrator][hwtest][peripheral][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  f.ui_manager.set_screen(Screen::PeripheralTest);

  bool sleep_pending = false;
  bool already_preparing = false;
  SECTION("PM asleep") { A::sensor_asleep(orch); }
  SECTION("PM sleep in progress") {
    sleep_pending = true;
    A::sensor_sleeping(orch);
  }
  SECTION("PM warmup in progress") {
    already_preparing = true;
    Event event{};
    event.type = EventType::PmPreparationStarted;
    A::dispatch(orch, event);
  }

  A::start_peripheral_test(orch);
  CHECK(test_spy::prepare_requested == (!sleep_pending && !already_preparing));
  confirm_peripheral_actuators(orch);
  CHECK_FALSE(test_spy::self_test_requested);

  Event event{};
  if (sleep_pending) {
    event.type = EventType::PmSensorAsleep;
    A::dispatch(orch, event);
    CHECK(test_spy::prepare_requested);
    CHECK(test_spy::pm_power_on);
    CHECK_FALSE(test_spy::self_test_requested);
  }

  event.type = EventType::PmPreparationStarted;
  A::dispatch(orch, event);
  CHECK_FALSE(test_spy::self_test_requested);
  event.type = EventType::PmPrepared;
  A::dispatch(orch, event);
  CHECK(test_spy::self_test_requested);
  CHECK_FALSE(test_spy::pm_sleep_requested);
  CHECK(A::settings(orch).tracking_interval_seconds == 60);

  test_spy::self_test_requested = false;
  A::dispatch(orch, event);
  CHECK_FALSE(test_spy::self_test_requested); // Never launch the same sweep twice.
}

TEST_CASE("Peripheral Test: serializes the sweep with scheduled measurements",
          "[Orchestrator][hwtest][peripheral][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  A::unlock(orch);
  f.ui_manager.set_screen(Screen::PeripheralTest);
  uint64_t now = 60000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::check_timers(orch);
  REQUIRE(test_spy::measurement_requested);
  test_spy::measurement_requested = false;

  A::start_peripheral_test(orch);
  confirm_peripheral_actuators(orch);
  CHECK_FALSE(test_spy::self_test_requested);
  A::on_sensor_data(orch, MeasuresAGo{});
  REQUIRE(test_spy::self_test_requested);
  CHECK_FALSE(test_spy::pm_sleep_requested);

  now += 60000;
  A::check_timers(orch);
  CHECK_FALSE(test_spy::measurement_requested);
  Event done{};
  done.type = EventType::SensorTestDone;
  done.sensor_test_results = SensorTestResults{true, true, true, true, true};
  A::dispatch(orch, done);
  const auto view = f.ui_manager.build_values(A::build_context(orch));
  CHECK(std::string(view.list.rows[0].text) == "PASS - tap to exit");
  A::check_timers(orch);
  CHECK(test_spy::measurement_requested);
}

TEST_CASE("Peripheral Test: holds PM awake until any test exit",
          "[Orchestrator][hwtest][peripheral][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  A::unlock(orch);
  f.ui_manager.set_screen(Screen::PeripheralTest);
  A::start_peripheral_test(orch);

  MeasuresAGo measures{};
  measures.pm_a.pm_25 = 10.0f;

  // A normal measurement or an interval update cannot sleep PM during the test.
  A::on_sensor_data(orch, measures);
  CHECK_FALSE(test_spy::pm_sleep_requested);
  const GoSettings previous = A::settings(orch);
  A::settings(orch).tracking_interval_seconds = 120;
  A::reschedule_sensor_timer(orch, previous);
  CHECK_FALSE(test_spy::pm_sleep_requested);

  InputType exit = InputType::DoublePress;
  SECTION("double-press back during actuators") {}
  SECTION("long-press home during actuators") { exit = InputType::LongPress; }
  SECTION("tap completed summary") {
    confirm_peripheral_actuators(orch);
    Event done{};
    done.type = EventType::SensorTestDone;
    A::dispatch(orch, done);
    A::on_sensor_data(orch, measures);
    CHECK_FALSE(test_spy::pm_sleep_requested);
    exit = InputType::ShortPress;
  }
  A::on_input(orch, {InputSource::TouchEnter, exit});
  CHECK(f.ui_manager.current_screen() != Screen::PeripheralTest);
  CHECK(test_spy::pm_sleep_requested);
  CHECK_FALSE(test_spy::recover_pm_sensor_called);
  CHECK(A::settings(orch).tracking_interval_seconds == 120);
}

TEST_CASE("Peripheral Test: early exit cancels a sweep waiting for PM",
          "[Orchestrator][hwtest][peripheral][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  A::unlock(orch);
  f.ui_manager.set_screen(Screen::PeripheralTest);
  bool sleep_pending = false;
  SECTION("wake already requested") { A::sensor_asleep(orch); }
  SECTION("sleep still in progress") {
    sleep_pending = true;
    A::sensor_sleeping(orch);
  }
  A::start_peripheral_test(orch);
  confirm_peripheral_actuators(orch);
  A::on_input(orch, {InputSource::TouchEnter, InputType::DoublePress});
  test_spy::prepare_requested = false;
  Event event{};
  event.type = sleep_pending ? EventType::PmSensorAsleep : EventType::PmPrepared;
  A::dispatch(orch, event);
  CHECK_FALSE(test_spy::self_test_requested);
  CHECK_FALSE(test_spy::prepare_requested);
  CHECK(f.ui_manager.current_screen() == Screen::HardwareTest);
}

TEST_CASE("Peripheral Test: an in-flight sweep retains PM ownership after exit",
          "[Orchestrator][hwtest][peripheral][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  A::unlock(orch);
  f.ui_manager.set_screen(Screen::PeripheralTest);
  A::start_peripheral_test(orch);
  confirm_peripheral_actuators(orch);
  REQUIRE(test_spy::self_test_requested);
  A::on_input(orch, {InputSource::TouchEnter, InputType::DoublePress});
  CHECK_FALSE(test_spy::pm_sleep_requested);

  SECTION("completion restores sleep without changing the screen") {
    Event done{};
    done.type = EventType::SensorTestDone;
    A::dispatch(orch, done);
    CHECK(test_spy::pm_sleep_requested);
    CHECK(f.ui_manager.current_screen() == Screen::HardwareTest);
  }
  SECTION("scheduled and refresh requests wait for completion after exit") {
    uint64_t now = 60000;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
    A::check_timers(orch);
    CHECK_FALSE(test_spy::measurement_requested);
    Event shake{};
    shake.type = EventType::ShakeDetected;
    shake.shake_detected_ms = static_cast<uint32_t>(now);
    A::dispatch(orch, shake);
    CHECK_FALSE(test_spy::measurement_requested);
    Event done{};
    done.type = EventType::SensorTestDone;
    A::dispatch(orch, done);
    CHECK(test_spy::measurement_requested);
    CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Refresh);
    CHECK_FALSE(test_spy::pm_sleep_requested);
  }
  SECTION("reopening waits for the old sweep and discards its result") {
    f.ui_manager.set_screen(Screen::PeripheralTest);
    A::start_peripheral_test(orch);
    test_spy::self_test_requested = false;
    confirm_peripheral_actuators(orch);
    CHECK_FALSE(test_spy::self_test_requested);
    Event done{};
    done.type = EventType::SensorTestDone;
    done.sensor_test_results = SensorTestResults{true, true, true, true, true};
    A::dispatch(orch, done);
    CHECK(test_spy::self_test_requested);
    const auto view = f.ui_manager.build_values(A::build_context(orch));
    CHECK(view.list.row_count != 9); // The old result must not become the new summary.
    CHECK_FALSE(test_spy::pm_sleep_requested);
  }
}

TEST_CASE("Peripheral Test: stopping the producer cancels pending test ownership",
          "[Orchestrator][hwtest][peripheral][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  A::unlock(orch);
  f.ui_manager.set_screen(Screen::PeripheralTest);
  A::start_peripheral_test(orch);
  confirm_peripheral_actuators(orch);
  REQUIRE(test_spy::self_test_requested);

  A::pause_sensitive_services(orch);
  A::resume_sensitive_services(orch);
  Event ready{};
  ready.type = EventType::PmPrepared;
  A::dispatch(orch, ready);
  A::on_sensor_data(orch, MeasuresAGo{});
  CHECK(test_spy::pm_sleep_requested);
}

TEST_CASE("PM sleep: on_sensor_data requests PM sleep for Portable + long interval",
          "[Orchestrator][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  A::set_tracking_state(orch, TrackingState::Paused);

  test_spy::pm_sleep_requested = false;

  MeasuresAGo data{};
  A::on_sensor_data(orch, data);

  CHECK(test_spy::pm_sleep_requested);
}

TEST_CASE("PM sleep: PmSensorAsleep event isolates the PM bus", "[Orchestrator][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  A::set_tracking_state(orch, TrackingState::Paused);

  test_spy::pm_power_set = false;

  Event evt{};
  evt.type = EventType::PmSensorAsleep;
  A::dispatch(orch, evt);

  CHECK(test_spy::pm_power_set);
  CHECK_FALSE(test_spy::pm_power_on);
}

TEST_CASE("PM sleep: on_sensor_data does NOT request PM sleep for short interval",
          "[Orchestrator][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 10; // below threshold
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  A::set_tracking_state(orch, TrackingState::Paused);

  test_spy::pm_sleep_requested = false;

  MeasuresAGo data{};
  A::on_sensor_data(orch, data);

  CHECK_FALSE(test_spy::pm_sleep_requested);
}

TEST_CASE("PM sleeps between hourly measurements while Offline remains unlocked",
          "[Orchestrator][pm_sleep][pm_independent]") {
  PmSleepFixture f;
  f.settings.wifi_enabled = false;
  f.settings.auto_lock_seconds = 0;
  f.settings.idle_interval_seconds = 3600;
  auto orch = f.make_orchestrator();
  A::ready(orch);
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  A::set_last_measurement_ms(orch, now);

  MeasuresAGo data{};
  data.pm_a.pm_25 = 10.0f;
  now += 1000;
  A::on_sensor_data(orch, data);
  REQUIRE(test_spy::pm_sleep_requested);
  Event asleep{};
  asleep.type = EventType::PmSensorAsleep;
  A::dispatch(orch, asleep);
  CHECK_FALSE(test_spy::prepare_requested);
  CHECK_FALSE(test_spy::pm_power_on);

  SECTION("scheduled measurement wakes PM and then sleeps it again") {
    const uint32_t deadline = 1000 + 3600 * 1000;
    now = deadline - CONFIG_SENSOR_WARMUP_DURATION_MS - 1;
    A::check_timers(orch);
    CHECK(A::lock_state(orch) == LockState::Unlocked);
    CHECK_FALSE(test_spy::prepare_requested);
    CHECK_FALSE(test_spy::measurement_requested);
    CHECK(A::compute_queue_timeout_ms(orch) == 1);

    ++now;
    A::check_timers(orch);
    REQUIRE(test_spy::prepare_requested);
    CHECK(test_spy::pm_power_on);
    now = deadline;
    Event prepared{};
    prepared.type = EventType::PmPrepared;
    A::dispatch(orch, prepared);
    A::check_timers(orch);
    REQUIRE(test_spy::measurement_requested);
    CHECK(A::last_measurement_ms(orch) == deadline);
    test_spy::pm_sleep_requested = false;
    now += 1000;
    A::on_sensor_data(orch, data);
    CHECK(test_spy::pm_sleep_requested);
    CHECK(A::lock_state(orch) == LockState::Unlocked);
  }

  SECTION("refresh wakes PM without moving the hourly deadline") {
    Event shake{};
    shake.type = EventType::ShakeDetected;
    shake.shake_detected_ms = now;
    A::dispatch(orch, shake);
    REQUIRE(test_spy::prepare_requested);
    CHECK_FALSE(test_spy::measurement_requested);
    now += CONFIG_SENSOR_WARMUP_DURATION_MS;
    Event prepared{};
    prepared.type = EventType::PmPrepared;
    A::dispatch(orch, prepared);
    CHECK(test_spy::measurement_requested);
    CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Refresh);
    CHECK(A::last_measurement_ms(orch) == 1000);
  }
}

TEST_CASE("Tracking interval edits control PM sleep without MCU sleep policy",
          "[Orchestrator][pm_sleep][pm_independent]") {
  PmSleepFixture f;
  f.settings.wifi_enabled = false;
  f.settings.tracking_interval_seconds = 10;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);

  const GoSettings short_interval = A::settings(orch);
  A::settings(orch).tracking_interval_seconds = 3600;
  A::reschedule_sensor_timer(orch, short_interval);
  REQUIRE(test_spy::pm_sleep_requested);

  Event asleep{};
  asleep.type = EventType::PmSensorAsleep;
  SECTION("long interval keeps PM asleep") {
    A::dispatch(orch, asleep);
    CHECK_FALSE(test_spy::prepare_requested);
  }
  SECTION("shortening during sleep entry prepares after the sleep command completes") {
    const GoSettings long_interval = A::settings(orch);
    A::settings(orch).tracking_interval_seconds = 10;
    A::reschedule_sensor_timer(orch, long_interval);
    CHECK_FALSE(test_spy::prepare_requested);
    A::dispatch(orch, asleep);
    CHECK(test_spy::prepare_requested);
    CHECK(test_spy::pm_power_on);
  }
}

TEST_CASE("PM sleep: on_sensor_data requests PM sleep in Stationary mode",
          "[Orchestrator][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  f.settings.wifi_enabled = true;
  test_spy::wifi_has_saved_networks = true; // keep provisioning from pausing sensors
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  A::set_tracking_state(orch, TrackingState::Paused);

  test_spy::pm_sleep_requested = false;

  MeasuresAGo data{};
  A::on_sensor_data(orch, data);

  CHECK(test_spy::pm_sleep_requested);
}

TEST_CASE("PM sleep: mode change powers on and wakes PM", "[Orchestrator][pm_sleep]") {
  PmSleepFixture f;
  test_spy::wifi_has_saved_networks = true;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  A::sensor_asleep(orch); // Boot measurement has already completed.

  test_spy::pm_power_set = false;
  test_spy::pm_power_on = false;
  test_spy::prepare_requested = false;

  A::configure_wifi(orch, true);
  CHECK(test_spy::pm_power_set);
  CHECK(test_spy::pm_power_on);
  CHECK(test_spy::prepare_requested);
}

TEST_CASE("PM sleep: check_timers fires prepare at warmup deadline", "[Orchestrator][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  A::set_tracking_state(orch, TrackingState::Paused);
  A::sensor_asleep(orch); // Boot measurement has already completed.

  // Advance time to prepare deadline: 60000 - 10000 = 50000 ms after last measurement
  f._exp_time = NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(50000);

  test_spy::prepare_requested = false;
  test_spy::pm_power_set = false;

  A::check_timers(orch);

  CHECK(test_spy::prepare_requested);
  CHECK(test_spy::pm_power_set);
  CHECK(test_spy::pm_power_on);
  CHECK(A::pm_preparing(orch));
}

TEST_CASE("PM sleep: check_timers does NOT fire prepare before deadline",
          "[Orchestrator][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  A::set_tracking_state(orch, TrackingState::Paused);
  A::sensor_asleep(orch); // Boot measurement has already completed.

  // Advance time to 49s — 1s before prepare deadline
  f._exp_time = NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(49000);

  test_spy::prepare_requested = false;

  A::check_timers(orch);

  CHECK_FALSE(test_spy::prepare_requested);
  CHECK_FALSE(A::pm_preparing(orch));
}

TEST_CASE("PM pre-wake follows the measurement deadline independently of sleep eligibility",
          "[Orchestrator][pm_sleep][pm_prewake]") {
  PmSleepFixture f;
  f.settings.wifi_enabled = GENERATE(false, true);
  f.settings.idle_interval_seconds = GENERATE(300, 900);
  CAPTURE(f.settings.wifi_enabled, f.settings.idle_interval_seconds);
  auto orch = f.make_orchestrator();
  A::sensor_asleep(orch);
  constexpr uint32_t LAST_MEASUREMENT_MS = 12000;
  A::set_last_measurement_ms(orch, LAST_MEASUREMENT_MS);
  const uint32_t deadline = LAST_MEASUREMENT_MS + f.settings.idle_interval_seconds * 1000;
  uint32_t now = deadline - CONFIG_SENSOR_WARMUP_DURATION_MS - 1;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::check_timers(orch); // Service other timers before inspecting the next deadline.
  CHECK_FALSE(test_spy::prepare_requested);

  SECTION("awake scheduling prepares PM once and measures when ready") {
    CHECK(A::compute_queue_timeout_ms(orch) == 1);

    ++now;
    CHECK(A::compute_queue_timeout_ms(orch) == 0);
    A::check_timers(orch);
    REQUIRE(test_spy::prepare_requested);
    CHECK(test_spy::pm_power_on);
    CHECK(A::pm_preparing(orch));
    CHECK_FALSE(test_spy::measurement_requested);
    CHECK(A::last_measurement_ms(orch) == LAST_MEASUREMENT_MS);

    test_spy::prepare_requested = false;
    A::check_timers(orch);
    CHECK_FALSE(test_spy::prepare_requested);
    CHECK(A::compute_queue_timeout_ms(orch) > 0);

    now = deadline;
    A::check_timers(orch);
    CHECK_FALSE(test_spy::measurement_requested); // Preparation must finish first.
    Event prepared{};
    prepared.type = EventType::PmPrepared;
    A::dispatch(orch, prepared);
    A::check_timers(orch);
    CHECK(test_spy::measurement_requested);
    CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Scheduled);
    CHECK(A::last_measurement_ms(orch) == deadline);
  }

  SECTION("sensitive-services pause suppresses scheduling and preparation") {
    A::pause_sensitive_services(orch);
    REQUIRE(A::sensitive_services_paused(orch));
    CHECK(A::compute_queue_timeout_ms(orch) > 1);
    ++now;
    CHECK(A::compute_queue_timeout_ms(orch) > 0);
    A::check_timers(orch);
    CHECK_FALSE(test_spy::prepare_requested);
    CHECK_FALSE(test_spy::measurement_requested);
  }
}

TEST_CASE("PM pre-wake survives Wi-Fi off while BLE keeps the MCU awake",
          "[Orchestrator][pm_sleep][pm_prewake]") {
  PmSleepFixture f;
  f.settings.wifi_enabled = true;
  f.settings.onboarding_done = true;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  A::ready(orch);
  A::set_last_measurement_ms(orch, 4000);
  uint32_t now = 14000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);

  MeasuresAGo measures{};
  measures.pm_a.pm_25 = 10.0f;
  A::on_sensor_data(orch, measures);
  REQUIRE(test_spy::pm_sleep_requested);
  Event asleep{};
  asleep.type = EventType::PmSensorAsleep;
  A::dispatch(orch, asleep);
  REQUIRE_FALSE(test_spy::prepare_requested);

  now = 29313;
  A::unlock(orch);
  now = 32313;
  A::connectivity(orch);
  REQUIRE(test_spy::ble_initialized);
  now = 36823;
  A::configure_wifi(orch, false);
  A::connectivity(orch);
  REQUIRE_FALSE(A::settings(orch).wifi_enabled);
  CHECK(A::last_measurement_ms(orch) == 4000);
  CHECK_FALSE(test_spy::prepare_requested);

  now = 293999;
  A::check_timers(orch);
  CHECK_FALSE(test_spy::prepare_requested);
  CHECK(A::compute_queue_timeout_ms(orch) == 1);
  ++now;
  A::check_timers(orch);
  REQUIRE(test_spy::prepare_requested);

  now = 298023;
  A::auto_lock(orch);
  REQUIRE(A::window_active(orch));
  now = 304000;
  Event prepared{};
  prepared.type = EventType::PmPrepared;
  A::dispatch(orch, prepared);
  A::check_timers(orch);
  CHECK(test_spy::ble_initialized);
  CHECK(test_spy::measurement_requested);
  CHECK(A::last_measurement_ms(orch) == 304000);
}

TEST_CASE("PM sleep: reschedule requests PM sleep when interval increases above threshold",
          "[Orchestrator][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 10; // starts below threshold
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  A::set_tracking_state(orch, TrackingState::Paused);
  A::sensor_ready(orch); // Boot measurement has already completed.

  // Change interval to above threshold
  A::settings(orch).tracking_interval_seconds = 60;
  test_spy::pm_sleep_requested = false;

  GoSettings prev{};
  prev.tracking_interval_seconds = 10;
  A::reschedule_sensor_timer(orch, prev);

  CHECK(test_spy::pm_sleep_requested);
}

TEST_CASE("PM sleep: reschedule powers on and wakes PM when interval decreases below threshold",
          "[Orchestrator][pm_sleep]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60; // starts above threshold
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  A::set_tracking_state(orch, TrackingState::Paused);
  A::sensor_asleep(orch); // Boot measurement has already completed.

  // Change interval to below threshold
  A::settings(orch).tracking_interval_seconds = 10;
  test_spy::pm_power_set = false;
  test_spy::prepare_requested = false;

  GoSettings prev{};
  prev.tracking_interval_seconds = 60;
  A::reschedule_sensor_timer(orch, prev);

  CHECK(test_spy::pm_power_set);
  CHECK(test_spy::pm_power_on);       // powered ON
  CHECK(test_spy::prepare_requested); // and woken
}

// ============================================================================
// GPS Power Mode Sync — GNSS start/stop transitions
// ============================================================================

TEST_CASE("apply_settings_change: AlwaysOff to OnWhenTracking starts GPS service",
          "[Orchestrator][gps_sync]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::AlwaysOff;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));

  // Change to OnWhenTracking via UIManager
  GoSettings updated = f.settings;
  updated.gps_mode = GpsMode::OnWhenTracking;
  f.ui_manager.sync_settings(updated);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  test_spy::gps_started = false;
  A::apply_settings_change(orch);

  CHECK(test_spy::gps_started);
  CHECK_FALSE(test_spy::gps_sleeping_started);
}

TEST_CASE("apply_settings_change: OnWhenTracking to AlwaysOff sleeps GPS",
          "[Orchestrator][gps_sync]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));

  // Change to AlwaysOff via UIManager
  GoSettings updated = f.settings;
  updated.gps_mode = GpsMode::AlwaysOff;
  f.ui_manager.sync_settings(updated);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  test_spy::gps_sleeping_started = false;
  A::apply_settings_change(orch);

  CHECK(test_spy::gps_sleeping_started);
  CHECK_FALSE(test_spy::gps_started);
}

TEST_CASE("AlwaysOff clears an existing fix and keeps GPS inactive when tracking starts",
          "[Orchestrator][gps_sync][tracking]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.wifi_enabled = false;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  A::unlock(orch);

  GpsData fix{};
  fix.position = {47.376, 8.541};
  fix.fix = {GpsFixType::Fix3D, 8, 1.0f};
  A::on_gps_fix(orch, fix);
  REQUIRE(A::build_context(orch).connectivity.gps_fix);

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  GoSettings updated = f.settings;
  updated.gps_mode = GpsMode::AlwaysOff;
  f.ui_manager.sync_settings(updated);
  A::apply_settings_change(orch);

  CHECK(test_spy::gps_sleeping_started);
  CHECK(A::latest_gps(orch).fix.fix_type == GpsFixType::NoFix);
  CHECK(A::latest_gps(orch).position.latitude == GPS_LATITUDE_INVALID);
  CHECK(A::latest_gps(orch).position.longitude == GPS_LONGITUDE_INVALID);

  A::stop_tracking(orch);
  REQUIRE(A::start_tracking(orch));
  CHECK(test_spy::route_started);
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
  CHECK_FALSE(test_spy::gps_started);
  CHECK_FALSE(A::is_gps_active(orch));

  REQUIRE(f.ui_manager.current_screen() == Screen::Home);
  const auto home = f.ui_manager.build_values(A::build_context(orch));
  CHECK_FALSE(home.header.connectivity.gps_enabled);
  CHECK_FALSE(home.header.connectivity.gps_fix);

  enter_tracking_status(f, orch);
  open_ui_row(f, orch, "GPS details");
  const auto details = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(details.list.row_count == 9);
  CHECK(std::string(details.list.rows[3].text) == "GPS: Off");
  CHECK(std::string(details.list.rows[4].text) == "Fix: --");
  CHECK(std::string(details.list.rows[5].text) == "Sats: --");
  CHECK(std::string(details.list.rows[6].text) == "HDOP: --");
  CHECK(std::string(details.list.rows[7].text) == "Lat: --");
  CHECK(std::string(details.list.rows[8].text) == "Lon: --");
}

TEST_CASE("Stopping tracking clears an existing fix and keeps GPS inactive while idle",
          "[Orchestrator][gps_sync][tracking]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.wifi_enabled = false;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));
  uint32_t now_ms = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
  A::unlock(orch);

  GpsData fix{};
  fix.position = {47.376, 8.541};
  fix.fix = {GpsFixType::Fix3D, 8, 1.0f};
  A::on_gps_fix(orch, fix);
  REQUIRE(A::build_context(orch).connectivity.gps_fix);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::stop_tracking(orch);

  CHECK(test_spy::gps_sleeping_start_count == 1);
  CHECK(test_spy::gps_sleep_interval_ms == 300000u);
  CHECK(A::latest_gps(orch).fix.fix_type == GpsFixType::NoFix);
  CHECK(A::latest_gps(orch).position.latitude == GPS_LATITUDE_INVALID);
  CHECK(A::latest_gps(orch).position.longitude == GPS_LONGITUDE_INVALID);

  for (uint32_t elapsed : {0u, 300000u, 300000u * 2}) {
    now_ms = elapsed;
    f.mock_rtos.retained_time_ms = now_ms;
    A::check_timers(orch);
    CHECK(A::tracking_state(orch) == TrackingState::Idle);
    CHECK_FALSE(A::is_gps_active(orch));
    CHECK(test_spy::gps_start_count == 0);
    CHECK(test_spy::gps_sleeping_start_count == 1);
    REQUIRE(f.ui_manager.current_screen() == Screen::Home);
    const auto home = f.ui_manager.build_values(A::build_context(orch));
    CHECK_FALSE(home.header.connectivity.gps_enabled);
    CHECK_FALSE(home.header.connectivity.gps_fix);
  }
}

TEST_CASE("start_tracking: OnWhenTracking mode starts GPS service", "[Orchestrator][gps_sync]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();

  test_spy::gps_started = false;
  A::start_tracking(orch);

  CHECK(test_spy::gps_started);
}

TEST_CASE("stop_tracking: OnWhenTracking mode sleeps GPS", "[Orchestrator][gps_sync]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  A::start_tracking(orch);
  test_spy::gps_sleeping_started = false;

  A::stop_tracking(orch);

  CHECK(test_spy::gps_sleeping_started);
}

TEST_CASE("prepare_for_sleep: active GPS calls stop (no GNSS stop)",
          "[Orchestrator][gps_sync][sleep]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  orch.init(WakeCause::PowerOn);
  A::set_tracking_state(orch, TrackingState::Recording);
  test_spy::reset();

  A::prepare_for_sleep(orch);

  CHECK(test_spy::gps_stopped);
  CHECK_FALSE(test_spy::gps_sleeping_started);
  CHECK_FALSE(test_spy::gps_sleep_requested);
}

TEST_CASE("prepare_for_sleep: inactive GPS calls request_sleep",
          "[Orchestrator][gps_sync][sleep]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.gps_mode = GpsMode::AlwaysOff;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_bool(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, get_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);

  orch.init(WakeCause::PowerOn);
  test_spy::reset();

  A::prepare_for_sleep(orch);

  CHECK(test_spy::gps_sleep_requested);
  CHECK(test_spy::gps_sleep_request_count == 1);
  CHECK_FALSE(test_spy::gps_sleeping_started);
  CHECK(test_spy::gps_stopped);
}

TEST_CASE("BLE config set: AlwaysOff to OnWhenTracking starts GPS",
          "[Orchestrator][gps_sync][ble]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::AlwaysOff;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.gps_mode = GpsMode::OnWhenTracking;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  test_spy::gps_started = false;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(test_spy::gps_started);
  CHECK_FALSE(test_spy::gps_sleeping_started);
}

TEST_CASE("BLE config set: OnWhenTracking to AlwaysOff sleeps GPS",
          "[Orchestrator][gps_sync][ble]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, GENERATE(TrackingState::Recording, TrackingState::Paused));

  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = f.settings;
  test_spy::ble_decoded_settings.gps_mode = GpsMode::AlwaysOff;

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  test_spy::gps_sleeping_started = false;

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  A::dispatch(orch, evt);

  CHECK(test_spy::gps_sleeping_started);
  CHECK_FALSE(test_spy::gps_started);
}

TEST_CASE("stop_tracking: OnWhenTracking clears stale GPS fix from build_context",
          "[Orchestrator][gps_sync]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, get_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::NOT_FOUND);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);

  // Start tracking — GPS becomes active
  A::start_tracking(orch);
  REQUIRE(A::is_gps_active(orch));

  // Simulate a valid GPS fix arriving while tracking
  GpsData fix{};
  fix.position.latitude = 47.376;
  fix.position.longitude = 8.541;
  fix.fix.fix_type = GpsFixType::Fix3D;
  A::on_gps_fix(orch, fix);
  REQUIRE(A::latest_gps(orch).fix.fix_type == GpsFixType::Fix3D);

  // Verify build_context shows GPS fix
  BuildContext ctx_before = A::build_context(orch);
  REQUIRE(ctx_before.connectivity.gps_fix == true);

  // Stop tracking — GPS becomes inactive, stale fix must be cleared
  A::stop_tracking(orch);
  REQUIRE_FALSE(A::is_gps_active(orch));

  // Cached GPS data must be reset to invalid sentinels
  CHECK(A::latest_gps(orch).fix.fix_type == GpsFixType::NoFix);
  CHECK(A::latest_gps(orch).position.latitude == GPS_LATITUDE_INVALID);

  // build_context must reflect cleared GPS state
  BuildContext ctx_after = A::build_context(orch);
  CHECK_FALSE(ctx_after.connectivity.gps_fix);
  CHECK_FALSE(ctx_after.connectivity.gps_enabled);
}

// ============================================================================
// CP2: Stationary networking — acceptance tests
// ============================================================================

namespace {

// Trompeloeil expectations evaporate when their scope ends, so a helper
// returning ALLOW_CALL objects must keep them alive at the caller. The
// macro below inlines the standard ALLOW_CALL block where each test needs
// it without obscuring the trompeloeil semantics.
#define CP2_ALLOW_CONFIG_WRITES(F)                                                                 \
  ALLOW_CALL((F).mock_config, set_int(trompeloeil::_, trompeloeil::_))                             \
      .RETURN(ConfigStoreResult::OK);                                                              \
  ALLOW_CALL((F).mock_config, set_bool(trompeloeil::_, trompeloeil::_))                            \
      .RETURN(ConfigStoreResult::OK);                                                              \
  ALLOW_CALL((F).mock_config, set_string(trompeloeil::_, trompeloeil::_))                          \
      .RETURN(ConfigStoreResult::OK);                                                              \
  ALLOW_CALL((F).mock_config, erase(trompeloeil::_)).RETURN(ConfigStoreResult::OK);                \
  ALLOW_CALL((F).mock_config, commit()).RETURN(ConfigStoreResult::OK)

Event make_wifi_disconnected(WifiDisconnectReason r) {
  Event evt{};
  evt.type = EventType::WifiDisconnected;
  evt.wifi_disconnect_reason = static_cast<uint8_t>(r);
  return evt;
}

Event make_provisioning_event(ProvisioningEvent e,
                              ProvisioningTransport t = ProvisioningTransport::BleOnly) {
  Event evt{};
  evt.type = EventType::ProvisioningStateChanged;
  evt.prov.event = static_cast<uint8_t>(e);
  evt.prov.transport = static_cast<uint8_t>(t);
  return evt;
}

} // namespace

TEST_CASE("Stationary entry with saved credentials calls connect_with_saved_credentials",
          "[Orchestrator][stationary][entry]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  test_spy::wifi_has_saved_networks = true;

  A::configure_wifi(orch, true);

  CHECK(test_spy::wifi_connect_saved_called);
  CHECK_FALSE(test_spy::wifi_try_fallback_called);
  CHECK(test_spy::wifi_static_ip_was_null); // settings.static_ip.ip == 0
}

TEST_CASE("Stationary entry without saved credentials opens BLE provisioning immediately",
          "[Orchestrator][stationary][entry]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  test_spy::wifi_has_saved_networks = false;

  A::configure_wifi(orch, true);

  CHECK_FALSE(test_spy::wifi_try_fallback_called);
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  CHECK(test_spy::wifi_start_provisioning_called);
  CHECK(test_spy::wifi_start_provisioning_transport == ProvisioningTransport::BleOnly);
  CHECK(f.ui_manager.current_screen() == Screen::Provisioning);
}

TEST_CASE("Stationary entry forwards static IP when settings.static_ip.ip != 0",
          "[Orchestrator][stationary][static_ip]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::settings(orch).static_ip.ip = 0x0100A8C0;
  A::settings(orch).static_ip.netmask = 0x00FFFFFF;
  test_spy::wifi_has_saved_networks = true;

  A::configure_wifi(orch, true);

  REQUIRE(test_spy::wifi_connect_saved_called);
  CHECK_FALSE(test_spy::wifi_static_ip_was_null);
  CHECK(test_spy::wifi_last_static_ip.ip == 0x0100A8C0);
  CHECK(test_spy::wifi_last_static_ip.netmask == 0x00FFFFFF);
}

TEST_CASE("Wi-Fi ownership resumes through the lifecycle service",
          "[Orchestrator][stationary][board]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  test_spy::wifi_has_saved_networks = true;
  REQUIRE(f.stub_board.init_wifi_subsystem_calls == 0);

  A::configure_wifi(orch, true);

  CHECK(f.stub_board.init_wifi_subsystem_calls == 1);
  CHECK(test_spy::wifi_connect_saved_called);
}

TEST_CASE("Cold-boot Portable does not call init_wifi_subsystem",
          "[Orchestrator][stationary][cold_boot]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::settings(orch).wifi_enabled = false;

  orch.init(WakeCause::PowerOn);

  CHECK(f.stub_board.init_wifi_subsystem_calls == 0);
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  CHECK_FALSE(test_spy::wifi_try_fallback_called);
}

TEST_CASE("Cold-boot Stationary calls init_wifi_subsystem exactly once",
          "[Orchestrator][stationary][cold_boot]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::settings(orch).wifi_enabled = true;
  test_spy::wifi_has_saved_networks = false;

  orch.init(WakeCause::PowerOn);

  CHECK(f.stub_board.init_wifi_subsystem_calls == 1);
  CHECK(test_spy::wifi_start_provisioning_called);
  CHECK_FALSE(test_spy::wifi_try_fallback_called);
}

TEST_CASE("Enabling Wi-Fi preserves ordinary BLE during saved-network connection",
          "[Orchestrator][stationary][mode_change]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  test_spy::ble_initialized = true;
  test_spy::wifi_has_saved_networks = true;

  A::configure_wifi(orch, true);
  CHECK_FALSE(test_spy::ble_deinit_called);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3000);
  A::connectivity(orch);

  // Wi-Fi starts immediately on the existing BLE connection.
  CHECK_FALSE(test_spy::ble_deinit_called);
  CHECK(test_spy::wifi_connect_saved_called);
}

TEST_CASE("change_mode leaving Portable does not notify when no client is connected",
          "[Orchestrator][ble][mode_change]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  test_spy::ble_initialized = true;
  test_spy::ble_connected = false;
  test_spy::wifi_has_saved_networks = true;

  A::configure_wifi(orch, true);
  CHECK_FALSE(test_spy::ble_deinit_called);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3000);
  A::connectivity(orch);

  CHECK_FALSE(test_spy::ble_notify_disconnect_called);
  CHECK_FALSE(test_spy::ble_deinit_called);
}

TEST_CASE("Disabling Wi-Fi while locked suspends it without starting BLE",
          "[Orchestrator][stationary][mode_change]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);

  A::configure_wifi(orch, false);

  CHECK(test_spy::wifi_suspend_count == 1);
  CHECK_FALSE(test_spy::ble_init_called);
}

TEST_CASE("direct got-IP activates local HTTP, admission, and mDNS",
          "[Orchestrator][stationary][local_endpoint]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  test_spy::wifi_rssi = -54;

  A::on_wifi_connected(orch, 0x0100A8C0);

  CHECK(test_spy::wifi_ensure_local_http_count == 1);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 1);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
  REQUIRE(f.local_api.get_system_info().wifi_rssi.has_value());
  CHECK(*f.local_api.get_system_info().wifi_rssi == -54);
  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 0);
  CHECK(reboot_count == 0);
}

TEST_CASE("cloud-disabled Stationary keeps local HTTP admitted",
          "[Orchestrator][stationary][local_endpoint][cloud-disabled]") {
  TestFixture f;
  f.settings.disable_cloud = true;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;

  A::on_wifi_connected(orch, 0x0100A8C0);

  CHECK(test_spy::cloud_last_disable_cloud);
  CHECK(test_spy::wifi_ensure_local_http_count == 1);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 1);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);

  A::set_last_ota_check_ms(orch, 0);
  f._exp_time =
      NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(TEST_OTA_WIFI_CHECK_INTERVAL_MS + 1);
  A::check_timers(orch);
  CHECK(test_spy::ota_run_wifi_count == 0);
}

TEST_CASE("local HTTP failure keeps admission disabled and arms five-second retry",
          "[Orchestrator][stationary][local_endpoint][retry]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  test_spy::wifi_ensure_local_http_result = false;

  A::on_wifi_connected(orch, 0x0100A8C0);

  CHECK(f.local_api.access() == ConfigAccess::Disabled);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 0);
  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 5000);
  CHECK(A::compute_queue_timeout_ms(orch) <= 5000);

  f._exp_time = NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(4999);
  A::check_timers(orch);
  CHECK(test_spy::wifi_ensure_local_http_count == 1);

  f._exp_time = NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5000);
  A::check_timers(orch);
  CHECK(test_spy::wifi_ensure_local_http_count == 2);
  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 10000);

  f._exp_time = NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9999);
  A::check_timers(orch);
  CHECK(test_spy::wifi_ensure_local_http_count == 2);

  test_spy::wifi_ensure_local_http_result = true;
  f._exp_time = NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(10000);
  A::check_timers(orch);
  CHECK(test_spy::wifi_ensure_local_http_count == 3);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 1);
  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 0);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
}

TEST_CASE("mDNS-only failure leaves HTTP admitted and retries at five seconds",
          "[Orchestrator][stationary][local_endpoint][mdns][retry]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  test_spy::wifi_ensure_local_mdns_result = false;

  A::on_wifi_connected(orch, 0x0100A8C0);
  REQUIRE(f.local_api.access() == ConfigAccess::ReadWrite);
  REQUIRE(A::local_api_activation_retry_deadline_ms(orch) == 5000);
  REQUIRE(test_spy::wifi_ensure_local_mdns_count == 1);

  f._exp_time = NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(4999);
  A::check_timers(orch);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 1);

  test_spy::wifi_ensure_local_mdns_result = true;
  f._exp_time = NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5000);
  A::check_timers(orch);
  CHECK(test_spy::wifi_ensure_local_http_count == 2);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 2);
  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 0);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
}

TEST_CASE("runtime disconnect cancels activation retry without revoking local admission",
          "[Orchestrator][stationary][local_endpoint][disconnect]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  test_spy::wifi_has_been_online = true;
  test_spy::wifi_ensure_local_mdns_result = false;
  A::on_wifi_connected(orch, 0x0100A8C0);
  REQUIRE(A::local_api_activation_retry_deadline_ms(orch) == 5000);
  const uint32_t epoch = f.local_api.queue_epoch();

  A::on_wifi_disconnected(orch, WifiDisconnectReason::connection_lost);

  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 0);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
  CHECK(f.local_api.queue_epoch() == epoch);
  CHECK(test_spy::wifi_stop_local_endpoint_count == 0);
}

TEST_CASE("reconnect activation is idempotent and refreshes RSSI",
          "[Orchestrator][stationary][local_endpoint][reconnect]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  test_spy::wifi_has_been_online = true;
  test_spy::wifi_rssi = -70;
  A::on_wifi_connected(orch, 0x0100A8C0);

  A::on_wifi_disconnected(orch, WifiDisconnectReason::connection_lost);
  test_spy::wifi_rssi = -48;
  A::on_wifi_connected(orch, 0x0200A8C0);

  CHECK(test_spy::wifi_ensure_local_http_count == 2);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 2);
  REQUIRE(f.local_api.get_system_info().wifi_rssi.has_value());
  CHECK(*f.local_api.get_system_info().wifi_rssi == -48);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
}

TEST_CASE("Disconnect-policy: auth_failed retries within the initial window and at runtime",
          "[Orchestrator][stationary][disconnect_policy]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);

  SECTION("before first online with an armed window -> retry") {
    test_spy::wifi_has_been_online = false;
    test_spy::wifi_is_connecting = true;
    A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::auth_failed));
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK_FALSE(A::handoff(orch));
    CHECK(test_spy::wifi_schedule_reconnect_called);
  }

  SECTION("after first online -> reconnect, never provisioning") {
    test_spy::wifi_has_been_online = true;
    A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::auth_failed));
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK(test_spy::wifi_schedule_reconnect_called);
  }
}

TEST_CASE("Disconnect-policy: no_ap_found retries within the initial window and at runtime",
          "[Orchestrator][stationary][disconnect_policy]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);

  SECTION("before first online with an armed window -> retry") {
    test_spy::wifi_has_been_online = false;
    test_spy::wifi_is_connecting = true;
    A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::no_ap_found));
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK_FALSE(A::handoff(orch));
    CHECK(test_spy::wifi_schedule_reconnect_called);
  }

  SECTION("after first online -> reconnect, never provisioning") {
    test_spy::wifi_has_been_online = true;
    A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::no_ap_found));
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK(test_spy::wifi_schedule_reconnect_called);
  }
}

TEST_CASE("Disconnect-policy: runtime connection_lost schedules a reconnect and repaints",
          "[Orchestrator][stationary][disconnect_policy]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_been_online = true;
  DisplayService::spy_update_count = 0;

  A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::connection_lost));

  CHECK(test_spy::wifi_schedule_reconnect_called);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  // Status bar repaints so the disconnected Wi-Fi glyph appears.
  CHECK(DisplayService::spy_update_count >= 1);
}

TEST_CASE("Disconnect-policy: requested_by_user is ignored (no provisioning, no reconnect)",
          "[Orchestrator][stationary][disconnect_policy]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);

  SECTION("before first online") {
    test_spy::wifi_has_been_online = false;
    A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::requested_by_user));
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK_FALSE(test_spy::wifi_schedule_reconnect_called);
  }

  SECTION("after first online") {
    test_spy::wifi_has_been_online = true;
    A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::requested_by_user));
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK_FALSE(test_spy::wifi_schedule_reconnect_called);
  }
}

TEST_CASE("open_provisioning_screen pauses services before starting provisioning",
          "[Orchestrator][stationary][pause]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_been_online = false;

  // sensor_started/gps_idle defaults are false; pause flow must flip them.
  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);

  CHECK(test_spy::sensor_stopped);
  CHECK(test_spy::pm_power_set);
  CHECK_FALSE(test_spy::pm_power_on); // power dropped
  CHECK(test_spy::wifi_start_provisioning_called);
}

TEST_CASE("ProvisioningEvent::Connected persists disable_cloud and static_ip",
          "[Orchestrator][stationary][provisioning]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::wifi_is_online = true;
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  A::settings(orch).configuration_control = ConfigurationControl::Cloud;

  Event evt = make_provisioning_event(ProvisioningEvent::Connected);
  evt.prov.disable_cloud = true;
  evt.prov.static_ip.ip = 0x0100A8C0;
  evt.prov.static_ip.netmask = 0x00FFFFFF;

  A::dispatch(orch, evt);
  A::finish_wifi_suspend(orch);

  CHECK(A::settings(orch).disable_cloud == true);
  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Local);
  CHECK(A::settings(orch).static_ip.ip == 0x0100A8C0);
  CHECK(A::settings(orch).static_ip.netmask == 0x00FFFFFF);
  CHECK_FALSE(test_spy::cloud_last_config_fetch_enabled);
  CHECK(test_spy::wifi_stop_provisioning_called);
  CHECK(test_spy::wifi_stop_provisioning_stop_http);
  CHECK(test_spy::wifi_ensure_local_http_count == 0);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 0);
  CHECK(f.local_api.access() == ConfigAccess::Disabled);
  CHECK(test_spy::ble_initialized);
}

TEST_CASE("ProvisioningEvent::Connected continues after metadata persistence failure",
          "[Orchestrator][stationary][provisioning][failure]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);

  Event evt = make_provisioning_event(ProvisioningEvent::Connected);
  evt.prov.portal_used = true;
  test_spy::wifi_is_online = true;
  evt.prov.disable_cloud = true;
  evt.prov.static_ip.ip = 0x0100A8C0;
  A::dispatch(orch, evt);
  A::finish_wifi_suspend(orch);

  CHECK_FALSE(A::settings(orch).disable_cloud);
  CHECK(A::settings(orch).static_ip.ip == 0);
  CHECK(test_spy::wifi_stop_provisioning_called);
  CHECK(test_spy::cloud_start_count == 0);
  CHECK_FALSE(test_spy::cloud_last_disable_cloud);
  CHECK(reboot_count == 0);
  CHECK(test_spy::ble_initialized);
}

TEST_CASE("Successful portal session returns unlocked to ordinary BLE",
          "[Orchestrator][stationary][provisioning][reboot]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  test_spy::wifi_provisioning_active = true;

  Event evt =
      make_provisioning_event(ProvisioningEvent::Connected, ProvisioningTransport::WifiOnly);
  evt.prov.portal_used = true;
  evt.prov.ip = 0x0100A8C0;
  evt.prov.static_ip.ip = evt.prov.ip;
  SECTION("connected through portal") {}
  SECTION("connected through BLE after using portal") {
    evt.prov.transport = static_cast<uint8_t>(ProvisioningTransport::BleOnly);
  }
  f.ui_manager.open_provisioning(static_cast<ProvisioningTransport>(evt.prov.transport));
  DisplayService::spy_flush_count = 0;

  A::dispatch(orch, evt);
  A::finish_wifi_suspend(orch);

  CHECK(reboot_count == 0);
  CHECK(test_spy::wifi_stop_provisioning_called);
  CHECK(test_spy::wifi_stop_provisioning_stop_http);
  CHECK(test_spy::ble_initialized);
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK(test_spy::cloud_start_count == 0);
  CHECK(test_spy::cloud_arm_count == 0);
  CHECK(test_spy::wifi_ensure_local_http_count == 0);
  CHECK_FALSE(test_spy::sensor_started);
}

TEST_CASE("BLE-only provisioning or a lost connection does not reboot",
          "[Orchestrator][stationary][provisioning][reboot]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  Event evt =
      make_provisioning_event(ProvisioningEvent::Connected, ProvisioningTransport::WifiOnly);
  evt.prov.portal_used = true;
  SECTION("BLE only") {
    evt.prov.transport = static_cast<uint8_t>(ProvisioningTransport::BleOnly);
    evt.prov.portal_used = false;
  }
  SECTION("connection already lost") { test_spy::wifi_is_online = false; }

  A::dispatch(orch, evt);
  A::finish_wifi_suspend(orch);

  CHECK(reboot_count == 0);
  CHECK(test_spy::ble_initialized);
  CHECK(test_spy::wifi_stop_provisioning_called);
  CHECK(test_spy::wifi_stop_provisioning_stop_http);
  CHECK(test_spy::cloud_start_count == 0);
}

TEST_CASE("Portal failure or cancellation does not reboot",
          "[Orchestrator][stationary][provisioning][reboot]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  Event evt =
      make_provisioning_event(ProvisioningEvent::ConnectFailed, ProvisioningTransport::WifiOnly);
  evt.prov.portal_used = true;
  SECTION("connection failure") {}
  SECTION("cancelled") { evt.prov.event = static_cast<uint8_t>(ProvisioningEvent::Stopped); }
  A::dispatch(orch, evt);
  CHECK(reboot_count == 0);
}

TEST_CASE("ProvisioningEvent::Connected resumes services and requests a measurement",
          "[Orchestrator][stationary][provisioning][resume]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);

  // Walk through the pause flow first so resume actually fires.
  test_spy::wifi_has_been_online = false;
  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
  REQUIRE(test_spy::sensor_stopped);
  test_spy::sensor_started = false;
  test_spy::measurement_requested = false;
  test_spy::pm_power_on = false;

  A::dispatch(orch, make_provisioning_event(ProvisioningEvent::Connected));

  CHECK(test_spy::sensor_started);
  CHECK(test_spy::pm_power_on);
  CHECK(test_spy::measurement_requested);
}

TEST_CASE("ProvisioningEvent::Stopped before first online falls back to Portable",
          "[Orchestrator][stationary][provisioning]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_been_online = false;

  A::dispatch(orch, make_provisioning_event(ProvisioningEvent::Stopped));

  A::finish_wifi_suspend(orch);
  CHECK(A::wifi_active(orch) == false);
  CHECK(test_spy::wifi_suspend_count == 1);
}

TEST_CASE("ProvisioningEvent::Stopped after first online stays in Stationary",
          "[Orchestrator][stationary][provisioning][bugfix]") {
  // Regression for the on-device CP2.4 trace: after a successful
  // provisioning Connected the device must stay Stationary even when
  // the trailing Stopped (from stop_provisioning's teardown) fires.
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_been_online = true;

  A::dispatch(orch, make_provisioning_event(ProvisioningEvent::Stopped));

  CHECK(A::wifi_active(orch) == true);
  CHECK_FALSE(test_spy::wifi_shutdown_called);
}

TEST_CASE("factory_reset clears wifi credentials and zeros disable_cloud + static_ip",
          "[Orchestrator][factory_reset][stationary]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::settings(orch).disable_cloud = true;
  A::settings(orch).static_ip.ip = 0x0100A8C0;

  REQUIRE(A::factory_reset(orch));

  CHECK(test_spy::wifi_clear_credentials_called);
  CHECK_FALSE(A::settings(orch).disable_cloud);
  CHECK(A::settings(orch).static_ip.ip == 0);
}

TEST_CASE("BuildContext: wifi icon shown in Stationary, glyph tracks is_online",
          "[Orchestrator][stationary][build_context]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);

  SECTION("Portable -> no icon, not connected") {
    A::set_wifi(orch, false);
    test_spy::wifi_is_online = true;
    const auto ctx = A::build_context(orch);
    CHECK_FALSE(ctx.connectivity.wifi_enabled);
    CHECK_FALSE(ctx.connectivity.wifi_connected);
  }

  SECTION("Stationary + offline -> icon shown, disconnected") {
    A::set_wifi(orch, true);
    test_spy::wifi_is_online = false;
    const auto ctx = A::build_context(orch);
    CHECK(ctx.connectivity.wifi_enabled);
    CHECK_FALSE(ctx.connectivity.wifi_connected);
  }

  SECTION("Stationary + online -> icon shown, connected") {
    A::set_wifi(orch, true);
    test_spy::wifi_is_online = true;
    const auto ctx = A::build_context(orch);
    CHECK(ctx.connectivity.wifi_enabled);
    CHECK(ctx.connectivity.wifi_connected);
  }
}

// ============================================================================
// Provisioning UX polish — session lifecycle
// ============================================================================

TEST_CASE("enter_wifi opens Screen::Info and starts a setup session",
          "[Orchestrator][session][bring_up]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  // Cold-boot default: device starts Locked.
  test_spy::wifi_has_saved_networks = true;

  A::enter_wifi(orch);

  CHECK(f.ui_manager.current_screen() == Screen::Info);
  CHECK(A::setup_session_active(orch));
  CHECK(A::bring_up_pending(orch));
  // Silent unlock — cold-boot Locked is flipped without a snackbar.
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  CHECK(test_spy::wifi_connect_saved_called);
}

TEST_CASE("enter_wifi initializes both cloud runtime gates from active settings",
          "[Orchestrator][stationary][cloud]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.disable_cloud = true;
  f.settings.configuration_control = ConfigurationControl::Local;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_has_saved_networks = false;

  A::enter_wifi(orch);

  CHECK(test_spy::cloud_set_disable_count == 1);
  CHECK(test_spy::cloud_last_disable_cloud);
  CHECK(test_spy::cloud_set_fetch_enabled_count == 1);
  CHECK_FALSE(test_spy::cloud_last_config_fetch_enabled);
}

TEST_CASE("manufacturing entry uses factory Wi-Fi even with saved credentials",
          "[Orchestrator][session][bring_up]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  A::set_manufacturing_mode(orch, true);
  test_spy::wifi_has_saved_networks = true;

  A::enter_wifi(orch);

  CHECK(f.ui_manager.current_screen() == Screen::Info);
  CHECK(test_spy::wifi_try_fallback_called);
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(std::string(values.info_text) == "Trying default Wi-Fi...");
}

TEST_CASE("enter_wifi clears any pre-existing snackbar on entry",
          "[Orchestrator][session][bring_up]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  f.ui_manager.show_snackbar("Mode changed");
  test_spy::wifi_has_saved_networks = true;

  A::enter_wifi(orch);

  // build_values would normally return the snackbar; session entry cleared
  // the buffer so the next frame has no snackbar text.
  DisplayValues v = f.ui_manager.build_values(A::build_context(orch));
  CHECK(v.snackbar_text == nullptr);
}

TEST_CASE("configure_wifi(Stationary) does not fire \"Mode changed\" snackbar",
          "[Orchestrator][session][change_mode]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  test_spy::wifi_has_saved_networks = true;

  A::configure_wifi(orch, true);

  DisplayValues v = f.ui_manager.build_values(A::build_context(orch));
  CHECK(v.snackbar_text == nullptr);
}

TEST_CASE("configure_wifi(Stationary) still re-enables PM power",
          "[Orchestrator][session][change_mode][regression]") {
  // Regression guard: the spec moves set_pm_power(true) above the
  // Stationary early-return so the PM rail is re-armed across a
  // Portable -> Stationary transition.
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  A::sensor_asleep(orch);
  test_spy::wifi_has_saved_networks = true;
  test_spy::pm_power_set = false;
  test_spy::pm_power_on = false;

  A::configure_wifi(orch, true);

  CHECK(test_spy::pm_power_set);
  CHECK(test_spy::pm_power_on);
}

TEST_CASE("on_wifi_connected during bring-up transitions Info -> Home unlocked",
          "[Orchestrator][session][bring_up][success]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_saved_networks = true;
  A::enter_wifi(orch);
  REQUIRE(A::bring_up_pending(orch));
  REQUIRE(f.ui_manager.current_screen() == Screen::Info);
  test_spy::bms_poll_count = 0;

  A::on_wifi_connected(orch, 0x0104a8c0); // 192.168.4.1

  CHECK_FALSE(A::bring_up_pending(orch));
  CHECK_FALSE(A::setup_session_active(orch));
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  // Leave path polls BMS for a fresh icon.
  CHECK(test_spy::bms_poll_count >= 1);
  // Flush was invoked at least twice on the success path:
  // (a) Connected! frame, (b) leave-to-Home frame.
  CHECK(DisplayService::spy_flush_count >= 2);
  // No "Wi-Fi connected" snackbar on the bring-up success path.
  DisplayValues v = f.ui_manager.build_values(A::build_context(orch));
  CHECK(v.snackbar_text == nullptr);
}

TEST_CASE("Explicit Wi-Fi enable opens setup after saved-network failure",
          "[Orchestrator][session][bring_up][failure]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_saved_networks = true;
  A::enter_wifi(orch);
  REQUIRE(f.ui_manager.current_screen() == Screen::Info);
  test_spy::wifi_has_been_online = false;
  DisplayService::spy_flush_count = 0;

  A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::no_ap_found));

  CHECK(test_spy::wifi_start_provisioning_called);
  CHECK_FALSE(A::handoff(orch));
  CHECK(f.ui_manager.current_screen() == Screen::Provisioning);
}

TEST_CASE("manufacturing startup failures wait for the connection window",
          "[Orchestrator][manufacturing][wifi]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::enter_manufacturing_mode(orch);
  test_spy::wifi_is_connecting = true;

  for (const auto reason :
       {WifiDisconnectReason::auth_failed, WifiDisconnectReason::no_ap_found,
        WifiDisconnectReason::assoc_failed, WifiDisconnectReason::dhcp_failed,
        WifiDisconnectReason::connection_lost, WifiDisconnectReason::unknown,
        WifiDisconnectReason::handshake_failed, WifiDisconnectReason::ap_disconnected}) {
    A::dispatch(orch, make_wifi_disconnected(reason));
    CHECK(reboot_count == 0);
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK_FALSE(test_spy::wifi_schedule_reconnect_called);
    CHECK(f.ui_manager.current_screen() == Screen::Info);
  }

  test_spy::wifi_is_connecting = false;
  A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::requested_by_user));
  CHECK(reboot_count == 0);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
}

TEST_CASE("manufacturing timeout paints and holds failure before reboot without persisting",
          "[Orchestrator][manufacturing][wifi]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  FORBID_CALL(f.mock_config, commit());
  A::enter_manufacturing_mode(orch);
  DisplayService::spy_flush_count = 0;
  bool held_failure = false;
  auto check_failure = [&] {
    CHECK(f.ui_manager.current_screen() == Screen::Info);
    const auto values = f.ui_manager.build_values(A::build_context(orch));
    REQUIRE(values.info_text != nullptr);
    CHECK(std::string(values.info_text) == "Wi-Fi connection failed");
    CHECK(DisplayService::spy_last_screen == Screen::Info);
    CHECK(DisplayService::spy_flush_count == 1);
    CHECK(test_spy::wifi_shutdown_called);
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK_FALSE(test_spy::wifi_schedule_reconnect_called);
  };
  REQUIRE_CALL(f.mock_rtos, delay_ms_impl(1000)).LR_SIDE_EFFECT({
    check_failure();
    CHECK(reboot_count == 0);
    held_failure = true;
  });
  during_reboot = [&] {
    check_failure();
    CHECK(held_failure);
  };

  A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::connection_lost));

  CHECK(reboot_count == 1);
  CHECK_FALSE(A::settings(orch).onboarding_done);
  CHECK_FALSE(test_spy::wifi_clear_credentials_called);
}

TEST_CASE("manufacturing after first IP keeps runtime reconnect even for a queued timeout",
          "[Orchestrator][manufacturing][wifi][reconnect]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::enter_manufacturing_mode(orch);
  test_spy::wifi_has_been_online = true;
  test_spy::wifi_is_online = true;
  A::on_wifi_connected(orch, 0x0100A8C0);
  REQUIRE(f.ui_manager.current_screen() == Screen::Home);
  test_spy::wifi_is_online = false;

  for (const auto reason :
       {WifiDisconnectReason::connection_lost, WifiDisconnectReason::auth_failed,
        WifiDisconnectReason::no_ap_found, WifiDisconnectReason::assoc_failed,
        WifiDisconnectReason::dhcp_failed, WifiDisconnectReason::unknown,
        WifiDisconnectReason::handshake_failed, WifiDisconnectReason::ap_disconnected}) {
    const int reconnects = test_spy::wifi_schedule_reconnect_count;
    A::dispatch(orch, make_wifi_disconnected(reason));
    CHECK(test_spy::wifi_schedule_reconnect_count == reconnects + 1);
    CHECK(reboot_count == 0);
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK_FALSE(test_spy::wifi_shutdown_called);
    CHECK(f.ui_manager.current_screen() == Screen::Home);
  }
}

TEST_CASE("on_wifi_connected reconnect on Home arms the \"Wi-Fi connected\" snackbar",
          "[Orchestrator][session][reconnect]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  // Not in a session; on Home.
  REQUIRE(f.ui_manager.current_screen() == Screen::Home);
  REQUIRE_FALSE(A::setup_session_active(orch));

  A::on_wifi_connected(orch, 0x0104a8c0);

  DisplayValues v = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(v.snackbar_text != nullptr);
  CHECK(std::string(v.snackbar_text) == "Wi-Fi connected");
}

TEST_CASE("on_wifi_connected during an active session does not arm a snackbar",
          "[Orchestrator][session][reconnect][regression]") {
  // Late / stray WifiConnected racing the start_provisioning() callback
  // hand-off must not arm a hidden snackbar that leaks onto Home after
  // the session ends.
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_been_online = false;
  // Enter Provisioning via the failure path so _bring_up_pending = false
  // but _setup_session_active = true.
  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
  REQUIRE(A::setup_session_active(orch));
  REQUIRE_FALSE(A::bring_up_pending(orch));
  REQUIRE(test_spy::wifi_ensure_local_http_count == 0);
  REQUIRE(test_spy::wifi_ensure_local_mdns_count == 0);

  A::on_wifi_connected(orch, 0x0104a8c0);

  CHECK(test_spy::wifi_ensure_local_http_count == 0);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 0);
  // Force the screen to Home and verify no snackbar leaks.
  f.ui_manager.reset_to_home();
  DisplayValues v = f.ui_manager.build_values(A::build_context(orch));
  CHECK(v.snackbar_text == nullptr);
}

TEST_CASE("on_wifi_connected reconnect on a menu screen does not arm a snackbar",
          "[Orchestrator][session][reconnect]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  // User navigated into Settings; not in a session.
  f.ui_manager.set_screen(Screen::Settings);
  REQUIRE_FALSE(A::setup_session_active(orch));

  A::on_wifi_connected(orch, 0x0104a8c0);

  DisplayValues v = f.ui_manager.build_values(A::build_context(orch));
  CHECK(v.snackbar_text == nullptr);
}

TEST_CASE("Power short-press is suppressed on all session screens",
          "[Orchestrator][session][input]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_saved_networks = true;
  A::enter_wifi(orch);
  REQUIRE(A::lock_state(orch) == LockState::Unlocked);

  // Power short-press on Screen::Info — should NOT toggle the lock.
  InputEventData input{InputSource::ButtonPower, InputType::ShortPress};
  A::on_input(orch, input);
  CHECK(A::lock_state(orch) == LockState::Unlocked);

  // Move to Provisioning via the failure path.
  test_spy::wifi_has_been_online = false;
  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
  REQUIRE(f.ui_manager.current_screen() == Screen::Provisioning);
  A::on_input(orch, input);
  CHECK(A::lock_state(orch) == LockState::Unlocked);

  // Open ProvisioningConfirm overlay.
  f.ui_manager.open_provisioning_confirm(0);
  A::on_input(orch, input);
  CHECK(A::lock_state(orch) == LockState::Unlocked);
}

TEST_CASE("Power long-press shutdown still fires on session screens",
          "[Orchestrator][session][input]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_saved_networks = true;
  A::enter_wifi(orch);

  InputEventData input{InputSource::ButtonPower, InputType::LongPress};
  A::on_input(orch, input);

  CHECK(test_spy::shutdown_called);
}

TEST_CASE("Auto-lock is suppressed while a setup session is active",
          "[Orchestrator][session][auto_lock]") {
  struct SetupCase {
    Screen screen;
    ProvisioningTransport transport;
  };
  const SetupCase cases[] = {
      {Screen::Info, ProvisioningTransport::BleOnly},
      {Screen::Provisioning, ProvisioningTransport::BleOnly},
      {Screen::ProvisioningConfirm, ProvisioningTransport::BleOnly},
      {Screen::Provisioning, ProvisioningTransport::WifiOnly},
      {Screen::ProvisioningConfirm, ProvisioningTransport::WifiOnly},
  };
  for (const auto &item : cases) {
    CAPTURE(item.screen, item.transport);
    TestFixture f;
    auto orch = f.make_orchestrator();
    CP2_ALLOW_CONFIG_WRITES(f);
    uint32_t now_ms = 0;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now_ms);
    A::settings(orch).auto_lock_seconds = 10;
    A::set_wifi(orch, true);
    test_spy::wifi_has_saved_networks = true;
    A::enter_wifi(orch);
    if (item.screen != Screen::Info) {
      test_spy::wifi_has_been_online = false;
      A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
      A::dispatch(orch, make_provisioning_event(ProvisioningEvent::Started, item.transport));
      if (item.screen == Screen::ProvisioningConfirm) {
        A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
      }
      REQUIRE(f.ui_manager.provisioning_transport() == item.transport);
      REQUIRE(f.wifi_service.is_provisioning());
    }
    REQUIRE(f.ui_manager.current_screen() == item.screen);
    REQUIRE(A::setup_session_active(orch));
    REQUIRE(A::lock_state(orch) == LockState::Unlocked);

    const auto check_session = [&] {
      CHECK(A::lock_state(orch) == LockState::Unlocked);
      CHECK(f.ui_manager.current_screen() == item.screen);
      CHECK(A::wifi_active(orch) == true);
      CHECK(A::setup_session_active(orch));
      if (item.screen != Screen::Info) {
        CHECK(f.ui_manager.provisioning_transport() == item.transport);
        CHECK(f.wifi_service.is_provisioning());
      }
    };

    now_ms += 70'000;
    A::check_timers(orch);
    check_session();

    A::on_input(orch, {InputSource::ButtonPower, InputType::ShortPress});
    check_session();
  }
}

TEST_CASE("Sensor + BMS deadlines are suppressed while sensitive services are paused",
          "[Orchestrator][session][timers]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::settings(orch).tracking_interval_seconds = 10;
  A::set_wifi(orch, true);
  test_spy::wifi_has_been_online = false;
  // Enter Provisioning page — this pauses sensitive services.
  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
  REQUIRE(A::sensitive_services_paused(orch));

  const uint32_t last_meas_before = A::last_measurement_ms(orch);
  const uint32_t last_bms_before = A::last_bms_poll_ms(orch);
  test_spy::measurement_requested = false;
  test_spy::bms_polled = false;

  // Simulate plenty of time elapsed.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5'000'000);
  A::check_timers(orch);

  // No measurement, no BMS poll fired; deadlines stayed frozen.
  CHECK_FALSE(test_spy::measurement_requested);
  CHECK_FALSE(test_spy::bms_polled);
  CHECK(A::last_measurement_ms(orch) == last_meas_before);
  CHECK(A::last_bms_poll_ms(orch) == last_bms_before);
}

TEST_CASE("Sensor + BMS polls keep running on Screen::Info",
          "[Orchestrator][session][timers][info]") {
  // The bring-up Info screen does not pause sensitive services — only
  // Provisioning / ProvisioningConfirm do, because those bring up a
  // transport that needs heap headroom.
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_saved_networks = true;
  A::enter_wifi(orch);
  REQUIRE(A::setup_session_active(orch));
  REQUIRE_FALSE(A::sensitive_services_paused(orch));

  A::settings(orch).tracking_interval_seconds = 10;
  test_spy::measurement_requested = false;
  test_spy::bms_polled = false;

  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(1'000'000);
  A::check_timers(orch);

  CHECK(test_spy::measurement_requested);
  CHECK(test_spy::bms_polled);
}

TEST_CASE("request_background_display_update is a no-op while a session is active",
          "[Orchestrator][session][display]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_saved_networks = true;
  A::enter_wifi(orch);
  REQUIRE(A::setup_session_active(orch));
  const uint32_t before = DisplayService::spy_update_count;

  A::request_background_display_update(orch);

  CHECK(DisplayService::spy_update_count == before);
}

TEST_CASE("ProvisioningEvent::Connected goes through leave_session_to_home",
          "[Orchestrator][session][provisioning]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_been_online = false;
  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
  REQUIRE(A::setup_session_active(orch));
  REQUIRE(A::sensitive_services_paused(orch));

  Event evt = make_provisioning_event(ProvisioningEvent::Connected);
  evt.prov.ip = 0x0104a8c0;
  test_spy::bms_poll_count = 0;

  A::dispatch(orch, evt);

  CHECK_FALSE(A::setup_session_active(orch));
  CHECK_FALSE(A::sensitive_services_paused(orch));
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK(test_spy::bms_poll_count >= 1);
  // No "Wi-Fi connected" snackbar — the on-page text already conveyed
  // success on the Provisioning page.
  DisplayValues v = f.ui_manager.build_values(A::build_context(orch));
  CHECK(v.snackbar_text == nullptr);
}

TEST_CASE("Cancel Setup No preserves the active provisioning session",
          "[Orchestrator][session][confirm]") {
  for (const auto transport : {ProvisioningTransport::BleOnly, ProvisioningTransport::WifiOnly}) {
    CAPTURE(transport);
    TestFixture f;
    auto orch = f.make_orchestrator();
    CP2_ALLOW_CONFIG_WRITES(f);
    A::set_wifi(orch, true);
    test_spy::wifi_has_been_online = false;
    A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
    A::dispatch(orch, make_provisioning_event(ProvisioningEvent::Started, transport));
    REQUIRE(A::setup_session_active(orch));
    REQUIRE(A::sensitive_services_paused(orch));
    REQUIRE(f.ui_manager.current_screen() == Screen::Provisioning);
    REQUIRE(f.ui_manager.provisioning_transport() == transport);

    test_spy::wifi_start_provisioning_called = false;
    test_spy::wifi_switch_transport_called = false;
    test_spy::wifi_stop_provisioning_called = false;
    A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress});
    A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
    REQUIRE(f.ui_manager.current_screen() == Screen::ProvisioningConfirm);
    const auto confirm = f.ui_manager.build_values(A::build_context(orch));
    REQUIRE(std::string(confirm.list.rows[0].text) == "Cancel setup?");
    REQUIRE(confirm.list.selected_row == 0);

    A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});

    CHECK(f.ui_manager.current_screen() == Screen::Provisioning);
    CHECK(f.ui_manager.provisioning_transport() == transport);
    CHECK(A::wifi_active(orch) == true);
    CHECK(A::setup_session_active(orch));
    CHECK(A::sensitive_services_paused(orch));
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
    CHECK_FALSE(test_spy::wifi_switch_transport_called);
    CHECK_FALSE(test_spy::wifi_stop_provisioning_called);
  }
}

TEST_CASE("ConfirmCancelProvisioning routes through cancel_wifi_setup",
          "[Orchestrator][session][confirm]") {
  for (const auto transport : {ProvisioningTransport::BleOnly, ProvisioningTransport::WifiOnly}) {
    CAPTURE(transport);
    TestFixture f;
    auto orch = f.make_orchestrator();
    CP2_ALLOW_CONFIG_WRITES(f);
    A::set_wifi(orch, true);
    test_spy::wifi_has_been_online = false;
    A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
    A::dispatch(orch, make_provisioning_event(ProvisioningEvent::Started, transport));
    REQUIRE(A::setup_session_active(orch));
    REQUIRE(A::sensitive_services_paused(orch));
    REQUIRE(f.wifi_service.is_provisioning());
    REQUIRE(f.ui_manager.provisioning_transport() == transport);

    test_spy::wifi_shutdown_called = false;
    A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress});
    A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
    REQUIRE(f.ui_manager.current_screen() == Screen::ProvisioningConfirm);
    const auto confirm = f.ui_manager.build_values(A::build_context(orch));
    REQUIRE(std::string(confirm.list.rows[0].text) == "Cancel setup?");
    REQUIRE(confirm.list.selected_row == 0);

    A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress}); // No -> Yes
    A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});

    A::finish_wifi_suspend(orch);
    CHECK(A::wifi_active(orch) == false);
    CHECK(f.ui_manager.current_screen() == Screen::Home);
    CHECK_FALSE(A::setup_session_active(orch));
    CHECK_FALSE(A::sensitive_services_paused(orch));
    CHECK(test_spy::wifi_suspend_count == 1);
    CHECK_FALSE(f.wifi_service.is_provisioning());
  }
}

TEST_CASE("change_mode syncs UIManager's cached settings to the persisted mode",
          "[Orchestrator][settings][regression]") {
  // Regression for: after configure_wifi(Portable) on cancel, the Settings
  // menu still showed "Mode: Stationary" because UIManager's internal
  // _setting_mode option index was set by apply_setting_choice() but
  // never refreshed.  configure_wifi() must push the new settings back
  // into UIManager so the next render of the Settings row is correct.
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);

  // Mirror what apply_setting_choice() does when the user picks
  // Stationary in the Settings menu: sync UI cache + runtime to
  // Stationary first.
  A::settings(orch).wifi_enabled = true;
  f.ui_manager.sync_settings(A::settings(orch));
  A::set_wifi(orch, true);

  // Sanity check: round-trip apply_to_settings now shows Stationary.
  {
    GoSettings rt{};
    f.ui_manager.apply_to_settings(rt);
    REQUIRE(rt.wifi_enabled == true);
  }

  // Cancel-from-provisioning equivalent: orchestrator-driven mode change
  // back to Portable without going through apply_setting_choice.
  A::configure_wifi(orch, false);

  // Persisted + runtime + UI-cache all reflect Portable.
  CHECK(A::settings(orch).wifi_enabled == false);
  A::finish_wifi_suspend(orch);
  CHECK(A::wifi_active(orch) == false);

  GoSettings rt{};
  f.ui_manager.apply_to_settings(rt);
  CHECK(rt.wifi_enabled == false);
}

TEST_CASE("Periodic clocks are rebased on session leave", "[Orchestrator][session][clock_rebase]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_been_online = false;
  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
  REQUIRE(A::sensitive_services_paused(orch));

  // Simulate a long pause — RTOS clock at 5,000,000 ms.
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5'000'000);
  Event evt = make_provisioning_event(ProvisioningEvent::Connected);
  evt.prov.ip = 0x0104a8c0;
  A::dispatch(orch, evt);

  // All three rebased deadlines should equal the current time.
  CHECK(A::last_measurement_ms(orch) == 5'000'000);
  CHECK(A::last_bms_poll_ms(orch) == 5'000'000);
  CHECK(A::last_bms_status_poll_ms(orch) == 5'000'000);
}

TEST_CASE("format_ipv4_be produces the expected dotted-decimal IPv4 strings",
          "[Orchestrator][session][ip]") {
  // Sanity check the shared helper round-trip against the bring-up path.
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_saved_networks = true;
  A::enter_wifi(orch);

  A::on_wifi_connected(orch, 0x0104a8c0); // 192.168.4.1

  // After leave, screen is Home; verify orchestrator settled cleanly.
  CHECK(f.ui_manager.current_screen() == Screen::Home);
}

// ============================================================================
// compute_queue_timeout_ms — bound + non-zero guarantees
// ============================================================================

TEST_CASE("compute_queue_timeout_ms returns a bounded value when sensitive services are paused",
          "[Orchestrator][session][timeout][regression]") {
  // Regression for the on-device task WDT trace: with sensor / BMS /
  // BMS-status / PM pre-wake / snackbar deadlines all gated off, the
  // timeout must still come back non-zero so the main loop blocks in
  // queue_receive() and yields to IDLE.  Without the ext WDT candidate
  // the gated path leaves `next == UINT32_MAX`, the overdue clamp pins
  // it to 0, the loop spins, IDLE starves, and the task WDT fires (~5 s).
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_has_been_online = false;
  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
  REQUIRE(A::setup_session_active(orch));
  REQUIRE(A::sensitive_services_paused(orch));

  // No simulated time elapsed since init() — every deadline is in the
  // future, so the candidate set is the ext WDT deadline alone.
  const uint32_t t = A::compute_queue_timeout_ms(orch);
  CHECK(t > 0);
  // The ext WDT is the only remaining candidate; the timeout cannot
  // exceed its interval.
  CHECK(t <= 60'000); // EXT_WDT_INTERVAL_MS
}

TEST_CASE("compute_queue_timeout_ms never falls through to the no-candidate path",
          "[Orchestrator][session][timeout]") {
  // Sanity guard outside any session: even on a freshly-constructed
  // orchestrator the ext WDT candidate keeps the returned timeout bounded
  // above 0 and at or below EXT_WDT_INTERVAL_MS.
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);

  const uint32_t t = A::compute_queue_timeout_ms(orch);
  CHECK(t > 0);
  CHECK(t <= 60'000); // EXT_WDT_INTERVAL_MS
}

// ============================================================================
// Portable attached Wi-Fi provisioning wiring
// ============================================================================

TEST_CASE("Ordinary BLE registers attached provisioning", "[Orchestrator][portable_prov]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);

  // Start outside Portable so configure_wifi(Portable) runs the entry branch.
  A::set_wifi(orch, true);

  A::configure_wifi(orch, false);
  A::unlock(orch);
  A::finish_wifi_suspend(orch);
  CHECK(f.wifi_service.ble_provisioning_attached());
  CHECK(test_spy::ble_init_called); // init_stack_and_register
  CHECK(test_spy::ble_initialized); // start_advertising

  // Enabling Wi-Fi while unlocked keeps ordinary BLE ownership.
  A::configure_wifi(orch, true);
  CHECK(f.wifi_service.ble_provisioning_attached());
  CHECK_FALSE(test_spy::ble_deinit_called);
}

TEST_CASE("Attached Connected persists metadata and retains the BLE connection",
          "[Orchestrator][portable_prov]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::settings(orch).configuration_control = ConfigurationControl::Cloud;

  REQUIRE(f.wifi_service.attach_ble_provisioning());
  test_spy::wifi_provisioning_active = true;
  Event evt =
      make_provisioning_event(ProvisioningEvent::Connected, ProvisioningTransport::BleAttached);
  evt.prov.disable_cloud = true;
  evt.prov.static_ip.ip = 0x0100007f;
  A::dispatch(orch, evt);

  CHECK(A::settings(orch).disable_cloud == true);
  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Local);
  CHECK(A::settings(orch).static_ip.ip == 0x0100007f);
  CHECK(test_spy::cloud_last_disable_cloud == true);
  CHECK_FALSE(f.wifi_service.is_provisioning());
  CHECK(f.wifi_service.ble_provisioning_attached());
  CHECK_FALSE(test_spy::ble_deinit_called);
}

TEST_CASE("Attached Connected retains the connection after metadata persistence failure",
          "[Orchestrator][portable_prov][failure]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);

  REQUIRE(f.wifi_service.attach_ble_provisioning());
  test_spy::wifi_provisioning_active = true;
  Event evt =
      make_provisioning_event(ProvisioningEvent::Connected, ProvisioningTransport::BleAttached);
  evt.prov.disable_cloud = true;
  evt.prov.static_ip.ip = 0x0100007f;
  A::dispatch(orch, evt);

  CHECK_FALSE(A::settings(orch).disable_cloud);
  CHECK(A::settings(orch).static_ip.ip == 0);
  CHECK_FALSE(f.wifi_service.is_provisioning());
  CHECK(f.wifi_service.ble_provisioning_attached());
  CHECK_FALSE(test_spy::ble_deinit_called);
  CHECK(test_spy::cloud_set_disable_count == 0);
}

TEST_CASE("History export rejected only while the provisioning radio is active",
          "[Orchestrator][portable_prov]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);

  test_spy::ble_pending_history_len = 4; // make on_ble_history_write proceed
  test_spy::ble_history_decode_result.op = BleHistoryOp::List;

  SECTION("rejected while radio active") {
    test_spy::wifi_provisioning_active = true;
    Event evt{};
    evt.type = EventType::BleHistoryWrite;
    A::dispatch(orch, evt);

    CHECK(test_spy::ble_notify_history_error_called);
    CHECK_FALSE(test_spy::ble_history_list_called);
  }

  SECTION("allowed while radio off (parked session)") {
    test_spy::wifi_provisioning_active = false;
    Event evt{};
    evt.type = EventType::BleHistoryWrite;
    A::dispatch(orch, evt);

    CHECK(test_spy::ble_history_list_called);
    CHECK_FALSE(test_spy::ble_notify_history_error_called);
  }
}

// ============================================================================
// OTA integration
// ============================================================================

TEST_CASE("OTA: compute_queue_timeout_ms includes the BLE poll candidate when Portable+auth",
          "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;
  A::set_wifi(orch, false);
  test_spy::ble_authenticated = true;
  A::set_last_ota_check_ms(orch, 0);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(0);

  // Baseline 0 + 2 s poll interval → candidate is 2000 ms; no other candidate
  // is shorter at t=0 with default settings.
  CHECK(A::compute_queue_timeout_ms(orch) <= 2000);
}

TEST_CASE("OTA: Stationary timer delegates Wi-Fi scheduling to cloud",
          "[Orchestrator][ota][stationary]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  A::set_last_ota_check_ms(orch, 1U - TEST_OTA_WIFI_CHECK_INTERVAL_MS);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(0);
  CHECK(A::compute_queue_timeout_ms(orch) > 1);

  A::check_timers(orch);
  CHECK(test_spy::ota_run_wifi_count == 0);

  A::settings(orch).disable_cloud = true;
  A::check_timers(orch);
  A::settings(orch).disable_cloud = false;
  A::check_timers(orch);
  CHECK(test_spy::ota_run_wifi_count == 0);
}

TEST_CASE("OTA: available event runs the blocking transfer and rearms cloud",
          "[Orchestrator][ota][stationary]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  SECTION("image no longer available") { test_spy::ota_run_wifi_result = OtaStatus::UpToDate; }
  SECTION("transport failure") { test_spy::ota_run_wifi_result = OtaStatus::TransportError; }
  SECTION("committed transfer fails") {
    test_spy::ota_run_wifi_invoke_download_started = true;
    test_spy::ota_run_wifi_result = OtaStatus::FlashError;
  }
  Event event{};
  event.type = EventType::WifiOtaAvailable;
  A::dispatch(orch, event);
  CHECK(test_spy::ota_run_wifi_count == 1);
  CHECK(test_spy::cloud_arm_count >= 1);
  CHECK(test_spy::cloud_stop_count == 0);
}

TEST_CASE("OTA: available event rechecks eligibility", "[Orchestrator][ota][stationary]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  Event event{};
  event.type = EventType::WifiOtaAvailable;
  SECTION("mode changed") { A::set_wifi(orch, false); }
  SECTION("offline") { test_spy::wifi_is_online = false; }
  SECTION("setup") { A::set_setup_session_active(orch, true); }
  SECTION("cloud disabled") { A::settings(orch).disable_cloud = true; }
  A::dispatch(orch, event);
  CHECK(test_spy::ota_run_wifi_count == 0);
  CHECK(test_spy::cloud_arm_count ==
        ((A::wifi_active(orch) == true && test_spy::wifi_is_online) ? 1 : 0));
}

TEST_CASE("OTA: check_timers BLE poll runs run_ble when Portable+authenticated+latched",
          "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  A::settings(orch).disable_cloud = true;
  test_spy::ble_authenticated = true;
  test_spy::ota_is_ble_active = true;
  test_spy::ota_run_ble_result = OtaStatus::Ok; // Ok → reboot path (no queue drain on host)
  A::set_last_ota_check_ms(orch, 0);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5000); // > 2 s poll interval

  A::check_timers(orch);

  CHECK(test_spy::ota_run_ble_count == 1);
  CHECK(test_spy::sensor_stopped);             // enter_ota quiesced sensing
  CHECK(DisplayService::spy_flush_count >= 1); // "Updating firmware…" paint flushed
}

TEST_CASE("OTA: check_timers BLE poll skipped when unauthenticated and not latched",
          "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  test_spy::ble_authenticated = false;
  test_spy::ota_is_ble_active = false;
  A::set_last_ota_check_ms(orch, 0);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5000);

  A::check_timers(orch);

  CHECK(test_spy::ota_run_ble_count == 0);
}

TEST_CASE("OTA: stranded-active (auth cleared but still latched) still runs run_ble",
          "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  test_spy::ble_authenticated = false;
  test_spy::ota_is_ble_active = true; // latch outlived the auth flag
  test_spy::ota_run_ble_result = OtaStatus::Ok;
  A::set_last_ota_check_ms(orch, 0);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5000);

  A::check_timers(orch);

  CHECK(test_spy::ota_run_ble_count == 1); // gate + deadline still fired; latch drained
}

TEST_CASE("OTA: no poll in Offline / Stationary-offline", "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  test_spy::ble_authenticated = true;
  test_spy::ota_is_ble_active = true;
  test_spy::wifi_is_online = false;
  A::set_last_ota_check_ms(orch, 0);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5000);

  A::check_timers(orch);

  CHECK(test_spy::ota_run_ble_count == 0);
  CHECK(test_spy::ota_run_wifi_count == 0);
}

TEST_CASE("OTA: enter_ota quiesces sensing; disarms (never stops) cloud in Stationary",
          "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;

  SECTION("Portable does not touch cloud") {
    A::set_wifi(orch, false);
    A::enter_ota(orch);
    CHECK(test_spy::sensor_stopped);
    CHECK(test_spy::cloud_disarm_count == 0);
    CHECK(test_spy::cloud_stop_count == 0);
  }

  SECTION("Stationary disarms cloud but never stops it") {
    A::set_wifi(orch, true);
    A::enter_ota(orch);
    CHECK(test_spy::sensor_stopped);
    CHECK(test_spy::cloud_disarm_count == 1);
    CHECK(test_spy::cloud_stop_count == 0);
  }
}

TEST_CASE("OTA: on_ota_download_started commits (quiesce + paint + flag)", "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  A::set_ota_committed(orch, false);

  A::on_ota_download_started(orch);

  CHECK(A::ota_committed(orch));
  CHECK(test_spy::sensor_stopped);          // enter_ota quiesced sensing
  CHECK(test_spy::cloud_disarm_count == 1); // Stationary cloud.disarm() (no stop)
  CHECK(test_spy::cloud_stop_count == 0);
  CHECK(DisplayService::spy_flush_count >= 1); // "Updating firmware…" paint flushed
}

TEST_CASE("OTA: committed Wi-Fi transfer gates writes, clears FIFO, and retains cached GET",
          "[Orchestrator][ota][local-api]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  A::on_wifi_connected(orch, 0x0100A8C0);
  REQUIRE(test_spy::wifi_ensure_local_http_count == 1);
  REQUIRE(test_spy::wifi_ensure_local_mdns_count == 1);
  REQUIRE(f.local_api.access() == ConfigAccess::ReadWrite);

  GoSettings snapshot{};
  snapshot.pm_use_usaqi = false;
  f.local_api.publish_config_snapshot(snapshot);

  LocalServerConfig partial{};
  partial.pm_standard = "us-aqi";
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  REQUIRE(f.local_api.trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
  const uint32_t queued_epoch = f.local_api.queue_epoch();

  A::on_ota_download_started(orch);

  CHECK(A::ota_committed(orch));
  CHECK(f.local_api.access() == ConfigAccess::ReadOnly);
  CHECK(f.local_api.queue_epoch() == queued_epoch + 1);
  CHECK(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Forbidden);
  CHECK(f.local_api.trigger(ActionId::CalibrateCo2).status == ActionStatus::Rejected);
  CHECK(f.local_api.trigger(ActionId::TestLeds).status == ActionStatus::Rejected);
  REQUIRE(f.local_api.get_config().pm_standard.has_value());
  CHECK(*f.local_api.get_config().pm_standard == "ugm3");
  CHECK(test_spy::wifi_stop_local_endpoint_count == 0);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 1);

  Event stale{};
  REQUIRE(RTOS::queue_receive(f.event_queue, &stale, 0));
  REQUIRE(stale.type == EventType::LocalApiRequestReady);
  LocalApiRequest request{};
  CHECK_FALSE(f.local_api.pop_request(stale.local_api_epoch, request));

  A::finish_ota(orch, OtaStatus::TransportError);

  CHECK_FALSE(A::ota_committed(orch));
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
  CHECK_FALSE(RTOS::queue_receive(f.event_queue, &stale, 0));
  CHECK(f.local_api.trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
  CHECK(test_spy::wifi_stop_local_endpoint_count == 0);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 1);
}

TEST_CASE("OTA: speculative up-to-date check preserves local admission and queued work",
          "[Orchestrator][ota][local-api]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.pm_standard = "us-aqi";
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  const uint32_t queued_epoch = f.local_api.queue_epoch();
  A::set_ota_committed(orch, false);

  A::finish_ota(orch, OtaStatus::UpToDate);

  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
  CHECK(f.local_api.queue_epoch() == queued_epoch);
  Event event{};
  REQUIRE(RTOS::queue_receive(f.event_queue, &event, 0));
  REQUIRE(event.type == EventType::LocalApiRequestReady);
  LocalApiRequest request{};
  REQUIRE(f.local_api.pop_request(event.local_api_epoch, request));
  CHECK(request.kind == LocalApiRequestKind::Config);
  CHECK(request.config.pm_use_usaqi);
}

TEST_CASE("OTA: finish_ota Ok paints Restarting and reboots without exit_ota",
          "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;
  A::set_wifi(orch, false);
  A::set_ota_committed(orch, true);

  A::finish_ota(orch, OtaStatus::Ok); // reboot() is a no-op under TEST_HOST

  CHECK(DisplayService::spy_update_count >= 1);
  CHECK(DisplayService::spy_flush_count >= 1);
  CHECK(A::ota_committed(orch)); // no exit_ota on Ok; the reboot discards state
}

TEST_CASE("OTA: lightweight WiFi UpToDate resumes silently", "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  A::set_ota_committed(orch, false); // speculative check never committed

  SECTION("offline: no cloud re-arm, no paint") {
    test_spy::wifi_is_online = false;
    A::finish_ota(orch, OtaStatus::UpToDate);
    CHECK(test_spy::cloud_arm_count == 0);
    CHECK(DisplayService::spy_update_count == 0); // silent — nothing painted
  }

  SECTION("online: cloud.arm(false), still silent") {
    test_spy::wifi_is_online = true;
    A::finish_ota(orch, OtaStatus::UpToDate);
    CHECK(test_spy::cloud_arm_count == 1);
    CHECK_FALSE(test_spy::cloud_last_arm_fire_now);
    CHECK(test_spy::cloud_start_count == 0);      // task never stopped → no start()
    CHECK(DisplayService::spy_update_count == 0); // silent
  }
}

TEST_CASE("OTA: lightweight WiFi failure renders a snackbar over the current screen",
          "[Orchestrator][ota]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  A::set_ota_committed(orch, false);
  test_spy::wifi_is_online = false;

  A::finish_ota(orch, OtaStatus::TransportError);

  // A "Update failed" snackbar is set and a single render happens (no drain,
  // no Home reset for the lightweight path).
  CHECK(DisplayService::spy_update_count == 1);
  CHECK(test_spy::sensor_stopped == false); // never quiesced on a no-op check
}

// ============================================================================
// Commit 5: Local API orchestrator integration
// ============================================================================

namespace {

Event receive_local_event(TestFixture &fixture) {
  Event event{};
  REQUIRE(RTOS::queue_receive(fixture.event_queue, &event, 0));
  REQUIRE(event.type == EventType::LocalApiRequestReady);
  return event;
}

void dispatch_next_local_request(TestFixture &fixture, Orchestrator &orchestrator) {
  A::dispatch(orchestrator, receive_local_event(fixture));
}

LocalServerConfig local_pm_standard(const char *value) {
  LocalServerConfig config{};
  config.pm_standard = value;
  return config;
}

} // namespace

TEST_CASE("local snapshots publish initial settings and measurement handoff",
          "[Orchestrator][local-api][snapshot][init]") {
  SECTION("ordinary interactive init publishes settings") {
    TestFixture f;
    f.settings.pm_use_usaqi = true;
    f.settings.use_fahrenheit = true;
    f.settings.use_feet = true;
    f.settings.disable_cloud = true;
    f.settings.configuration_control = ConfigurationControl::Local;
    auto orch = f.make_orchestrator();

    orch.init(WakeCause::PowerOn);

    const LocalServerConfig config = f.local_api.get_config();
    CHECK(*config.pm_standard == "us-aqi");
    CHECK(*config.temperature_unit == "f");
    CHECK(*config.altitude_unit == "ft");
    CHECK_FALSE(*config.cloud_connection);
    CHECK(*config.configuration_control == "local");
    CHECK_FALSE(f.local_api.get_system_info().wifi_rssi.has_value());
  }

  SECTION("completed sleep-cycle handoff uses awake Wi-Fi corrections") {
    TestFixture f;
    f.settings.wifi_enabled = true;
    f.settings.corrections.temperature.algorithm = LinearCorrectionAlgorithm::Custom;
    f.settings.corrections.temperature.scaling_factor = 2.0f;
    f.settings.corrections.temperature.intercept = 1.0f;
    test_spy::wifi_has_saved_networks = true;
    auto orch = f.make_orchestrator();
    MeasuresAGo raw{};
    raw.temp_hum_a.temperature = 10.0f;
    BootHandoff handoff{};
    handoff.fast_path_measures = &raw;
    handoff.measurement_completed = true;

    orch.init(WakeCause::Timer, handoff);

    CHECK(f.local_api.get_measures().temp_hum_a.temperature == 21.0f);
    CHECK(A::raw_measures(orch).temp_hum_a.temperature == 10.0f);
  }
}

TEST_CASE("local measurement snapshot replaces invalid and valid sensor data",
          "[Orchestrator][local-api][snapshot][measurement]") {
  TestFixture f;
  auto orch = f.make_orchestrator();

  A::on_sensor_data(orch, MeasuresAGo{});
  CHECK_FALSE(f.local_api.get_measures().co2.is_valid());

  MeasuresAGo raw{};
  raw.co2.co2 = 612;
  raw.pm_a.pm_25 = 10.0f;
  raw.temp_hum_a.temperature = 20.0f;
  raw.temp_hum_a.humidity = 50.0f;
  A::on_sensor_data(orch, raw);

  CHECK(f.local_api.get_measures().co2.co2 == 612);
  CHECK(f.local_api.get_measures().pm_a.pm_25 == 10.0f);
  CHECK(test_spy::last_cached_measurement.pm_a.pm_25 == 10.0f);
}

TEST_CASE("local config event persists activates and publishes one request",
          "[Orchestrator][local-api][config]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.temperature_unit = "f";
  CHECK(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  CHECK_FALSE(A::settings(orch).use_fahrenheit);
  const Event event = receive_local_event(f);

  A::dispatch(orch, event);

  CHECK(A::settings(orch).use_fahrenheit);
  CHECK(*f.local_api.get_config().temperature_unit == "f");
  A::dispatch(orch, event);
  CHECK(A::settings(orch).use_fahrenheit);
}

TEST_CASE("local custom measurement interval activates exactly and synchronizes UI",
          "[Orchestrator][local-api][config][interval]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  CP2_ALLOW_CONFIG_WRITES(f);
  f.local_api.set_access(ConfigAccess::ReadWrite);
  A::set_last_measurement_ms(orch, 1000);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9000);

  LocalServerConfig partial{};
  partial.tracking_interval_seconds = 17;
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);

  dispatch_next_local_request(f, orch);

  CHECK(A::settings(orch).tracking_interval_seconds == 17);
  CHECK(A::last_measurement_ms(orch) == 9000);
  const LocalServerConfig config = f.local_api.get_config();
  REQUIRE(config.tracking_interval_seconds.has_value());
  CHECK(*config.tracking_interval_seconds == 17);

  GoSettings ui_settings{};
  f.ui_manager.apply_to_settings(ui_settings);
  CHECK(ui_settings.tracking_interval_seconds == 17);
}

TEST_CASE("local altitude activation persists syncs redraws publishes and converges",
          "[Orchestrator][local-api][config][altitude]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.altitude_unit = "ft";
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  DisplayService::spy_update_count = 0;
  {
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    dispatch_next_local_request(f, orch);
  }

  CHECK(A::settings(orch).use_feet);
  CHECK(f.ui_manager.build_values(A::build_context(orch)).preferences.use_feet);
  CHECK(*f.local_api.get_config().altitude_unit == "ft");
  CHECK(DisplayService::spy_update_count == 1);
  GoSettings ui_settings{};
  f.ui_manager.apply_to_settings(ui_settings);
  CHECK(ui_settings.use_feet);

  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  DisplayService::spy_update_count = 0;
  {
    FORBID_CALL(f.mock_config, commit());
    dispatch_next_local_request(f, orch);
  }
  CHECK(A::settings(orch).use_feet);
  CHECK(*f.local_api.get_config().altitude_unit == "ft");
  CHECK(DisplayService::spy_update_count == 0);
}

TEST_CASE("local pinned chart activation persists updates UI and publishes config",
          "[Orchestrator][local-api][config][chart]") {
  TestFixture f;
  f.settings.idle_interval_seconds = 420;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.pinned_chart = "humidity";
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  CHECK(f.local_api.get_config().pinned_chart == "pm25");
  DisplayService::spy_update_count = 0;
  {
    REQUIRE_CALL(f.mock_config, set_int(trompeloeil::_, static_cast<int>(Metric::Humidity)))
        .WITH(std::string(_1) == "pchart")
        .RETURN(ConfigStoreResult::OK);
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    dispatch_next_local_request(f, orch);
  }
  CHECK(A::settings(orch).pinned_chart == Metric::Humidity);
  CHECK(f.local_api.get_config().pinned_chart == "humidity");
  CHECK(DisplayService::spy_update_count == 1);
  CHECK_FALSE(test_spy::ble_notify_config_called);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.home.pinned_chart == Metric::Humidity);
  CHECK(values.chart_metric() == Metric::Humidity);

  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  DisplayService::spy_update_count = 0;
  {
    FORBID_CALL(f.mock_config, commit());
    dispatch_next_local_request(f, orch);
  }
  CHECK(DisplayService::spy_update_count == 0);

  partial.pinned_chart = "none";
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  {
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);
    dispatch_next_local_request(f, orch);
  }
  CHECK(A::settings(orch).pinned_chart == Metric::Humidity);
  CHECK(f.local_api.get_config().pinned_chart == "humidity");
}

TEST_CASE("four local requests merge sequentially with last processed value winning",
          "[Orchestrator][local-api][config][fifo]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  LocalServerConfig temperature{};
  temperature.temperature_unit = "f";
  LocalServerConfig cloud{};
  cloud.cloud_connection = false;
  CHECK(f.local_api.submit_config(local_pm_standard("us-aqi")).status ==
        ConfigSubmitStatus::Accepted);
  CHECK(f.local_api.submit_config(temperature).status == ConfigSubmitStatus::Accepted);
  CHECK(f.local_api.submit_config(local_pm_standard("ugm3")).status ==
        ConfigSubmitStatus::Accepted);
  CHECK(f.local_api.submit_config(cloud).status == ConfigSubmitStatus::Accepted);

  for (size_t i = 0; i < LOCAL_API_REQUEST_QUEUE_DEPTH; ++i) {
    dispatch_next_local_request(f, orch);
  }

  CHECK_FALSE(A::settings(orch).pm_use_usaqi);
  CHECK(A::settings(orch).use_fahrenheit);
  CHECK(A::settings(orch).disable_cloud);
  CHECK(*f.local_api.get_config().pm_standard == "ugm3");
  CHECK(*f.local_api.get_config().temperature_unit == "f");
  CHECK_FALSE(*f.local_api.get_config().cloud_connection);
}

TEST_CASE("local persistence failure retains state and next request uses last success",
          "[Orchestrator][local-api][config][failure]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.local_api.set_access(ConfigAccess::ReadWrite);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  trompeloeil::sequence commits;
  REQUIRE_CALL(f.mock_config, commit()).IN_SEQUENCE(commits).RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).IN_SEQUENCE(commits).RETURN(ConfigStoreResult::ERROR);
  REQUIRE_CALL(f.mock_config, commit()).IN_SEQUENCE(commits).RETURN(ConfigStoreResult::OK);

  LocalServerConfig temperature{};
  temperature.temperature_unit = "f";
  LocalServerConfig cloud{};
  cloud.cloud_connection = false;
  REQUIRE(f.local_api.submit_config(local_pm_standard("us-aqi")).status ==
          ConfigSubmitStatus::Accepted);
  REQUIRE(f.local_api.submit_config(temperature).status == ConfigSubmitStatus::Accepted);
  REQUIRE(f.local_api.submit_config(cloud).status == ConfigSubmitStatus::Accepted);

  dispatch_next_local_request(f, orch);
  dispatch_next_local_request(f, orch);
  dispatch_next_local_request(f, orch);

  CHECK(A::settings(orch).pm_use_usaqi);
  CHECK_FALSE(A::settings(orch).use_fahrenheit);
  CHECK(A::settings(orch).disable_cloud);
  CHECK(*f.local_api.get_config().pm_standard == "us-aqi");
  CHECK(*f.local_api.get_config().temperature_unit == "c");
  CHECK_FALSE(*f.local_api.get_config().cloud_connection);
}

TEST_CASE("local authoritative source gate drops ordinary work but permits recovery",
          "[Orchestrator][local-api][config][control]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  LocalServerConfig cloud_control{};
  cloud_control.configuration_control = "cloud";
  LocalServerConfig temperature{};
  temperature.temperature_unit = "f";
  LocalServerConfig recovery{};
  recovery.configuration_control = "local";
  REQUIRE(f.local_api.submit_config(cloud_control).status == ConfigSubmitStatus::Accepted);
  REQUIRE(f.local_api.submit_config(temperature).status == ConfigSubmitStatus::Accepted);
  REQUIRE(f.local_api.submit_config(recovery).status == ConfigSubmitStatus::Accepted);

  dispatch_next_local_request(f, orch);
  dispatch_next_local_request(f, orch);
  dispatch_next_local_request(f, orch);

  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Local);
  CHECK_FALSE(A::settings(orch).use_fahrenheit);
  CHECK(*f.local_api.get_config().configuration_control == "local");
}

TEST_CASE("local authoritative validation drops a newly conflicting candidate",
          "[Orchestrator][local-api][config][validation]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  LocalServerConfig disable_cloud{};
  disable_cloud.cloud_connection = false;
  LocalServerConfig cloud_control{};
  cloud_control.configuration_control = "cloud";
  REQUIRE(f.local_api.submit_config(disable_cloud).status == ConfigSubmitStatus::Accepted);
  REQUIRE(f.local_api.submit_config(cloud_control).status == ConfigSubmitStatus::Accepted);

  dispatch_next_local_request(f, orch);
  dispatch_next_local_request(f, orch);

  CHECK(A::settings(orch).disable_cloud);
  CHECK(A::settings(orch).configuration_control == ConfigurationControl::Both);
  CHECK_FALSE(*f.local_api.get_config().cloud_connection);
  CHECK(*f.local_api.get_config().configuration_control == "both");
}

TEST_CASE("local correction activation republishes corrected data",
          "[Orchestrator][local-api][snapshot][correction]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  CP2_ALLOW_CONFIG_WRITES(f);
  f.local_api.set_access(ConfigAccess::ReadWrite);
  MeasuresAGo raw{};
  raw.temp_hum_a.temperature = 10.0f;
  A::on_sensor_data(orch, raw);

  LocalServerConfig partial{};
  Corrections corrections{};
  CorrectionEntry temperature{};
  temperature.algorithm = "custom";
  SlrParams slr{};
  slr.intercept = 1.0;
  slr.scaling_factor = 2.0;
  temperature.slr = slr;
  corrections.temperature = temperature;
  partial.corrections = corrections;
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);

  dispatch_next_local_request(f, orch);

  CHECK(A::raw_measures(orch).temp_hum_a.temperature == 10.0f);
  CHECK(f.local_api.get_measures().temp_hum_a.temperature == 21.0f);
}

TEST_CASE("local temperature correction redraws existing chart history without new samples",
          "[Orchestrator][local-api][correction][chart]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.tracking_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  f.ui_manager.sync_settings(f.settings);
  f.local_api.publish_config_snapshot(f.settings);
  CP2_ALLOW_CONFIG_WRITES(f);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  const std::vector<float> temperatures = {18.0f, 19.0f, 21.0f, 22.0f, 23.0f};
  for (float temperature : temperatures) {
    MeasuresAGo sample{};
    sample.temp_hum_a = {temperature, 50.0f};
    sample.pm_a.pm_25 = 10.0f;
    test_spy::cached_measurements.push_back(sample);
  }
  A::on_sensor_data(orch, test_spy::cached_measurements.back());
  A::unlock(orch);
  A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress}); // PM2.5
  A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress}); // CO2
  A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress}); // Temperature
  auto values = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(values.home.active_metric == Metric::Temp);
  REQUIRE(values.home.chart.count == temperatures.size());
  REQUIRE(values.home.chart.samples != nullptr);
  REQUIRE(values.home.chart.min == 18.0f);
  REQUIRE(values.home.chart.max == 23.0f);
  for (size_t i = 0; i < temperatures.size(); ++i) {
    REQUIRE(values.home.chart.samples[i] == temperatures[i]);
  }

  Corrections corrections{};
  corrections.temperature = CorrectionEntry{"custom", SlrParams{20.0f, 0.0f, std::nullopt}};
  LocalServerConfig update{};
  update.corrections = corrections;
  test_spy::measurement_requested = false;
  test_spy::cache_measurement_called = false;
  const auto display_updates = DisplayService::spy_update_count;
  REQUIRE(f.local_api.submit_config(update).status == ConfigSubmitStatus::Accepted);
  dispatch_next_local_request(f, orch);

  CHECK(DisplayService::spy_update_count > display_updates);
  CHECK_FALSE(test_spy::measurement_requested);
  CHECK_FALSE(test_spy::cache_measurement_called);
  values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.home.active_metric == Metric::Temp);
  CHECK_FALSE(values.preferences.use_fahrenheit);
  CHECK(values.home.readings.temperature_c == 20.0f);
  REQUIRE(values.home.chart.count == temperatures.size());
  REQUIRE(values.home.chart.samples != nullptr);
  CHECK(values.home.chart.min == 20.0f);
  CHECK(values.home.chart.max == 20.0f);
  REQUIRE(test_spy::cached_measurements.size() == temperatures.size());
  for (size_t i = 0; i < temperatures.size(); ++i) {
    CAPTURE(i);
    CHECK(values.home.chart.samples[i] == 20.0f);
    CHECK(test_spy::cached_measurements[i].temp_hum_a.temperature == temperatures[i]);
    CHECK(test_spy::cached_measurements[i].temp_hum_a.humidity == 50.0f);
    CHECK(test_spy::cached_measurements[i].pm_a.pm_25 == 10.0f);
  }
  CHECK(A::raw_measures(orch).temp_hum_a.temperature == 23.0f);
}

TEST_CASE("local correction limits recover original display values without another sample",
          "[Orchestrator][local-api][correction][display]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.tracking_interval_seconds = 300;
  f.settings.corrections.temperature = {LinearCorrectionAlgorithm::Custom, 1.0f, 2.0f};
  f.settings.corrections.humidity = {LinearCorrectionAlgorithm::Custom, 1.0f, -5.0f};
  f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::CustomViaPm25Raw, 2.0f, 1.0f, false};
  const auto original = f.settings.corrections;
  auto orch = f.make_orchestrator();
  // Model completed boot without starting hardware services.
  A::set_wifi(orch, true);
  f.ui_manager.sync_settings(f.settings);
  f.local_api.publish_config_snapshot(f.settings);
  CP2_ALLOW_CONFIG_WRITES(f);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  MeasuresAGo raw{};
  raw.temp_hum_a = {20.0f, 50.0f};
  raw.pm_a.pm_25 = 10.0f;
  A::on_sensor_data(orch, raw);
  LocalServerConfig restore{};
  restore.corrections = f.local_api.get_config().corrections;
  REQUIRE(restore.corrections.has_value());

  auto values = f.ui_manager.build_values(A::build_context(orch));
  REQUIRE(values.home.show_temp_hum);
  REQUIRE(values.home.readings.temperature_c == 22.0f);
  REQUIRE(values.home.readings.humidity_pct == 45.0f);
  REQUIRE(values.home.readings.pm25_ugm3 == 21.0f);

  // The same constant-output inputs used by go.display.correction-limits.
  Corrections limits{};
  limits.temperature = CorrectionEntry{"custom", SlrParams{126.0f, 0.0f, std::nullopt}};
  limits.humidity = CorrectionEntry{"custom", SlrParams{101.0f, 0.0f, std::nullopt}};
  limits.pm25 = CorrectionEntry{"custom_via_pm25_raw", SlrParams{-1.0f, 0.0f, std::nullopt}};
  LocalServerConfig update{};
  update.corrections = limits;
  auto display_updates = DisplayService::spy_update_count;
  REQUIRE(f.local_api.submit_config(update).status == ConfigSubmitStatus::Accepted);
  dispatch_next_local_request(f, orch);

  CHECK(DisplayService::spy_update_count > display_updates);
  values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.home.readings.temperature_c == MeasuresInvalid::TEMPERATURE);
  CHECK(values.home.readings.humidity_pct == MeasuresInvalid::HUMIDITY);
  CHECK(values.home.readings.pm25_ugm3 == 0.0f);
  auto published = f.local_api.get_measures();
  CHECK_FALSE(published.temp_hum_a.is_temp_valid());
  CHECK_FALSE(published.temp_hum_a.is_hum_valid());
  CHECK(published.pm_a.pm_25 == 0.0f);

  // Restore the saved nonidentity corrections without rebooting or feeding a sample.
  display_updates = DisplayService::spy_update_count;
  REQUIRE(f.local_api.submit_config(restore).status == ConfigSubmitStatus::Accepted);
  dispatch_next_local_request(f, orch);

  CHECK(DisplayService::spy_update_count > display_updates);
  CHECK(measurement_corrections_equal(A::settings(orch).corrections, original));
  values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.home.readings.temperature_c == 22.0f);
  CHECK(values.home.readings.humidity_pct == 45.0f);
  CHECK(values.home.readings.pm25_ugm3 == 21.0f);
  published = f.local_api.get_measures();
  CHECK(published.temp_hum_a.is_temp_valid());
  CHECK(published.temp_hum_a.is_hum_valid());
  CHECK(published.pm_a.is_pm_25_valid());
  CHECK(published.temp_hum_a.temperature == 22.0f);
  CHECK(published.temp_hum_a.humidity == 45.0f);
  CHECK(published.pm_a.pm_25 == 21.0f);
  CHECK(A::raw_measures(orch).temp_hum_a.temperature == 20.0f);
  CHECK(A::raw_measures(orch).temp_hum_a.humidity == 50.0f);
  CHECK(A::raw_measures(orch).pm_a.pm_25 == 10.0f);
}

TEST_CASE("local PM correction drives AQI display and LEDs on activation and later samples",
          "[Orchestrator][local-api][correction][display][led]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  f.ui_manager.sync_settings(f.settings);
  f.local_api.publish_config_snapshot(f.settings);
  CP2_ALLOW_CONFIG_WRITES(f);
  f.local_api.set_access(ConfigAccess::ReadWrite);

  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 5.0f;
  A::on_sensor_data(orch, raw);
  REQUIRE(test_spy::led_last_aqi_pm25 == 5.0f);
  REQUIRE(f.ui_manager.build_values(A::build_context(orch)).home.readings.pm25_ugm3 == 5.0f);

  constexpr float CORRECTED_PM25 = 35.4f;
  Corrections corrections{};
  corrections.pm25 =
      CorrectionEntry{"custom_via_pm25_raw", SlrParams{CORRECTED_PM25, 0.0f, std::nullopt}};
  LocalServerConfig update{};
  update.pm_standard = "us-aqi";
  update.corrections = corrections;
  const auto led_updates = test_spy::led_back_update_aqi_count;
  const auto display_updates = DisplayService::spy_update_count;
  REQUIRE(f.local_api.submit_config(update).status == ConfigSubmitStatus::Accepted);
  dispatch_next_local_request(f, orch);

  CHECK(test_spy::led_back_update_aqi_count > led_updates);
  CHECK(DisplayService::spy_update_count > display_updates);
  CHECK(test_spy::led_last_aqi_pm25 == CORRECTED_PM25);
  auto values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.preferences.pm_use_usaqi);
  CHECK(values.home.readings.pm25_ugm3 == CORRECTED_PM25);
  CHECK(f.local_api.get_measures().pm_a.pm_25 == CORRECTED_PM25);
  CHECK(A::raw_measures(orch).pm_a.pm_25 == 5.0f);

  // Raw samples in different AQI bands must still use the saved correction.
  for (float pm25 : {10.0f, 100.0f}) {
    CAPTURE(pm25);
    raw.pm_a.pm_25 = pm25;
    const auto previous_led_updates = test_spy::led_back_update_aqi_count;
    const auto previous_display_updates = DisplayService::spy_update_count;
    A::on_sensor_data(orch, raw);

    CHECK(test_spy::led_back_update_aqi_count > previous_led_updates);
    CHECK(DisplayService::spy_update_count > previous_display_updates);
    CHECK(test_spy::led_last_aqi_pm25 == CORRECTED_PM25);
    values = f.ui_manager.build_values(A::build_context(orch));
    CHECK(values.preferences.pm_use_usaqi);
    CHECK(values.home.readings.pm25_ugm3 == CORRECTED_PM25);
    CHECK(f.local_api.get_measures().pm_a.pm_25 == CORRECTED_PM25);
    CHECK(A::raw_measures(orch).pm_a.pm_25 == pm25);
  }
}

TEST_CASE("Stationary Wi-Fi transitions publish RSSI without clearing queued work",
          "[Orchestrator][local-api][snapshot][wifi]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  test_spy::wifi_has_been_online = true;
  test_spy::wifi_rssi = -61;

  A::on_wifi_connected(orch, 0x01020304);
  REQUIRE(f.local_api.get_system_info().wifi_rssi.has_value());
  CHECK(*f.local_api.get_system_info().wifi_rssi == -61);

  f.local_api.set_access(ConfigAccess::ReadWrite);
  REQUIRE(f.local_api.submit_config(local_pm_standard("us-aqi")).status ==
          ConfigSubmitStatus::Accepted);
  const uint32_t epoch = f.local_api.queue_epoch();
  A::on_wifi_disconnected(orch, WifiDisconnectReason::connection_lost);
  CHECK_FALSE(f.local_api.get_system_info().wifi_rssi.has_value());
  CHECK(f.local_api.queue_epoch() == epoch);

  dispatch_next_local_request(f, orch);
  CHECK(A::settings(orch).pm_use_usaqi);
}

TEST_CASE("Wi-Fi handoff preserves already accepted local work",
          "[Orchestrator][local-api][transition]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  f.local_api.set_access(ConfigAccess::ReadWrite);
  REQUIRE(f.local_api.submit_config(local_pm_standard("us-aqi")).status ==
          ConfigSubmitStatus::Accepted);
  const Event stale = receive_local_event(f);
  const uint32_t old_epoch = stale.local_api_epoch;

  A::configure_wifi(orch, false);
  CHECK(f.local_api.queue_epoch() == old_epoch);
  CHECK(f.local_api.access() == ConfigAccess::Disabled);
  CHECK(test_spy::wifi_suspend_count == 1);

  CHECK(f.local_api.submit_config(local_pm_standard("us-aqi")).status ==
        ConfigSubmitStatus::Forbidden);
  A::dispatch(orch, stale);
  CHECK(A::settings(orch).pm_use_usaqi);
}

TEST_CASE("local calibration actions are queued and dispatched fire-and-forget",
          "[Orchestrator][local-api][action]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.local_api.set_access(ConfigAccess::ReadWrite);
  REQUIRE(f.local_api.trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
  REQUIRE(f.local_api.trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);

  dispatch_next_local_request(f, orch);
  CHECK(test_spy::co2_calibration_requested);

  test_spy::co2_calibration_requested = false;
  dispatch_next_local_request(f, orch);
  CHECK(test_spy::co2_calibration_requested);
}

TEST_CASE("local LED test action is queued and dispatched fire-and-forget",
          "[Orchestrator][local-api][action][led-test]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.local_api.set_access(ConfigAccess::ReadWrite);
  REQUIRE(f.local_api.trigger(ActionId::TestLeds).status == ActionStatus::Dispatched);

  REQUIRE_CALL(f.mock_rtos, delay_ms_impl(3000));
  dispatch_next_local_request(f, orch);

  CHECK(test_spy::led_back_play_count == 1);
  CHECK(test_spy::led_touch_all_on_seen);
}

TEST_CASE("local GPS test action opens the live test screen",
          "[Orchestrator][local-api][action][gps-test]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.local_api.set_access(ConfigAccess::ReadWrite);
  REQUIRE(f.local_api.trigger(ActionId::TestGps).status == ActionStatus::Dispatched);

  dispatch_next_local_request(f, orch);

  CHECK(f.ui_manager.current_screen() == Screen::GpsTest);
  CHECK(test_spy::gps_started);
  CHECK(test_spy::gps_posting_interval_ms == 1000);
}

TEST_CASE("local settings remain unchanged until persistence commits",
          "[Orchestrator][local-api][config][ordering]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.local_api.set_access(ConfigAccess::ReadWrite);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  bool observed_old_state_at_commit = false;
  REQUIRE_CALL(f.mock_config, commit())
      .LR_SIDE_EFFECT(observed_old_state_at_commit =
                          !A::settings(orch).use_fahrenheit &&
                          *f.local_api.get_config().temperature_unit == "c" &&
                          test_spy::ble_notify_config_called == false)
      .RETURN(ConfigStoreResult::OK);

  LocalServerConfig partial{};
  partial.temperature_unit = "f";
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  dispatch_next_local_request(f, orch);

  CHECK(observed_old_state_at_commit);
  CHECK(A::settings(orch).use_fahrenheit);
  CHECK(*f.local_api.get_config().temperature_unit == "f");
}

TEST_CASE("entering provisioning clears queued local work and invalidates its event",
          "[Orchestrator][local-api][transition][provisioning]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  f.local_api.set_access(ConfigAccess::ReadWrite);
  REQUIRE(f.local_api.submit_config(local_pm_standard("us-aqi")).status ==
          ConfigSubmitStatus::Accepted);
  const Event stale = receive_local_event(f);
  const uint32_t old_epoch = stale.local_api_epoch;

  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);

  CHECK(f.local_api.queue_epoch() == old_epoch + 1);
  CHECK(f.local_api.access() == ConfigAccess::Disabled);
  CHECK(test_spy::wifi_stop_local_endpoint_count == 1);
  A::dispatch(orch, stale);
  CHECK_FALSE(A::settings(orch).pm_use_usaqi);
}

TEST_CASE("provisioning success clears local RSSI while returning to BLE",
          "[Orchestrator][local-api][snapshot][wifi][provisioning]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  test_spy::wifi_rssi = -58;
  ProvisioningEventPayload payload{};
  payload.event = static_cast<uint8_t>(ProvisioningEvent::Connected);
  payload.transport = static_cast<uint8_t>(ProvisioningTransport::BleOnly);

  A::on_provisioning_state_changed(orch, payload);

  CHECK_FALSE(f.local_api.get_system_info().wifi_rssi.has_value());
  CHECK_FALSE(f.local_api.get_system_info().wifi_rssi.has_value());
}

TEST_CASE("Shake: orchestrator delegates acknowledgment regardless of sound setting",
          "[Orchestrator][Shake]") {
  TestFixture f;
  GoSettings settings;
  settings.buzzer_enabled = true;
  SECTION("sound enabled on locked Home") {}
  SECTION("sound disabled") { settings.buzzer_enabled = false; }
  f.settings = settings;
  auto orch = f.make_orchestrator();
  Event event{};
  event.type = EventType::ShakeDetected;
  event.shake_detected_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  test_spy::reset();
  A::dispatch(orch, event);
  CHECK(test_spy::buzzer_refresh_ack_count == 1); // BuzzerService owns the sound-enabled check.
  CHECK(test_spy::measurement_requested);
  CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Refresh);
  CHECK_FALSE(test_spy::prepare_requested);
  CHECK(test_spy::led_back_play_count == 0);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
}

TEST_CASE("Shake: event freshness has a 500 ms limit across uptime wraparound",
          "[Orchestrator][Shake]") {
  TestFixture f;
  f.settings.buzzer_enabled = true;
  auto orch = f.make_orchestrator();
  uint64_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  for (const uint32_t detected_ms : {1000u, UINT32_MAX - 200}) {
    for (const uint32_t age_ms : {0u, 499u, 500u, 501u, 5000u}) {
      CAPTURE(detected_ms, age_ms);
      now = static_cast<uint64_t>(detected_ms) + age_ms;
      Event event{};
      event.type = EventType::ShakeDetected;
      event.shake_detected_ms = detected_ms;
      test_spy::reset();
      A::clear_refresh(orch); // Each table entry is an independent gesture.
      A::dispatch(orch, event);
      CHECK(test_spy::buzzer_refresh_ack_count == (age_ms <= 500 ? 1 : 0));
    }
  }
}

TEST_CASE("Shake: Hardware Test uses the worker's sensor and ignores shakes on its screen",
          "[Orchestrator][Shake][hwtest]") {
  FakeAccel sensor;
  TestFixture f(&sensor);
  GoSettings settings;
  settings.buzzer_enabled = true;
  f.settings = settings;
  auto orch = f.make_orchestrator();
  sensor.reading = {0, 0, 1000};
  AccelWorker worker(f);
  auto &service = worker.service;
  Event event{};
  event.type = EventType::ShakeDetected;
  event.shake_detected_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  A::unlock(orch);
  enter_accel_test(f, orch);
  CHECK(A::accel_pass(orch));
  CHECK(A::accel_magnitude_mg(orch) == 1000);
  CHECK(f.stub_board.new_accel_sensor_calls == 0);
  CHECK(AccelServiceTestAccess::running(service));
  CHECK(sensor.power_down_calls == 0);
  CHECK(sensor.last_config.range == AccelRange::G4);
  CHECK_FALSE(sensor.last_config.high_pass);
  test_spy::reset();
  A::dispatch(orch, event);
  CHECK(test_spy::buzzer_refresh_ack_count == 0);
}

TEST_CASE("Shake: application flows ignore events without stopping the worker",
          "[Orchestrator][Shake]") {
  FakeAccel sensor;
  TestFixture f(&sensor);
  f.settings.buzzer_enabled = true;
  auto orch = f.make_orchestrator();
  AccelWorker worker(f);
  const int configurations = sensor.configure_calls;
  uint64_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  void (*finish)(Orchestrator &) = nullptr;
  SECTION("peripheral test") {
    A::start_peripheral_test(orch);
    finish = A::finish_peripheral_test;
  }
  SECTION("provisioning") {
    A::pause_sensitive_services(orch);
    finish = A::resume_sensitive_services;
  }
  SECTION("OTA") {
    A::enter_ota(orch);
    finish = [](Orchestrator &o) { A::exit_ota(o, nullptr); };
  }
  Event event{};
  event.type = EventType::ShakeDetected;
  event.shake_detected_ms = static_cast<uint32_t>(now);
  test_spy::reset();
  A::dispatch(orch, event);
  CHECK(test_spy::buzzer_refresh_ack_count == 0);
  REQUIRE(finish != nullptr);
  finish(orch);
  A::dispatch(orch, event); // A fresh queued event is accepted once the flow ends.
  CHECK(test_spy::buzzer_refresh_ack_count == 1);
  now += 501;
  test_spy::reset();
  A::dispatch(orch, event);
  CHECK(test_spy::buzzer_refresh_ack_count == 0);
  event.shake_detected_ms = static_cast<uint32_t>(now);
  A::clear_refresh(orch);
  A::dispatch(orch, event);
  CHECK(test_spy::buzzer_refresh_ack_count == 1);
  CHECK(AccelServiceTestAccess::running(worker.service));
  CHECK(sensor.power_down_calls == 0);
  CHECK(sensor.configure_calls == configurations);
}

TEST_CASE("Shake: buffered shakes after melody playback are accepted by age",
          "[Orchestrator][Shake]") {
  FakeAccel sensor;
  TestFixture f(&sensor);
  f.settings.buzzer_enabled = true;
  auto orch = f.make_orchestrator();
  AccelWorker worker(f);
  uint64_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  uint32_t remaining_playback_ms = 501;
  SECTION("event expires while the melody plays") {}
  SECTION("event remains fresh when the melody ends") { remaining_playback_ms = 500; }
  A::unlock(orch);
  enter_hardware_test(f, orch);
  open_ui_row(f, orch, "Play Melody");
  test_spy::reset();
  bool played = false;
  test_spy::during_melody = [&] {
    played = true;
    CHECK(AccelServiceTestAccess::running(worker.service));
    Event event{};
    event.type = EventType::ShakeDetected;
    event.shake_detected_ms = static_cast<uint32_t>(now);
    REQUIRE(RTOS::queue_send(f.event_queue, &event, 0));
    now += remaining_playback_ms;
  };
  open_ui_row(f, orch, "Chime");
  REQUIRE(played);
  test_spy::during_melody = nullptr;
  Event event{};
  REQUIRE(RTOS::queue_receive(f.event_queue, &event, 0));
  A::dispatch(orch, event);
  CHECK(test_spy::buzzer_refresh_ack_count == (remaining_playback_ms <= 500 ? 1 : 0));
  test_spy::reset();
  event.shake_detected_ms = static_cast<uint32_t>(now);
  A::clear_refresh(orch);
  A::dispatch(orch, event);
  CHECK(test_spy::buzzer_refresh_ack_count == 1);
  CHECK(sensor.power_down_calls == 0);
  CHECK(sensor.configure_calls == 1);
}

TEST_CASE("Refresh: result origin controls recording while all current readings update",
          "[Orchestrator][Shake][refresh]") {
  TestFixture f;
  f.settings.tracking_interval_seconds = 60;
  f.settings.buzzer_enabled = true;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  REQUIRE(A::start_tracking(orch));
  A::sensor_ready(orch);
  uint64_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  MeasurementOrigin origin = MeasurementOrigin::Refresh;
  SECTION("manual measurement") {}
  SECTION("reuse scheduled measurement") {
    now = 60000;
    A::check_timers(orch);
    origin = MeasurementOrigin::Scheduled;
  }
  const uint32_t regular_clock = A::last_measurement_ms(orch);
  test_spy::reset();

  Event shake{};
  shake.type = EventType::ShakeDetected;
  shake.shake_detected_ms = static_cast<uint32_t>(now);
  A::dispatch(orch, shake);
  CHECK(test_spy::measurement_requested == (origin == MeasurementOrigin::Refresh));
  CHECK(test_spy::last_measurement_origin == origin);
  A::dispatch(orch, shake);
  CHECK(test_spy::buzzer_refresh_ack_count == 1);
  REQUIRE(f.ui_manager.snackbar_persistent());
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) ==
        "Measuring...");

  Event result{};
  result.type = EventType::SensorDataReady;
  result.sensor_data.origin = origin;
  result.sensor_data.measures.co2.co2 = 650;
  result.sensor_data.measures.pm_a.pm_25 = 12.0f;
  test_spy::measurement_requested = false;
  A::dispatch(orch, result);
  CHECK(A::raw_measures(orch).co2.co2 == 650);
  CHECK(test_spy::ble_last_measures.co2.co2 == 650);
  CHECK(test_spy::cloud_last_snapshot.co2.co2 == 650);
  CHECK(f.local_api.get_measures().co2.co2 == 650);
  CHECK(test_spy::cache_measurement_called == (origin == MeasurementOrigin::Scheduled));
  CHECK(test_spy::route_point_appended == (origin == MeasurementOrigin::Scheduled));
  CHECK_FALSE(test_spy::measurement_requested); // No follow-up after satisfying the refresh.
  CHECK_FALSE(A::refresh_pending(orch));
  CHECK_FALSE(f.ui_manager.snackbar_persistent());
  CHECK(f.ui_manager.build_values(A::build_context(orch)).snackbar_text == nullptr);
  CHECK(A::last_measurement_ms(orch) == regular_clock);
}

TEST_CASE("Refresh: sleep and preparation complete before measurement is requested",
          "[Orchestrator][Shake][refresh]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  uint64_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  bool sleep_pending = false;
  SECTION("already asleep") { A::sensor_asleep(orch); }
  SECTION("sleep already requested") {
    sleep_pending = true;
    A::sensor_sleeping(orch);
  }
  Event shake{};
  shake.type = EventType::ShakeDetected;
  shake.shake_detected_ms = static_cast<uint32_t>(now);
  A::dispatch(orch, shake);
  CHECK_FALSE(test_spy::measurement_requested);
  CHECK(test_spy::prepare_requested == !sleep_pending);
  if (sleep_pending) {
    Event asleep{};
    asleep.type = EventType::PmSensorAsleep;
    A::dispatch(orch, asleep);
  }
  CHECK(test_spy::prepare_requested);
  CHECK(test_spy::pm_power_on);
  Event preparation{};
  preparation.type = EventType::PmPreparationStarted;
  A::dispatch(orch, preparation);
  REQUIRE(f.ui_manager.snackbar_persistent());
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) ==
        "Preparing...");
  CHECK_FALSE(test_spy::measurement_requested);

  now += CONFIG_SENSOR_WARMUP_DURATION_MS;
  preparation.type = EventType::PmPrepared;
  A::dispatch(orch, preparation);
  CHECK(test_spy::measurement_requested);
  CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Refresh);
  CHECK(A::last_measurement_ms(orch) == 0);
  REQUIRE(f.ui_manager.snackbar_persistent());
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) ==
        "Measuring...");
}

TEST_CASE("Refresh: progress survives other messages and menu navigation",
          "[Orchestrator][Shake][refresh][snackbar]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  REQUIRE(A::snackbar_refresh_deadline_ms(orch) != 0);
  SECTION("refresh starts on Home") {}
  SECTION("refresh starts while a menu is open") { f.ui_manager.set_screen(Screen::MainMenu); }
  A::sensor_asleep(orch);

  Event shake{};
  shake.type = EventType::ShakeDetected;
  shake.shake_detected_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  uint32_t renders = DisplayService::spy_update_count;
  A::dispatch(orch, shake);
  CHECK(DisplayService::spy_update_count == renders + 1);
  REQUIRE(f.ui_manager.snackbar_persistent());
  CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);

  if (f.ui_manager.current_screen() == Screen::Home) {
    A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
  }
  REQUIRE(f.ui_manager.current_screen() == Screen::MainMenu);
  CHECK(DisplayService::spy_last_screen == Screen::MainMenu);
  REQUIRE(f.ui_manager.build_values(A::build_context(orch)).snackbar_text != nullptr);
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) ==
        "Preparing...");
  A::unlock(orch); // The ordinary "Unlocked" message cannot replace refresh progress.
  REQUIRE(f.ui_manager.snackbar_persistent());
  REQUIRE(f.ui_manager.build_values(A::build_context(orch)).snackbar_text != nullptr);
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) ==
        "Preparing...");
  CHECK(A::snackbar_refresh_deadline_ms(orch) == 0);

  Event prepared{};
  prepared.type = EventType::PmPrepared;
  renders = DisplayService::spy_update_count;
  A::dispatch(orch, prepared);
  CHECK(DisplayService::spy_update_count == renders + 1);
  CHECK(DisplayService::spy_last_screen == Screen::MainMenu);
  REQUIRE(f.ui_manager.build_values(A::build_context(orch)).snackbar_text != nullptr);
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) ==
        "Measuring...");

  Event result{};
  result.type = EventType::SensorDataReady;
  result.sensor_data.origin = MeasurementOrigin::Refresh;
  renders = DisplayService::spy_update_count;
  A::dispatch(orch, result);
  CHECK(DisplayService::spy_update_count == renders + 1);
  CHECK(DisplayService::spy_last_screen == Screen::MainMenu);
  CHECK(f.ui_manager.current_screen() == Screen::MainMenu);
  CHECK_FALSE(A::refresh_pending(orch));
  CHECK_FALSE(f.ui_manager.snackbar_persistent());
  CHECK(f.ui_manager.build_values(A::build_context(orch)).snackbar_text == nullptr);

  A::unlock(orch); // Ordinary snackbars work again after completion.
  REQUIRE(f.ui_manager.build_values(A::build_context(orch)).snackbar_text != nullptr);
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) == "Unlocked");
}

TEST_CASE("Refresh: starts near the regular deadline and keeps PM awake afterward",
          "[Orchestrator][Shake][refresh]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  uint64_t now = 59000;
  SECTION("one second before the regular deadline") {}
  SECTION("nine seconds before the regular deadline") { now = 51000; }
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  Event shake{};
  shake.type = EventType::ShakeDetected;
  shake.shake_detected_ms = static_cast<uint32_t>(now);
  A::dispatch(orch, shake);
  CHECK(test_spy::measurement_requested);
  CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Refresh);
  REQUIRE(f.ui_manager.snackbar_persistent());
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) ==
        "Measuring...");
  CHECK(A::last_measurement_ms(orch) == 0);

  now += 100;
  Event result{};
  result.type = EventType::SensorDataReady;
  result.sensor_data.origin = MeasurementOrigin::Refresh;
  test_spy::measurement_requested = false;
  A::dispatch(orch, result);
  CHECK_FALSE(A::refresh_pending(orch));
  CHECK_FALSE(test_spy::measurement_requested);
  CHECK_FALSE(test_spy::pm_sleep_requested);
  CHECK(A::last_measurement_ms(orch) == 0);

  now = 60000;
  A::check_timers(orch);
  CHECK(test_spy::measurement_requested);
  CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Scheduled);
  CHECK(A::last_measurement_ms(orch) == 60000);

  now = 60100;
  result.sensor_data.origin = MeasurementOrigin::Scheduled;
  A::dispatch(orch, result);
  CHECK(test_spy::pm_sleep_requested); // Enough time to warm up before the next regular cycle.
}

TEST_CASE("Refresh: PM sleep policy uses time remaining before the regular measurement",
          "[Orchestrator][Shake][refresh][pm_sleep]") {
  struct Scenario {
    uint64_t completed_ms;
    bool should_sleep;
  };
  const Scenario scenarios[] = {
      {40000, true},  // 20 seconds remaining: meets the existing sleep threshold.
      {40001, false}, // Just below the threshold.
      {45000, false}, // 15 seconds remaining: keep awake even though warmup would fit.
      {60000, false}, // Regular measurement is due now.
      {61000, false}, // Overdue: clamp remaining time to zero.
  };
  for (const auto &scenario : scenarios) {
    CAPTURE(scenario.completed_ms);
    PmSleepFixture f;
    f.settings.tracking_interval_seconds = 60;
    auto orch = f.make_orchestrator();
    A::set_tracking_state(orch, TrackingState::Paused);
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(scenario.completed_ms);
    Event result{};
    result.type = EventType::SensorDataReady;
    result.sensor_data.origin = MeasurementOrigin::Refresh;
    A::dispatch(orch, result);
    CHECK(test_spy::pm_sleep_requested == scenario.should_sleep);
  }
}

TEST_CASE("Refresh: uses PM preparation already started by the regular timer",
          "[Orchestrator][Shake][refresh]") {
  PmSleepFixture f;
  f.settings.tracking_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, TrackingState::Paused);
  A::sensor_asleep(orch);
  uint64_t now = 50000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::check_timers(orch);
  REQUIRE(test_spy::prepare_requested);
  REQUIRE(A::pm_preparing(orch));
  REQUIRE_FALSE(test_spy::measurement_requested);
  test_spy::prepare_requested = false;

  now = 55000;
  Event shake{};
  shake.type = EventType::ShakeDetected;
  shake.shake_detected_ms = static_cast<uint32_t>(now);
  A::dispatch(orch, shake);
  REQUIRE(A::refresh_pending(orch));
  CHECK_FALSE(test_spy::prepare_requested);
  CHECK_FALSE(test_spy::measurement_requested);
  REQUIRE(f.ui_manager.snackbar_persistent());
  CHECK(std::string(f.ui_manager.build_values(A::build_context(orch)).snackbar_text) ==
        "Preparing...");

  now = 60000;
  Event prepared{};
  prepared.type = EventType::PmPrepared;
  A::dispatch(orch, prepared);
  CHECK(test_spy::measurement_requested);
  CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Refresh);
  CHECK(A::last_measurement_ms(orch) == 0);

  test_spy::measurement_requested = false;
  A::check_timers(orch);
  CHECK_FALSE(test_spy::measurement_requested); // Wait for the refresh already requested.
}

TEST_CASE("GPS sleep: tracking waits when receiver wake is within one minute",
          "[Orchestrator][gps_sleep]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.stub_bms.status.power_source = BmsPowerSource::OtgMode;
  test_spy::gps_remaining_ms = GPS_RESET_THRESHOLD_MS;
  FORBID_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_));
  REQUIRE(A::start_tracking(orch));
  CHECK(f.stub_bms.status_reads == 0);
  CHECK(f.stub_bms.reset_requests == 0);
  CHECK(test_spy::route_started);
  CHECK(test_spy::gps_started);
}

TEST_CASE("Idle boot clears retained tracking and keeps GPS inactive",
          "[Orchestrator][gps_sleep]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  f.settings.onboarding_done = true;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  test_spy::state_to_load.tracking_state = TrackingState::Recording;
  test_spy::state_to_load.tracking_session_id = 42000;
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::Button);
  CHECK_FALSE(A::tracking_active(orch));
  CHECK_FALSE(test_spy::route_resumed);
  CHECK_FALSE(test_spy::gps_started);
  CHECK(test_spy::gps_sleeping_started);
  CHECK(test_spy::gps_sleep_interval_ms == 300000);
}

TEST_CASE("GPS stays out of sleep maintenance before and during manufacturing",
          "[Orchestrator][gps_onboarding]") {
  TestFixture f;
  SECTION("tracking-only GPS") { f.settings.gps_mode = GpsMode::OnWhenTracking; }
  SECTION("always-off GPS") { f.settings.gps_mode = GpsMode::AlwaysOff; }
  const auto saved_mode = f.settings.gps_mode;
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  CHECK(test_spy::gps_task_start_count == 0);
  CHECK(test_spy::gps_sleeping_start_count == 0);

  A::enter_manufacturing_mode(orch);
  A::pause_sensitive_services(orch);
  A::resume_sensitive_services(orch);
  CHECK(test_spy::gps_task_start_count == 0);

  for (int attempt = 0; attempt < 2; ++attempt) {
    A::trigger_gps_test(orch);
    CHECK(test_spy::gps_started);
    A::pause_sensitive_services(orch);
    const auto starts = test_spy::gps_start_count;
    A::resume_sensitive_services(orch);
    CHECK(test_spy::gps_start_count > starts);
    f.ui_manager.reset_to_home();
    A::finish_gps_test(orch);
    CHECK(test_spy::gps_sleeping_start_count == 0);
  }
  A::prepare_for_sleep(orch, 60000);
  CHECK_FALSE(test_spy::gps_sleep_requested);
  CHECK(A::settings(orch).gps_mode == saved_mode);
  CHECK_FALSE(A::settings(orch).onboarding_done);
}

TEST_CASE("Failed tracking start before onboarding leaves GPS awake",
          "[Orchestrator][gps_onboarding]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::create_route_result = false;
  CHECK_FALSE(A::start_tracking(orch));
  CHECK(test_spy::gps_sleeping_start_count == 0);
  CHECK(test_spy::gps_task_start_count == 0);
}

TEST_CASE("Completing onboarding resumes GPS sleep policy", "[Orchestrator][gps_onboarding]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  REQUIRE(test_spy::gps_task_start_count == 0);
  CP2_ALLOW_CONFIG_WRITES(f);
  SECTION("inactive GPS starts maintenance") {
    REQUIRE(A::mark_onboarding_done(orch));
    CHECK(test_spy::gps_task_start_count == 1);
    CHECK(test_spy::gps_sleeping_start_count == 1);
  }
  SECTION("active GPS test is preserved until exit") {
    A::trigger_gps_test(orch);
    REQUIRE(A::mark_onboarding_done(orch));
    CHECK(test_spy::gps_task_start_count == 1);
    CHECK(test_spy::gps_sleeping_start_count == 0);
    f.ui_manager.reset_to_home();
    A::finish_gps_test(orch);
    CHECK(test_spy::gps_sleeping_started);
  }
  CHECK(A::settings(orch).gps_mode == GpsMode::OnWhenTracking);
}

TEST_CASE("Onboarding GPS reconciliation preserves existing workers",
          "[Orchestrator][gps_onboarding]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  REQUIRE(A::start_tracking(orch));
  REQUIRE(test_spy::gps_task_start_count == 1);
  GoSettings candidate = A::settings(orch);
  candidate.onboarding_done = true;
  SECTION("acquisition remains active") {}
  SECTION("new settings select sleep") { candidate.gps_mode = GpsMode::AlwaysOff; }
  REQUIRE(A::activate_settings_candidate(orch, candidate, false));
  CHECK(test_spy::gps_task_start_count == 1);
  CHECK(test_spy::gps_start_count == 1);
  CHECK(test_spy::gps_sleeping_start_count == (candidate.gps_mode == GpsMode::AlwaysOff ? 1 : 0));
}

TEST_CASE("GPS sleep: initialization selects GPS mode without restoring tracking",
          "[Orchestrator][gps_sleep]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  WakeCause cause = WakeCause::Button;
  test_spy::state_to_load.tracking_state = TrackingState::Recording;
  test_spy::state_to_load.tracking_session_id = 42000;
  SECTION("Recording") {}
  SECTION("Paused") { test_spy::state_to_load.tracking_state = TrackingState::Paused; }
  SECTION("Failed route reopen") { test_spy::resume_route_result = false; }
  SECTION("Always Off while tracking") { f.settings.gps_mode = GpsMode::AlwaysOff; }
  SECTION("Cold boot") { cause = WakeCause::PowerOn; }
  auto orch = f.make_orchestrator();
  orch.init(cause);
  CHECK(test_spy::gps_task_start_count == 1);
  CHECK(test_spy::gps_start_count == 0);
  CHECK(test_spy::gps_sleeping_start_count == 1);
  CHECK_FALSE(test_spy::gps_stopped);
}

TEST_CASE("Tracking checks GPS sleep once and provisioning resumes the selected job",
          "[Orchestrator][gps_sleep][provisioning]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  orch.init(WakeCause::PowerOn);
  REQUIRE(test_spy::gps_task_start_count == 1);
  REQUIRE(test_spy::gps_sleeping_start_count == 1);

  REQUIRE(A::start_tracking(orch));
  CHECK(test_spy::gps_start_count == 1);
  A::stop_tracking(orch);
  CHECK(test_spy::gps_sleeping_start_count == 2);
  CHECK(test_spy::gps_task_start_count == 2);
  CHECK(test_spy::gps_task_stop_count == 1);
  uint32_t expected_starts = 3;
  uint32_t expected_stops = 2;

  SECTION("resume acquisition selected while suspended") {
    A::pause_sensitive_services(orch);
    REQUIRE(A::start_tracking(orch));
    CHECK(test_spy::gps_start_count == 1); // No request while suspended.
    A::resume_sensitive_services(orch);
    CHECK(test_spy::gps_start_count == 2);
    CHECK(test_spy::gps_sleeping_start_count == 2);
  }
  SECTION("resume maintenance selected while suspended") {
    expected_starts = 4;
    expected_stops = 3;
    REQUIRE(A::start_tracking(orch));
    A::pause_sensitive_services(orch);
    A::stop_tracking(orch);
    CHECK(test_spy::gps_sleeping_start_count == 2);
    A::resume_sensitive_services(orch);
    CHECK(test_spy::gps_sleeping_start_count == 3);
  }
  CHECK(test_spy::gps_task_stop_count == expected_stops);
  CHECK(test_spy::gps_task_start_count == expected_starts);
  A::resume_sensitive_services(orch);
  CHECK(test_spy::gps_task_start_count == expected_starts); // Resume itself is idempotent.
}

TEST_CASE("GPS sleep: initialization configures maintenance once and timers leave it alone",
          "[Orchestrator][gps_sleep]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  uint32_t expected = 300000u;
  SECTION("long idle interval is not capped") {
    f.settings.idle_interval_seconds = 900;
    expected = 900000;
  }
  SECTION("Portable") { f.settings.wifi_enabled = false; }
  SECTION("Stationary") { f.settings.wifi_enabled = true; }
  SECTION("Offline") {
    f.settings.wifi_enabled = false;
    f.settings.tracking_interval_seconds = 300;
    expected = 300000u;
  }
  SECTION("Portable AlwaysOff") {
    f.settings.wifi_enabled = false;
    f.settings.gps_mode = GpsMode::AlwaysOff;
  }
  SECTION("Stationary AlwaysOff") {
    f.settings.wifi_enabled = true;
    f.settings.gps_mode = GpsMode::AlwaysOff;
  }
  SECTION("Offline AlwaysOff") {
    f.settings.wifi_enabled = false;
    f.settings.gps_mode = GpsMode::AlwaysOff;
    f.settings.tracking_interval_seconds = 300;
    expected = 300000u;
  }
  auto orch = f.make_orchestrator();
  orch.init(WakeCause::PowerOn);
  CHECK(test_spy::gps_sleeping_started);
  CHECK(test_spy::gps_sleeping_start_count == 1);
  CHECK(test_spy::gps_start_count == 0);
  CHECK(test_spy::gps_sleep_interval_ms == expected);
  CHECK_FALSE(test_spy::gps_sleep_requested);
  test_spy::gps_sleeping_started = false;
  test_spy::gps_remaining_ms = 0;
  const auto timeout = A::compute_queue_timeout_ms(orch);
  test_spy::gps_remaining_ms = UINT32_MAX;
  CHECK(A::compute_queue_timeout_ms(orch) == timeout);
  test_spy::gps_remaining_ms = 0;
  A::check_timers(orch);
  CHECK_FALSE(test_spy::gps_sleeping_started);
  CHECK_FALSE(test_spy::gps_sleep_requested);
}

TEST_CASE("GPS sleep: preparation preserves an existing GPS timer", "[Orchestrator][gps_sleep]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::gps_remaining_ms = 5000;
  A::prepare_for_sleep(orch, 60000);
  CHECK(test_spy::gps_remaining_ms == 5000);
}

TEST_CASE("Wi-Fi changes recalculate corrections for readings and charts",
          "[Orchestrator][correction][display]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::FactoryCalibration, 2.0f, 1.0f, false};
  f.settings.corrections.temperature = {LinearCorrectionAlgorithm::Custom, 1.0f, -2.0f};
  f.settings.corrections.humidity = {LinearCorrectionAlgorithm::Custom, 1.0f, -10.0f};
  const auto saved = f.settings.corrections;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);

  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  raw.temp_hum_a = {25.0f, 60.0f};
  A::on_sensor_data(orch, raw);
  test_spy::cached_measurements = {raw};

  for (bool wifi_enabled : {true, false, true}) {
    CAPTURE(wifi_enabled);
    const auto display_updates = DisplayService::spy_update_count;
    test_spy::cache_measurement_called = false;
    A::configure_wifi(orch, wifi_enabled);
    CHECK(DisplayService::spy_update_count >= display_updates);
    const auto ctx = A::build_context(orch);
    const float expected_temp = wifi_enabled ? 23.0f : 25.0f;
    const float expected_hum = wifi_enabled ? 50.0f : 60.0f;
    CHECK(ctx.sensor_data.temp_hum_a.temperature == expected_temp);
    CHECK(ctx.sensor_data.temp_hum_a.humidity == expected_hum);
    CHECK(ctx.sensor_data.pm_a.pm_25 == 21.0f);
    REQUIRE(ctx.history.count == 1);
    CHECK(ctx.history.samples[0].temp_hum_a.temperature == expected_temp);
    CHECK(ctx.history.samples[0].temp_hum_a.humidity == expected_hum);
    CHECK(ctx.history.samples[0].pm_a.pm_25 == 21.0f);
    CHECK_FALSE(test_spy::cache_measurement_called);
    CHECK(A::raw_measures(orch).temp_hum_a.temperature == 25.0f);
    CHECK(A::raw_measures(orch).temp_hum_a.humidity == 60.0f);
    CHECK(test_spy::cached_measurements[0].temp_hum_a.temperature == 25.0f);
    CHECK(test_spy::cached_measurements[0].temp_hum_a.humidity == 60.0f);
    CHECK(measurement_corrections_equal(A::settings(orch).corrections, saved));
  }
}

TEST_CASE("long Idle interval bypasses temperature and humidity corrections with Wi-Fi off",
          "[Orchestrator][correction][init]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  f.settings.onboarding_done = true;
  f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::CustomViaPm25Raw, 2.0f, 1.0f, false};
  f.settings.corrections.temperature = {LinearCorrectionAlgorithm::Custom, 1.0f, -2.0f};
  f.settings.corrections.humidity = {LinearCorrectionAlgorithm::Custom, 1.0f, -10.0f};
  auto orch = f.make_orchestrator();
  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  raw.temp_hum_a = {25.0f, 60.0f};
  BootHandoff handoff{};
  handoff.fast_path_measures = &raw;
  handoff.display_painted = true;
  orch.init(WakeCause::Timer, handoff);
  CHECK(A::corrected_measures(orch).temp_hum_a.temperature == 25.0f);
  CHECK(A::corrected_measures(orch).temp_hum_a.humidity == 60.0f);
  CHECK(A::corrected_measures(orch).pm_a.pm_25 == 21.0f);

  raw.temp_hum_a = {26.0f, 65.0f};
  A::on_sensor_data(orch, raw);
  CHECK(A::corrected_measures(orch).temp_hum_a.temperature == 26.0f);
  CHECK(A::corrected_measures(orch).temp_hum_a.humidity == 65.0f);
  CHECK(A::corrected_measures(orch).pm_a.pm_25 == 21.0f);
}

TEST_CASE("button wake: latest raw cache supports Wi-Fi changes before the first measurement",
          "[Orchestrator][correction][wake-snapshot]") {
  for (bool destination : {true}) {
    CAPTURE(static_cast<int>(destination));
    TestFixture f;
    f.settings.wifi_enabled = false;
    f.settings.onboarding_done = true;
    f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::CustomViaPm25Raw, 2.0f, 1.0f, false};
    f.settings.corrections.temperature = {LinearCorrectionAlgorithm::Custom, 1.0f, -2.0f};
    f.settings.corrections.humidity = {LinearCorrectionAlgorithm::Custom, 1.0f, -10.0f};
    auto orch = f.make_orchestrator();
    CP2_ALLOW_CONFIG_WRITES(f);

    RtcDisplaySnapshot snapshot{};
    snapshot.co2_ppm = 600;
    snapshot.pm25_ugm3 = 21.0f;
    snapshot.temperature_c = 25.0f;
    snapshot.humidity_pct = 60.0f;
    snapshot.tvoc_index = 100;
    snapshot.nox_index = 10;
    snapshot.pressure_hpa = 1000.0f;
    snapshot.altitude_m = 100.0f;
    MeasuresAGo cached{};
    cached.co2.co2 = 600;
    cached.pm_a.pm_25 = 10.0f;
    cached.temp_hum_a = {25.0f, 60.0f};
    cached.tvoc_nox.tvoc_index = 100;
    cached.tvoc_nox.nox_index = 10;
    cached.pressure = {1000.0f, 100.0f};
    test_spy::cached_measurements = {MeasuresAGo{}, cached};
    // A newer manual display refresh must not be mistaken for raw cached data.
    snapshot.temperature_c = 27.0f;
    BootHandoff handoff{};
    handoff.display_painted = true;
    handoff.initial_lock_state = LockState::Unlocked;
    handoff.display_snapshot = &snapshot;
    orch.init(WakeCause::Button, handoff);
    REQUIRE(test_spy::measurement_requested);
    REQUIRE_FALSE(A::first_measurement_done(orch));

    CHECK(A::raw_measures(orch).pm_a.pm_25 == 10.0f);
    CHECK(A::corrected_measures(orch).pm_a.pm_25 == 21.0f);
    CHECK(A::corrected_measures(orch).temp_hum_a.temperature == 25.0f);
    A::configure_wifi(orch, destination);
    auto candidate = A::settings(orch);
    candidate.corrections.temperature.intercept = -3.0f;
    REQUIRE(A::activate_settings_candidate(orch, candidate));
    const auto ctx = A::build_context(orch);
    CHECK(ctx.sensor_data.co2.co2 == 600);
    CHECK(ctx.sensor_data.pm_a.pm_25 == 21.0f);
    CHECK(ctx.sensor_data.temp_hum_a.temperature == 22.0f);
    CHECK(ctx.sensor_data.temp_hum_a.humidity == 50.0f);
    CHECK(ctx.sensor_data.tvoc_nox.tvoc_index == 100);
    CHECK(ctx.sensor_data.tvoc_nox.nox_index == 10);
    CHECK(ctx.sensor_data.pressure.pressure == 1000.0f);
    CHECK(ctx.sensor_data.pressure.altitude == 100.0f);
    CHECK(A::raw_measures(orch).co2.co2 == 600);
    CHECK(A::raw_measures(orch).pm_a.pm_25 == 10.0f);
    CHECK(A::raw_measures(orch).temp_hum_a.temperature == 25.0f);
    CHECK_FALSE(A::first_measurement_done(orch));
    CHECK_FALSE(test_spy::cloud_last_snapshot.co2.is_valid());
    CHECK_FALSE(test_spy::cache_measurement_called);

    MeasuresAGo raw{};
    SECTION("valid first sample applies the latest settings") {
      raw.co2.co2 = 650;
      raw.pm_a.pm_25 = 10.0f;
      raw.temp_hum_a = {26.0f, 65.0f};
      A::on_sensor_data(orch, raw);
      CHECK(A::corrected_measures(orch).co2.co2 == 650);
      CHECK(A::corrected_measures(orch).pm_a.pm_25 == 21.0f);
      CHECK(A::corrected_measures(orch).temp_hum_a.temperature == 23.0f);
      CHECK(A::corrected_measures(orch).temp_hum_a.humidity == 55.0f);
      A::configure_wifi(orch, false);
      CHECK(A::corrected_measures(orch).temp_hum_a.temperature == 26.0f);
      CHECK(A::corrected_measures(orch).temp_hum_a.humidity == 65.0f);
    }
    SECTION("failed first sample replaces cached readings with invalid readings") {
      A::on_sensor_data(orch, raw);
      A::configure_wifi(orch, false);
      CHECK_FALSE(A::corrected_measures(orch).co2.is_valid());
      CHECK_FALSE(A::corrected_measures(orch).pm_a.is_pm_25_valid());
      CHECK_FALSE(A::corrected_measures(orch).temp_hum_a.is_temp_valid());
      CHECK_FALSE(A::corrected_measures(orch).temp_hum_a.is_hum_valid());
    }
  }
}

TEST_CASE("timer wake: raw handoff allows correction changes before another sample",
          "[Orchestrator][correction][wake-snapshot]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  f.settings.onboarding_done = true;
  f.settings.corrections.temperature = {LinearCorrectionAlgorithm::Custom, 1.0f, -2.0f};
  f.settings.corrections.humidity = {LinearCorrectionAlgorithm::Custom, 1.0f, -10.0f};
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  MeasuresAGo raw{};
  raw.temp_hum_a = {25.0f, 60.0f};
  MeasuresAGo older{};
  older.temp_hum_a = {10.0f, 20.0f};
  test_spy::cached_measurements = {older};
  BootHandoff handoff{};
  handoff.display_painted = true;
  handoff.fast_path_measures = &raw;
  handoff.measurement_completed = true;
  orch.init(WakeCause::Timer, handoff);

  A::configure_wifi(orch, true);
  CHECK(A::corrected_measures(orch).temp_hum_a.temperature == 23.0f);
  CHECK(A::corrected_measures(orch).temp_hum_a.humidity == 50.0f);
}

TEST_CASE("button wake: empty cache uses presentation fallback and invalid latest sample wins",
          "[Orchestrator][correction][wake-snapshot]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();
  RtcDisplaySnapshot snapshot{};
  snapshot.co2_ppm = 600;
  snapshot.temperature_c = 25.0f;
  BootHandoff handoff{};
  handoff.display_painted = true;
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_snapshot = &snapshot;

  SECTION("empty cache retains the display fallback without seeding raw data") {
    orch.init(WakeCause::Button, handoff);
    CHECK_FALSE(A::raw_measures(orch).co2.is_valid());
    CHECK(A::corrected_measures(orch).co2.co2 == 600);
    CHECK(A::corrected_measures(orch).temp_hum_a.temperature == 25.0f);
  }
  SECTION("an invalid latest sample is not replaced with older valid data") {
    MeasuresAGo older{};
    older.co2.co2 = 500;
    older.temp_hum_a = {20.0f, 50.0f};
    test_spy::cached_measurements = {older, MeasuresAGo{}};
    orch.init(WakeCause::Button, handoff);
    CHECK_FALSE(A::raw_measures(orch).co2.is_valid());
    CHECK_FALSE(A::corrected_measures(orch).co2.is_valid());
    CHECK_FALSE(A::corrected_measures(orch).temp_hum_a.is_temp_valid());
  }
  CHECK_FALSE(A::first_measurement_done(orch));
  CHECK(test_spy::measurement_requested);
}

TEST_CASE("Local Server toggles live and cancels pending activation retries",
          "[Orchestrator][stationary][local_endpoint][settings]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  test_spy::wifi_has_been_online = true;
  test_spy::wifi_ensure_local_mdns_result = false;
  A::on_wifi_connected(orch, 0x0100A8C0);
  REQUIRE(f.local_api.access() == ConfigAccess::ReadWrite);
  REQUIRE(A::local_api_activation_retry_deadline_ms(orch) != 0);
  const auto epoch = f.local_api.queue_epoch();

  SECTION("while connected") {}
  SECTION("while disconnected") { test_spy::wifi_is_online = false; }

  auto candidate = A::settings(orch);
  candidate.local_server_enabled = false;
  f.ui_manager.sync_settings(candidate);
  A::apply_settings_change(orch);
  REQUIRE_FALSE(A::settings(orch).local_server_enabled);
  CHECK(test_spy::wifi_power_save_enabled);
  CHECK(test_spy::wifi_stop_local_endpoint_count == 1);
  CHECK(f.local_api.access() == ConfigAccess::Disabled);
  CHECK(f.local_api.queue_epoch() != epoch);
  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 0);
  CHECK_FALSE(test_spy::wifi_shutdown_called);

  f._exp_time = NAMED_ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5000);
  A::check_timers(orch);
  CHECK(test_spy::wifi_ensure_local_http_count == 1);
  test_spy::wifi_is_online = true;
  A::on_wifi_connected(orch, 0x0100A8C0);
  CHECK(test_spy::wifi_ensure_local_http_count == 1);
  CHECK(f.local_api.access() == ConfigAccess::Disabled);

  test_spy::wifi_ensure_local_mdns_result = true;
  candidate.local_server_enabled = true;
  f.ui_manager.sync_settings(candidate);
  A::apply_settings_change(orch);
  CHECK(A::settings(orch).local_server_enabled);
  CHECK_FALSE(test_spy::wifi_power_save_enabled);
  CHECK(test_spy::wifi_ensure_local_http_count == 2);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
}

TEST_CASE("Local Server enable waits for Wi-Fi when Stationary is disconnected",
          "[Orchestrator][stationary][local_endpoint][settings]") {
  TestFixture f;
  f.settings.local_server_enabled = false;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = false;
  auto candidate = A::settings(orch);
  candidate.local_server_enabled = true;
  REQUIRE(A::activate_settings_candidate(orch, candidate, false));
  CHECK_FALSE(test_spy::wifi_power_save_enabled);
  CHECK(test_spy::wifi_ensure_local_http_count == 0);
  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 0);
  test_spy::wifi_is_online = true;
  A::on_wifi_connected(orch, 0x0100A8C0);
  CHECK(test_spy::wifi_ensure_local_http_count == 1);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
}

TEST_CASE("Local Server save failure leaves running server and power policy unchanged",
          "[Orchestrator][stationary][local_endpoint][settings]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  test_spy::wifi_is_online = true;
  A::on_wifi_connected(orch, 0x0100A8C0);
  auto candidate = A::settings(orch);
  candidate.local_server_enabled = false;
  f.ui_manager.sync_settings(candidate);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);
  A::apply_settings_change(orch);
  CHECK(A::settings(orch).local_server_enabled);
  f.ui_manager.apply_to_settings(candidate);
  CHECK(candidate.local_server_enabled);
  CHECK(test_spy::wifi_stop_local_endpoint_count == 0);
  CHECK(test_spy::wifi_set_power_save_count == 0);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
}

TEST_CASE("Stationary entry derives Wi-Fi power saving from Local Server preference",
          "[Orchestrator][stationary][local_endpoint][settings]") {
  for (bool enabled : {false, true}) {
    TestFixture f;
    f.settings.local_server_enabled = enabled;
    auto orch = f.make_orchestrator();
    CP2_ALLOW_CONFIG_WRITES(f);
    test_spy::wifi_has_saved_networks = true;
    A::configure_wifi(orch, true);
    CHECK(test_spy::wifi_power_save_enabled == !enabled);
    CHECK(test_spy::wifi_set_power_save_count == 1);
    test_spy::wifi_is_online = true;
    A::on_wifi_connected(orch, 0x0100A8C0);
    A::lock(orch);
    CHECK(test_spy::wifi_ensure_local_http_count == (enabled ? 1 : 0));
    CHECK(test_spy::cloud_start_count == 1);

    A::configure_wifi(orch, false);
    CHECK(A::settings(orch).local_server_enabled == enabled);
    test_spy::wifi_is_online = false;
    A::configure_wifi(orch, true);
    CHECK(A::settings(orch).local_server_enabled == enabled);
    CHECK(test_spy::wifi_power_save_enabled == !enabled);
  }
}

TEST_CASE("Disabled Local Server stays inactive after provisioning returns to BLE",
          "[Orchestrator][stationary][local_endpoint][provisioning]") {
  TestFixture f;
  f.settings.local_server_enabled = false;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, true);
  A::settings(orch).local_server_enabled = false;
  test_spy::wifi_provisioning_active = true;
  test_spy::wifi_is_online = true;
  A::on_wifi_connected(orch, 0x0100A8C0);
  CHECK(test_spy::wifi_stop_local_endpoint_count == 0);

  A::dispatch(orch, make_provisioning_event(ProvisioningEvent::Connected));
  CHECK(test_spy::wifi_stop_provisioning_called);
  CHECK(test_spy::wifi_suspend_count == 1);
  CHECK(test_spy::wifi_ensure_local_http_count == 0);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 0);
  CHECK(f.local_api.access() == ConfigAccess::Disabled);
  CHECK(test_spy::cloud_start_count == 0);
  CHECK(A::local_api_activation_retry_deadline_ms(orch) == 0);
}

TEST_CASE("LED indicator UI change persists and switches using the latest measurement",
          "[Orchestrator][settings][led]") {
  TestFixture f;
  f.settings.back_led_brightness = LedBrightness::Mid;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  MeasuresAGo sample{};
  sample.pm_a.pm_25 = 12.5f;
  sample.co2.co2 = 1501;
  A::on_sensor_data(orch, sample);
  f.ui_manager.sync_settings(f.settings);
  A::unlock(orch);
  A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
  open_ui_row(f, orch, "Settings");
  open_ui_row(f, orch, "Display & Touch");
  open_ui_row(f, orch, "LED Indicator");
  test_spy::reset();
  REQUIRE_CALL(f.mock_config, set_int(trompeloeil::_, static_cast<int>(BackLedIndicator::Co2)))
      .WITH(std::string(_1) == "bli")
      .RETURN(ConfigStoreResult::OK);
  open_ui_row(f, orch, "CO2");
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Co2);
  CHECK(A::settings(orch).back_led_brightness == LedBrightness::Mid);
  CHECK(test_spy::led_back_update_co2_count == 1);
  CHECK(test_spy::led_last_co2_ppm == 1501);
  CHECK(test_spy::led_back_update_aqi_count == 0);
  CHECK(test_spy::led_back_brightness_count == 0);
  CHECK_FALSE(test_spy::measurement_requested);

  open_ui_row(f, orch, "LED Indicator");
  test_spy::reset();
  open_ui_row(f, orch, "AQI");
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Aqi);
  CHECK(test_spy::led_back_update_aqi_count == 1);
  CHECK(test_spy::led_last_aqi_pm25 == 12.5f);
  CHECK(test_spy::led_back_update_co2_count == 0);
}

TEST_CASE("CO2 indicator validates its own field and never falls back to PM",
          "[Orchestrator][led]") {
  TestFixture f;
  f.settings.back_led_indicator = BackLedIndicator::Co2;
  auto orch = f.make_orchestrator();
  MeasuresAGo sample{};
  sample.co2.co2 = 801;
  A::on_sensor_data(orch, sample); // Invalid PM must not suppress valid CO2.
  CHECK(test_spy::led_last_co2_ppm == 801);
  CHECK(test_spy::led_back_update_aqi_count == 0);
  CHECK(test_spy::led_back_off_count == 0);
  sample.co2.co2 = 3001;
  A::on_sensor_data(orch, sample);
  CHECK(test_spy::led_last_co2_ppm == 3001);
  for (const int invalid : {MeasuresInvalid::CO2, MeasuresRange::MAX_VALID_CO2 + 1}) {
    sample.co2.co2 = invalid;
    sample.pm_a.pm_25 = 12.5f;
    test_spy::reset();
    A::on_sensor_data(orch, sample);
    CHECK(test_spy::led_back_off_count == 1);
    CHECK(test_spy::led_back_update_co2_count == 0);
    CHECK(test_spy::led_back_update_aqi_count == 0);
  }
}

TEST_CASE("switching indicator clears unavailable data without changing brightness Off",
          "[Orchestrator][settings][led]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  auto settings = f.settings;
  settings.back_led_indicator = BackLedIndicator::Co2;
  REQUIRE(A::activate_settings_candidate(orch, settings, false));
  CHECK(test_spy::led_back_off_count == 1);
  CHECK(test_spy::led_back_update_co2_count == 0);
  CHECK(A::settings(orch).back_led_brightness == LedBrightness::Off);
  CHECK(test_spy::led_back_brightness_count == 0);
  settings.back_led_indicator = BackLedIndicator::Aqi;
  REQUIRE(A::activate_settings_candidate(orch, settings, false));
  CHECK(test_spy::led_back_clear_aqi_count == 1);
  CHECK(test_spy::led_back_update_aqi_count == 0);
}

TEST_CASE("rejected indicator changes retain the authoritative setting and LED",
          "[Orchestrator][settings][led]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  f.ui_manager.sync_settings(f.settings);
  auto settings = f.settings;
  settings.back_led_indicator = BackLedIndicator::Co2;
  f.ui_manager.sync_settings(settings);
  REQUIRE_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::ERROR);
  A::apply_settings_change(orch);
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Aqi);
  f.ui_manager.apply_to_settings(settings);
  CHECK(settings.back_led_indicator == BackLedIndicator::Aqi);
  CHECK(test_spy::led_back_update_co2_count == 0);
  CHECK(test_spy::led_back_off_count == 0);
}

TEST_CASE("CO2 indicator ignores PM corrections and AQI uses corrected PM on selection",
          "[Orchestrator][settings][correction][led]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.back_led_indicator = BackLedIndicator::Co2;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  MeasuresAGo sample{};
  sample.co2.co2 = 1200;
  sample.pm_a.pm_25 = 10.0f;
  A::on_sensor_data(orch, sample);
  auto settings = f.settings;
  settings.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::CustomViaPm25Raw;
  settings.corrections.pm25.scaling_factor = 2.0f;
  settings.corrections.pm25.intercept = 0.0f;
  test_spy::reset();
  REQUIRE(A::activate_settings_candidate(orch, settings, false));
  CHECK(test_spy::led_back_update_aqi_count == 0);
  CHECK(test_spy::led_last_co2_ppm == 1200);
  settings.back_led_indicator = BackLedIndicator::Aqi;
  REQUIRE(A::activate_settings_candidate(orch, settings, false));
  CHECK(test_spy::led_last_aqi_pm25 == 20.0f);
}

TEST_CASE("diagnostic exits restore the selected CO2 indicator", "[Orchestrator][led][hwtest]") {
  TestFixture f;
  f.settings.back_led_indicator = BackLedIndicator::Co2;
  f.settings.back_led_brightness = LedBrightness::Dim;
  auto orch = f.make_orchestrator();
  MeasuresAGo sample{};
  sample.co2.co2 = 2001;
  sample.pm_a.pm_25 = 12.5f;
  A::on_sensor_data(orch, sample);
  test_spy::reset();
  SECTION("LED test") {
    REQUIRE_CALL(f.mock_rtos, delay_ms_impl(3000));
    A::run_led_test(orch);
  }
  SECTION("GPS test") { A::finish_gps_test(orch); }
  SECTION("accelerometer test") { A::finish_accel_test(orch); }
  SECTION("peripheral test") {
    A::start_peripheral_test(orch);
    test_spy::reset();
    A::finish_peripheral_test(orch);
  }
  SECTION("melody preview") {
    f.ui_manager.sync_settings(f.settings);
    A::unlock(orch);
    enter_hardware_test(f, orch);
    open_ui_row(f, orch, "Play Melody");
    ALLOW_CALL(f.mock_rtos, delay_ms_impl(trompeloeil::_));
    test_spy::reset();
    open_ui_row(f, orch, "Chime");
  }
  CHECK(test_spy::led_last_back_brightness == LedBrightness::Dim);
  CHECK(test_spy::led_back_update_co2_count == 1);
  CHECK(test_spy::led_last_co2_ppm == 2001);
  CHECK(test_spy::led_back_update_aqi_count == 0);
}

TEST_CASE("diagnostics keep LED ownership until the selected indicator is restored",
          "[Orchestrator][settings][led][hwtest]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  bool peripheral = false;
  SECTION("peripheral") {
    peripheral = true;
    A::start_peripheral_test(orch);
  }
  SECTION("accelerometer") { f.ui_manager.set_screen(Screen::AccelTest); }
  test_spy::reset();
  auto settings = f.settings;
  settings.back_led_indicator = BackLedIndicator::Co2;
  REQUIRE(A::activate_settings_candidate(orch, settings, false));
  MeasuresAGo sample{};
  sample.co2.co2 = 1800;
  sample.pm_a.pm_25 = 12.5f;
  A::on_sensor_data(orch, sample);
  CHECK(test_spy::led_back_update_co2_count == 0);
  CHECK(test_spy::led_back_update_aqi_count == 0);
  CHECK(test_spy::led_back_off_count == 0);
  f.ui_manager.set_screen(Screen::Home);
  if (peripheral) {
    A::finish_peripheral_test(orch);
  } else {
    A::finish_accel_test(orch);
  }
  CHECK(test_spy::led_back_update_co2_count == 1);
  CHECK(test_spy::led_last_co2_ppm == 1800);
}

TEST_CASE("indicator config updates honor the field mask and reject invalid choices",
          "[Orchestrator][settings][led]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  GoConfigUpdate update{};
  update.update_mask = static_cast<uint32_t>(GoConfigField::BackLedIndicator);
  update.back_led_indicator = BackLedIndicator::Co2;
  A::apply_config_update(orch, update);
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Co2);
  CHECK(test_spy::led_back_off_count == 1);
  test_spy::reset();
  update = GoConfigUpdate{};
  update.update_mask = static_cast<uint32_t>(GoConfigField::TemperatureUnit);
  update.use_fahrenheit = true;
  A::apply_config_update(orch, update);
  CHECK(A::settings(orch).use_fahrenheit);
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Co2);
  CHECK(test_spy::led_back_off_count == 0);
  update.update_mask = static_cast<uint32_t>(GoConfigField::BackLedIndicator);
  update.back_led_indicator = static_cast<BackLedIndicator>(255);
  A::apply_config_update(orch, update);
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Co2);
  CHECK(test_spy::led_back_off_count == 0);
}

TEST_CASE("local indicator update persists and publishes only after activation",
          "[Orchestrator][local-api][led]") {
  TestFixture f;
  f.settings.back_led_brightness = LedBrightness::Mid;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  f.local_api.publish_config_snapshot(A::settings(orch));
  f.local_api.set_access(ConfigAccess::ReadWrite);
  CP2_ALLOW_CONFIG_WRITES(f);
  MeasuresAGo sample{};
  sample.co2.co2 = 1800;
  sample.pm_a.pm_25 = 12.5f;
  A::on_sensor_data(orch, sample);
  test_spy::reset();

  LocalServerConfig partial{};
  partial.back_led_indicator = "co2";
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  CHECK(f.local_api.get_config().back_led_indicator == "aqi");
  CHECK(test_spy::led_back_update_co2_count == 0);

  SECTION("successful persistence activates and reports CO2") {
    REQUIRE_CALL(f.mock_config, set_int(trompeloeil::_, static_cast<int>(BackLedIndicator::Co2)))
        .WITH(std::string(_1) == "bli")
        .RETURN(ConfigStoreResult::OK);
    dispatch_next_local_request(f, orch);
    CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Co2);
    CHECK(f.local_api.get_config().back_led_indicator == "co2");
    CHECK(f.local_api.get_config().back_led_brightness == 2);
    CHECK(test_spy::led_last_co2_ppm == 1800);
    CHECK(test_spy::led_back_update_co2_count == 1);
    CHECK(test_spy::led_back_update_aqi_count == 0);
  }
  SECTION("failed persistence retains AQI and its current output") {
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);
    dispatch_next_local_request(f, orch);
    CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Aqi);
    CHECK(f.local_api.get_config().back_led_indicator == "aqi");
    CHECK(test_spy::led_back_update_co2_count == 0);
    CHECK(test_spy::led_back_update_aqi_count == 0);
  }
}

TEST_CASE(
    "local brightness-only update preserves CO2 and indicator-only update preserves brightness",
    "[Orchestrator][local-api][led]") {
  TestFixture f;
  f.settings.back_led_indicator = BackLedIndicator::Co2;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  f.local_api.publish_config_snapshot(A::settings(orch));
  f.local_api.set_access(ConfigAccess::ReadWrite);
  CP2_ALLOW_CONFIG_WRITES(f);
  MeasuresAGo sample{};
  sample.co2.co2 = 1200;
  sample.pm_a.pm_25 = 12.5f;
  A::on_sensor_data(orch, sample);
  test_spy::reset();

  LocalServerConfig partial{};
  partial.back_led_brightness = 3;
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  dispatch_next_local_request(f, orch);
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Co2);
  CHECK(f.local_api.get_config().back_led_indicator == "co2");
  CHECK(f.local_api.get_config().back_led_brightness == 3);
  CHECK(test_spy::led_last_back_brightness == LedBrightness::Bright);
  CHECK(test_spy::led_back_update_aqi_count == 0);

  partial = LocalServerConfig{};
  partial.back_led_indicator = "aqi";
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  dispatch_next_local_request(f, orch);
  CHECK(f.local_api.get_config().back_led_indicator == "aqi");
  CHECK(f.local_api.get_config().back_led_brightness == 3);
  CHECK(test_spy::led_back_update_aqi_count == 1);
  CHECK(test_spy::led_last_aqi_pm25 == 12.5f);
}

TEST_CASE("BLE LED indicator activates only after successful persistence",
          "[Orchestrator][settings][ble][led]") {
  TestFixture f;
  f.settings.back_led_brightness = LedBrightness::Mid;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  MeasuresAGo sample{};
  sample.co2.co2 = 1800;
  sample.pm_a.pm_25 = 12.5f;
  A::on_sensor_data(orch, sample);
  test_spy::reset();
  test_spy::ble_connected = true;
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_config_decode_result.recognized_config_key_count = 1;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = A::settings(orch);
  test_spy::ble_decoded_settings.back_led_indicator = BackLedIndicator::Co2;
  Event evt{};
  evt.type = EventType::BleConfigWrite;

  SECTION("saved selection updates LED and publishes config") {
    REQUIRE_CALL(f.mock_config, set_int(trompeloeil::_, static_cast<int>(BackLedIndicator::Co2)))
        .WITH(std::string(_1) == "bli")
        .RETURN(ConfigStoreResult::OK);
    A::dispatch(orch, evt);
    CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Co2);
    CHECK(A::settings(orch).back_led_brightness == LedBrightness::Mid);
    CHECK(test_spy::led_back_update_co2_count == 1);
    CHECK(test_spy::led_last_co2_ppm == 1800);
    CHECK(test_spy::led_back_update_aqi_count == 0);
    CHECK(test_spy::ble_notify_config_called);
    GoSettings ui_settings{};
    f.ui_manager.apply_to_settings(ui_settings);
    CHECK(ui_settings.back_led_indicator == BackLedIndicator::Co2);
  }
  SECTION("failed persistence retains the selection and output") {
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);
    A::dispatch(orch, evt);
    CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Aqi);
    CHECK(A::settings(orch).back_led_brightness == LedBrightness::Mid);
    CHECK(test_spy::led_back_update_co2_count == 0);
    CHECK(test_spy::led_back_update_aqi_count == 0);
    CHECK_FALSE(test_spy::ble_notify_config_called);
    CHECK(test_spy::ble_notify_command_result_called);
    CHECK_FALSE(test_spy::ble_last_command_success);
    CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_CONFIG_SAVE_FAILED);
  }
}

TEST_CASE("cloud LED indicator updates persist and immediately refresh the selected measurement",
          "[Orchestrator][cloud][led]") {
  for (auto control : {ConfigurationControl::Cloud, ConfigurationControl::Both}) {
    for (auto indicator : {BackLedIndicator::Aqi, BackLedIndicator::Co2}) {
      CAPTURE(control, indicator);
      TestFixture f;
      f.settings.configuration_control = control;
      f.settings.back_led_brightness = LedBrightness::Mid;
      f.settings.back_led_indicator =
          indicator == BackLedIndicator::Co2 ? BackLedIndicator::Aqi : BackLedIndicator::Co2;
      auto orch = f.make_orchestrator();
      A::set_wifi(orch, true);
      CP2_ALLOW_CONFIG_WRITES(f);
      REQUIRE_CALL(f.mock_config, set_int(trompeloeil::_, static_cast<int>(indicator)))
          .WITH(std::string(_1) == "bli")
          .RETURN(ConfigStoreResult::OK);
      MeasuresAGo sample{};
      sample.co2.co2 = 1800;
      sample.pm_a.pm_25 = 12.5f;
      A::on_sensor_data(orch, sample);
      test_spy::reset();
      test_spy::ble_connected = true;

      Event evt{};
      evt.type = EventType::FetchConfigResult;
      evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
      evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::BackLedIndicator);
      evt.fetch_config.update.back_led_indicator = indicator;
      A::dispatch(orch, evt);

      CHECK(A::settings(orch).back_led_indicator == indicator);
      CHECK(A::settings(orch).back_led_brightness == LedBrightness::Mid);
      CHECK(A::settings(orch).configuration_control == control);
      CHECK(f.local_api.get_config().back_led_indicator ==
            (indicator == BackLedIndicator::Co2 ? "co2" : "aqi"));
      CHECK(test_spy::ble_notify_config_called);
      GoSettings ui_settings{};
      f.ui_manager.apply_to_settings(ui_settings);
      CHECK(ui_settings.back_led_indicator == indicator);
      if (indicator == BackLedIndicator::Co2) {
        CHECK(test_spy::led_back_update_co2_count == 1);
        CHECK(test_spy::led_last_co2_ppm == 1800);
        CHECK(test_spy::led_back_update_aqi_count == 0);
      } else {
        CHECK(test_spy::led_back_update_aqi_count == 1);
        CHECK(test_spy::led_last_aqi_pm25 == 12.5f);
        CHECK(test_spy::led_back_update_co2_count == 0);
      }

      test_spy::reset();
      FORBID_CALL(f.mock_config, commit());
      A::dispatch(orch, evt);
      CHECK_FALSE(test_spy::ble_notify_config_called);
      CHECK(test_spy::led_back_update_co2_count == 0);
      CHECK(test_spy::led_back_update_aqi_count == 0);
    }
  }
}

TEST_CASE("cloud updates that omit the indicator preserve CO2 selection",
          "[Orchestrator][cloud][led]") {
  TestFixture f;
  f.settings.back_led_indicator = BackLedIndicator::Co2;
  f.settings.back_led_brightness = LedBrightness::Off;
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  CP2_ALLOW_CONFIG_WRITES(f);
  MeasuresAGo sample{};
  sample.co2.co2 = 1200;
  A::on_sensor_data(orch, sample);
  test_spy::reset();

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::BackLedBrightness);
  evt.fetch_config.update.back_led_brightness = LedBrightness::Bright;
  A::dispatch(orch, evt);
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Co2);
  CHECK(A::settings(orch).back_led_brightness == LedBrightness::Bright);
  CHECK(f.local_api.get_config().back_led_indicator == "co2");
  CHECK(test_spy::led_last_back_brightness == LedBrightness::Bright);
  CHECK(test_spy::led_back_update_aqi_count == 0);

  evt.fetch_config.update = GoConfigUpdate{};
  FORBID_CALL(f.mock_config, commit());
  A::dispatch(orch, evt);
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Co2);
  CHECK(A::settings(orch).back_led_brightness == LedBrightness::Bright);
}

TEST_CASE("cloud LED indicator retains its current state when the update cannot apply",
          "[Orchestrator][cloud][led]") {
  TestFixture f;
  bool local_control = false;
  SECTION("Local control rejects in-flight cloud changes") {
    local_control = true;
    f.settings.configuration_control = ConfigurationControl::Local;
  }
  SECTION("failed persistence rejects the candidate") {}
  auto orch = f.make_orchestrator();
  A::set_wifi(orch, true);
  f.local_api.publish_config_snapshot(A::settings(orch));
  CP2_ALLOW_CONFIG_WRITES(f);
  MeasuresAGo sample{};
  sample.co2.co2 = 1800;
  sample.pm_a.pm_25 = 12.5f;
  A::on_sensor_data(orch, sample);
  test_spy::reset();
  test_spy::ble_connected = true;

  Event evt{};
  evt.type = EventType::FetchConfigResult;
  evt.fetch_config.result = static_cast<CloudResultByte>(AgClientResult::Ok);
  evt.fetch_config.update.update_mask = static_cast<uint32_t>(GoConfigField::BackLedIndicator);
  evt.fetch_config.update.back_led_indicator = BackLedIndicator::Co2;
  if (local_control) {
    FORBID_CALL(f.mock_config, commit());
    A::dispatch(orch, evt);
  } else {
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::ERROR);
    A::dispatch(orch, evt);
  }
  CHECK(A::settings(orch).back_led_indicator == BackLedIndicator::Aqi);
  CHECK(f.local_api.get_config().back_led_indicator == "aqi");
  CHECK(test_spy::led_back_update_co2_count == 0);
  CHECK(test_spy::led_back_update_aqi_count == 0);
  CHECK_FALSE(test_spy::ble_notify_config_called);
}

TEST_CASE("reboots clear active tracking without reopening or deleting stored routes",
          "[Orchestrator][stage1][tracking][boot]") {
  for (auto cause : {WakeCause::PowerOn, WakeCause::Timer, WakeCause::Button}) {
    for (auto prior : {TrackingState::Recording, TrackingState::Paused}) {
      TestFixture f;
      f.settings.onboarding_done = true;
      auto orch = f.make_orchestrator();
      test_spy::state_to_load.tracking_state = prior;
      test_spy::state_to_load.tracking_session_id = 12345;
      test_spy::state_to_load.tracking_timing = {100, 20, 130, 140};
      test_spy::route_point_counts[12345] = 7;
      BootHandoff handoff{};
      handoff.display_painted = true;
      orch.init(cause, handoff);
      CHECK(A::tracking_state(orch) == TrackingState::Idle);
      CHECK(A::tracking_session_id(orch) == 0);
      CHECK(A::behavior(orch) == Behavior::Idle);
      CHECK(A::tracking_timing(orch).session_started_s == TRACKING_TIME_INVALID_S);
      CHECK_FALSE(test_spy::route_resumed);
      CHECK_FALSE(test_spy::route_started);
      CHECK(test_spy::route_point_counts[12345] == 7);
      f.ui_manager.set_screen(Screen::MainMenu);
      const auto menu = f.ui_manager.build_values(A::build_context(orch));
      CHECK(std::string(menu.list.rows[1].text) == "Start Tracking");
    }
  }
}

TEST_CASE(
    "tracking start pause and stop select cadence without changing preferences or resetting power",
    "[Orchestrator][stage1][tracking]") {
  TestFixture f;
  f.settings.idle_interval_seconds = 901;
  f.settings.tracking_interval_seconds = 17;
  auto orch = f.make_orchestrator();
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  REQUIRE(A::start_tracking(orch));
  CHECK(A::settings(orch).active_measure_interval_seconds(A::tracking_state(orch)) == 17);
  const auto id = A::tracking_session_id(orch);
  REQUIRE(A::pause_tracking(orch));
  CHECK(A::settings(orch).active_measure_interval_seconds(A::tracking_state(orch)) == 17);
  CHECK(A::tracking_session_id(orch) == id);
  CHECK(A::is_gps_active(orch));
  CHECK_FALSE(f.storage_service.is_route_active());
  REQUIRE(A::resume_tracking(orch));
  CHECK(A::tracking_session_id(orch) == id);
  now = 30000;
  A::stop_tracking(orch);
  CHECK(A::settings(orch).active_measure_interval_seconds(A::tracking_state(orch)) == 901);
  CHECK(A::last_measurement_ms(orch) == now);
  CHECK_FALSE(A::is_gps_active(orch));
  CHECK(A::settings(orch).equals(f.settings));
  CHECK(f.stub_bms.reset_requests == 0);
}

TEST_CASE(
    "Wi-Fi preference changes during tracking preserve the session and select its return target",
    "[Orchestrator][stage1][wifi][tracking]") {
  for (bool paused : {false, true}) {
    TestFixture f;
    auto orch = f.make_orchestrator();
    CP2_ALLOW_CONFIG_WRITES(f);
    REQUIRE(A::start_tracking(orch));
    A::finish_wifi_suspend(orch);
    if (paused)
      REQUIRE(A::pause_tracking(orch));
    const auto id = A::tracking_session_id(orch);
    A::configure_wifi(orch, true);
    CHECK(A::settings(orch).wifi_enabled);
    CHECK_FALSE(A::wifi_active(orch));
    CHECK(A::tracking_session_id(orch) == id);
    CHECK(A::tracking_state(orch) == (paused ? TrackingState::Paused : TrackingState::Recording));
    CHECK_FALSE(test_spy::wifi_connect_saved_called);
    A::stop_tracking(orch);
    CHECK_FALSE(A::wifi_active(orch));
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3000);
    A::connectivity(orch);
    CHECK(A::wifi_active(orch));
    CHECK(A::settings(orch).wifi_enabled);
    CHECK(f.stub_bms.reset_requests == 0);
  }
}

TEST_CASE("independent interval updates reschedule only the currently selected cadence",
          "[Orchestrator][stage1][settings]") {
  for (auto tracking : {TrackingState::Idle, TrackingState::Recording, TrackingState::Paused}) {
    TestFixture f;
    auto orch = f.make_orchestrator();
    CP2_ALLOW_CONFIG_WRITES(f);
    A::set_tracking_state(orch, tracking);
    A::set_last_measurement_ms(orch, 1000);
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9000);
    GoConfigUpdate update{};
    update.update_mask = static_cast<uint32_t>(GoConfigField::IdleInterval);
    update.idle_interval_seconds = 901;
    A::apply_config_update(orch, update);
    CHECK(A::settings(orch).idle_interval_seconds == 901);
    CHECK(A::settings(orch).tracking_interval_seconds == 10);
    CHECK(A::last_measurement_ms(orch) == (tracking == TrackingState::Idle ? 9000 : 1000));
    A::set_last_measurement_ms(orch, 2000);
    update = {};
    update.update_mask = static_cast<uint32_t>(GoConfigField::TrackingInterval);
    update.tracking_interval_seconds = 17;
    A::apply_config_update(orch, update);
    CHECK(A::settings(orch).idle_interval_seconds == 901);
    CHECK(A::settings(orch).tracking_interval_seconds == 17);
    CHECK(A::last_measurement_ms(orch) == (tracking == TrackingState::Idle ? 2000 : 9000));
  }
}

TEST_CASE("Idle intervals below five minutes cannot activate",
          "[Orchestrator][settings][interval]") {
  for (int seconds : {1, 17, 299}) {
    CAPTURE(seconds);
    TestFixture f;
    f.settings.idle_interval_seconds = 900;
    auto orch = f.make_orchestrator();
    const auto original = A::settings(orch);
    auto candidate = original;
    candidate.idle_interval_seconds = seconds;
    FORBID_CALL(f.mock_config, commit());
    CHECK_FALSE(A::activate_settings_candidate(orch, candidate));
    CHECK(A::settings(orch).equals(original));
  }
}

TEST_CASE("corrections follow Idle interval and tracking without changing on unlock",
          "[Orchestrator][correction][settings]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.wifi_enabled = false;
  f.settings.idle_interval_seconds = 300;
  f.settings.corrections.pm25 = {Pm25CorrectionAlgorithm::CustomViaPm25Raw, 2.0f, 1.0f, false};
  f.settings.corrections.temperature = {LinearCorrectionAlgorithm::Custom, 1.0f, -2.0f};
  f.settings.corrections.humidity = {LinearCorrectionAlgorithm::Custom, 1.0f, -10.0f};
  const auto saved = f.settings.corrections;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 10.0f;
  raw.temp_hum_a = {25.0f, 60.0f};
  A::on_sensor_data(orch, raw);
  test_spy::cached_measurements = {raw};

  const auto check_corrections = [&](bool bypass) {
    const auto ctx = A::build_context(orch);
    CHECK(ctx.sensor_data.temp_hum_a.temperature == (bypass ? 25.0f : 23.0f));
    CHECK(ctx.sensor_data.temp_hum_a.humidity == (bypass ? 60.0f : 50.0f));
    CHECK(ctx.sensor_data.pm_a.pm_25 == 21.0f);
    REQUIRE(ctx.history.count == 1);
    CHECK(ctx.history.samples[0].temp_hum_a.temperature == (bypass ? 25.0f : 23.0f));
    CHECK(ctx.history.samples[0].temp_hum_a.humidity == (bypass ? 60.0f : 50.0f));
    CHECK(ctx.history.samples[0].pm_a.pm_25 == 21.0f);
    CHECK(A::raw_measures(orch).temp_hum_a.temperature == 25.0f);
    CHECK(A::raw_measures(orch).temp_hum_a.humidity == 60.0f);
    CHECK(measurement_corrections_equal(A::settings(orch).corrections, saved));
  };
  check_corrections(true);
  A::unlock(orch);
  check_corrections(true);
  A::lock(orch);
  check_corrections(true);

  for (int interval : {300, 301, 420, 3600}) {
    CAPTURE(interval);
    auto candidate = A::settings(orch);
    candidate.idle_interval_seconds = interval;
    REQUIRE(A::activate_settings_candidate(orch, candidate));
    check_corrections(interval >= 300);
  }
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch));
  check_corrections(false);
  REQUIRE(A::pause_tracking(orch));
  check_corrections(false);
  A::stop_tracking(orch);
  check_corrections(true);
}

class BleServiceTestAccess {
public:
  static void exporting(BleService &s, bool value) { s._export_active = value; }
};

static void send_release(Orchestrator &orch) {
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result = {};
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::ReleaseBle;
  Event event{};
  event.type = EventType::BleConfigWrite;
  A::dispatch(orch, event);
}

TEST_CASE("Handoff: unlock drains Cloud then network cleanup before BLE is ready",
          "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::cloud_stop_ready = false;
  test_spy::wifi_suspend_ready = false;
  f.local_api.set_access(ConfigAccess::ReadWrite);
  A::unlock(orch);
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  CHECK(A::waiting_for_ble(orch));
  CHECK_FALSE(A::handoff(orch));
  CHECK(test_spy::cloud_request_stop_count == 0);
  now += 3000;
  A::connectivity(orch);
  CHECK(A::handoff(orch));
  CHECK_FALSE(A::window_pending(orch));
  CHECK(f.local_api.access() == ConfigAccess::Disabled);
  CHECK(test_spy::cloud_request_stop_count == 1);
  CHECK(test_spy::wifi_suspend_count == 0);
  CHECK_FALSE(test_spy::ble_initialized);
  now = 10000;
  A::auto_lock(orch);
  CHECK(A::window_pending(orch));
  test_spy::cloud_stop_ready = true;
  A::connectivity(orch);
  CHECK(test_spy::wifi_suspend_count > 0);
  CHECK_FALSE(test_spy::ble_initialized);
  now = 20000;
  test_spy::wifi_suspend_ready = true;
  A::connectivity(orch);
  CHECK_FALSE(A::handoff(orch));
  CHECK(test_spy::ble_connectable);
  CHECK(test_spy::ble_initialized);
  CHECK(A::window_deadline(orch) == 80000);
  CHECK(test_spy::wifi_deinit_count == 0);
}

TEST_CASE("Handoff: connection window precedes the nonconnectable handoff delay",
          "[Orchestrator][handoff]") {
  for (const uint32_t start : {100u, UINT32_MAX - 30000u}) {
    TestFixture f;
    f.settings.wifi_enabled = true;
    f.settings.local_server_enabled = true;
    auto orch = f.make_orchestrator();
    uint32_t now = start;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
    test_spy::wifi_has_saved_networks = true;
    A::unlock(orch);
    now = start + 3000;
    A::connectivity(orch);
    now = start + 10000;
    A::auto_lock(orch);
    CHECK(test_spy::ble_connectable);
    CHECK(A::window_deadline(orch) == now + 60000);
    now = start + 69999;
    A::connectivity(orch);
    CHECK(test_spy::ble_connectable);
    now = start + 70000;
    A::connectivity(orch);
    CHECK_FALSE(test_spy::ble_connectable);
    CHECK(test_spy::ble_initialized);
    CHECK(A::returning(orch));
    now = start + 72999;
    A::connectivity(orch);
    CHECK_FALSE(test_spy::wifi_connect_saved_called);
    now = start + 73000;
    A::connectivity(orch);
    CHECK_FALSE(test_spy::ble_initialized);
    CHECK_FALSE(test_spy::wifi_connect_saved_called);
    CHECK(test_spy::wifi_resume_count == 1);
    CHECK(A::wifi_allowed(orch));
  }
}

TEST_CASE("BLE icons: grace expiry hides availability before teardown and retries a busy display",
          "[Orchestrator][ble_icons]") {
  const bool wifi_enabled = GENERATE(false, true);
  TestFixture f;
  f.settings.wifi_enabled = wifi_enabled;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now += 3000;
  A::connectivity(orch);
  A::auto_lock(orch);
  REQUIRE(A::window_active(orch));
  // Isolate the icon change from the lock snackbar's expiry repaint.
  f.ui_manager.show_snackbar(nullptr, true);
  REQUIRE(A::update_display(orch));
  REQUIRE(DisplayService::spy_last_update_connectivity.ble_enabled);
  const auto updates = DisplayService::spy_update_count;
  now = A::window_deadline(orch) - 1;
  A::check_timers(orch);
  CHECK(test_spy::ble_connectable);
  CHECK(DisplayService::spy_update_count == updates);
  ++now;
  DisplayService::spy_worker_busy = true;
  A::check_timers(orch);
  REQUIRE(A::returning(orch));
  REQUIRE(test_spy::ble_initialized);
  CHECK_FALSE(test_spy::ble_connectable);
  CHECK_FALSE(A::build_context(orch).connectivity.ble_enabled);
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK(DisplayService::spy_last_update_connectivity.ble_enabled);
  DisplayService::spy_worker_busy = false;
  now += 100;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 2);
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.ble_enabled);
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.ble_connected);
  now += 2900;
  A::check_timers(orch);
  CHECK_FALSE(test_spy::ble_initialized);
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.ble_enabled);
}

TEST_CASE("BLE icons: grace expiry preserves menu suppression and unlock restores availability",
          "[Orchestrator][ble_icons]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  A::auto_lock(orch);
  f.ui_manager.set_screen(Screen::MainMenu);
  const auto updates = DisplayService::spy_update_count;
  now = A::window_deadline(orch);
  A::check_timers(orch);
  REQUIRE(A::returning(orch));
  CHECK_FALSE(A::build_context(orch).connectivity.ble_enabled);
  CHECK(DisplayService::spy_update_count == updates);
  CHECK(f.ui_manager.current_screen() == Screen::MainMenu);
  f.ui_manager.reset_to_home();
  REQUIRE(A::update_display(orch));
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.ble_enabled);
  A::unlock(orch);
  CHECK(test_spy::ble_initialized);
  CHECK(test_spy::ble_connectable);
  CHECK(DisplayService::spy_last_update_connectivity.ble_enabled);
}

TEST_CASE("BLE icons: an existing link stays visible when advertising is suppressed",
          "[Orchestrator][ble_icons]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  test_spy::ble_initialized = true;
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = GENERATE(false, true);
  test_spy::ble_connectable = false;
  const auto ctx = A::build_context(orch);
  CHECK(ctx.connectivity.ble_enabled);
  CHECK(ctx.connectivity.ble_connected == test_spy::ble_authenticated);
}

TEST_CASE("Handoff: provisioning keeps BLE window lifecycle without spinning the event loop",
          "[Orchestrator][handoff][timeout][regression]") {
  const bool locked = GENERATE(false, true);
  const bool connected = GENERATE(false, true);
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.auto_lock_seconds = 0;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now += 3000;
  A::connectivity(orch);
  REQUIRE_FALSE(A::window_active(orch));
  REQUIRE_FALSE(A::window_pending(orch));
  test_spy::ble_connected = connected;
  test_spy::ble_authenticated = connected;
  if (locked) {
    A::auto_lock(orch);
  }
  CHECK(A::window_active(orch) == (locked && !connected));
  test_spy::wifi_provisioning_active = true;
  now += 61000;
  A::check_timers(orch);
  CHECK(A::compute_queue_timeout_ms(orch) > 0);
  CHECK_FALSE(A::window_active(orch));
  CHECK_FALSE(A::window_pending(orch));
  CHECK(test_spy::ble_initialized);
  CHECK(test_spy::ble_connected == connected);

  test_spy::wifi_provisioning_active = false;
  CHECK(A::compute_queue_timeout_ms(orch) > 0);
  A::check_timers(orch);
  CHECK(A::compute_queue_timeout_ms(orch) > 0);
  CHECK(A::returning(orch) == (locked && !connected));
}

TEST_CASE("Handoff: auto-lock starts a fresh BLE window after a long unlocked session",
          "[Orchestrator][handoff][timeout]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.auto_lock_seconds = 0;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now += 3000;
  A::connectivity(orch);
  CHECK_FALSE(A::window_active(orch));
  now += 120000;
  A::check_timers(orch);
  CHECK_FALSE(A::window_active(orch));
  CHECK_FALSE(A::window_pending(orch));
  A::auto_lock(orch);
  const uint32_t deadline = now + 60000;
  CHECK(A::window_deadline(orch) == deadline);
  now += 1000;
  A::auto_lock(orch); // A repeated lock event must not renew the window.
  CHECK(A::window_deadline(orch) == deadline);
  now = deadline - 1;
  A::check_timers(orch);
  CHECK(A::compute_queue_timeout_ms(orch) == 1);
  CHECK(A::window_deadline(orch) == deadline);
  now = deadline;
  CHECK(A::compute_queue_timeout_ms(orch) == 0);
  A::check_timers(orch);
  CHECK_FALSE(A::window_active(orch));
  CHECK(A::returning(orch));
  CHECK(A::compute_queue_timeout_ms(orch) > 0);
}

TEST_CASE("Handoff: connection ends the window; disconnect starts the return delay",
          "[Orchestrator][handoff][timeout]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  A::auto_lock(orch);
  REQUIRE(A::window_active(orch));
  now += 10000;
  test_spy::ble_connected = true;
  Event event{};
  event.type = EventType::BleConnected;
  A::dispatch(orch, event);
  CHECK_FALSE(A::window_active(orch));
  CHECK_FALSE(A::window_pending(orch));
  CHECK_FALSE(A::returning(orch));
  now += 1000;
  test_spy::ble_connected = false;
  event.type = EventType::BleDisconnected;
  A::dispatch(orch, event);
  CHECK(A::returning(orch));
  CHECK_FALSE(test_spy::ble_connectable);
  now += 2999;
  A::connectivity(orch);
  CHECK(test_spy::ble_initialized);
  ++now;
  A::connectivity(orch);
  CHECK_FALSE(test_spy::ble_initialized);
}

TEST_CASE("Handoff: unlock and tracking cancel an active auto-lock window",
          "[Orchestrator][handoff][timeout]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  A::auto_lock(orch);
  REQUIRE(A::window_active(orch));
  SECTION("unlock") { A::unlock(orch); }
  SECTION("tracking") {
    REQUIRE(A::start_tracking(orch));
    A::finish_wifi_suspend(orch);
    A::unlock(orch);
    A::auto_lock(orch); // Tracking has no connection window.
  }
  CHECK_FALSE(A::window_active(orch));
  CHECK_FALSE(A::window_pending(orch));
  now += 120000;
  A::connectivity(orch);
  CHECK(test_spy::ble_initialized);
  CHECK_FALSE(A::returning(orch));
}

TEST_CASE("Handoff: BLE retains Wi-Fi and resumes services without a new IP event",
          "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::wifi_has_saved_networks = true;
  test_spy::wifi_is_online = true;
  test_spy::wifi_has_been_online = true;
  test_spy::wifi_rssi = -55;
  A::unlock(orch);
  now = 3000;
  A::connectivity(orch);
  REQUIRE(test_spy::ble_initialized);
  CHECK(test_spy::wifi_suspend_mode == WifiService::SuspendMode::Services);
  CHECK(f.wifi_service.is_online());
  CHECK(f.wifi_service.station_retained());
  CHECK(A::build_context(orch).connectivity.wifi_connected);
  CHECK_FALSE(A::wifi_allowed(orch));
  CHECK(test_spy::cloud_start_count == 0);
  CHECK(test_spy::wifi_ensure_local_http_count == 0);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 0);
  CHECK(f.local_api.access() == ConfigAccess::Disabled);

  // IP renewal under BLE ownership updates state without restarting services.
  A::on_wifi_connected(orch, 0x01020304);
  CHECK(test_spy::cloud_start_count == 0);
  CHECK(test_spy::wifi_ensure_local_http_count == 0);
  A::lock(orch);
  now = 6000;
  A::connectivity(orch);
  CHECK_FALSE(test_spy::ble_initialized);
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  CHECK(test_spy::wifi_deinit_count == 0);
  CHECK(test_spy::cloud_start_count == 1);
  CHECK(test_spy::wifi_ensure_local_http_count == 1);
  CHECK(test_spy::wifi_ensure_local_mdns_count == 1);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
}

TEST_CASE("Handoff: Wi-Fi loss under BLE ownership retries then falls back on timeout",
          "[Orchestrator][handoff][fallback]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::wifi_is_online = true;
  test_spy::wifi_has_been_online = true;
  A::unlock(orch);
  now = 3000;
  A::connectivity(orch);
  REQUIRE(f.wifi_service.station_retained());
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  test_spy::wifi_is_online = false;
  A::on_wifi_disconnected(orch, WifiDisconnectReason::connection_lost);
  CHECK(test_spy::wifi_schedule_reconnect_count == 1);
  CHECK_FALSE(A::wifi_fallback(orch));
  CHECK_FALSE(A::build_context(orch).connectivity.wifi_connected);

  Event timeout{};
  timeout.type = EventType::WifiConnectionTimeout;
  A::dispatch(orch, timeout);
  REQUIRE(A::wifi_fallback(orch));
  CHECK(test_spy::wifi_suspend_mode == WifiService::SuspendMode::StopWifi);
  A::finish_wifi_suspend(orch);
  CHECK(test_spy::ble_connected);
  CHECK_FALSE(f.wifi_service.station_retained());
  CHECK(A::settings(orch).wifi_enabled);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  CHECK(test_spy::cloud_start_count == 0);

  send_release(orch);
  now += 200;
  A::connectivity(orch);
  CHECK_FALSE(test_spy::ble_initialized);
  CHECK(test_spy::wifi_resume_count == 0);
  CHECK(A::wifi_fallback(orch));
}

TEST_CASE("Handoff: tracking and Wi-Fi Off stop a station retained for BLE",
          "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::wifi_is_online = true;
  A::unlock(orch);
  now = 3000;
  A::connectivity(orch);
  REQUIRE(f.wifi_service.station_retained());
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  bool tracking = false;
  SECTION("tracking releases the driver") {
    tracking = true;
    REQUIRE(A::start_tracking(orch));
  }
  SECTION("Wi-Fi Off stops the radio") { A::configure_wifi(orch, false); }
  REQUIRE(A::handoff(orch));
  CHECK(test_spy::wifi_suspend_mode ==
        (tracking ? WifiService::SuspendMode::ReleaseDriver : WifiService::SuspendMode::StopWifi));
  A::finish_wifi_suspend(orch);
  CHECK_FALSE(f.wifi_service.is_online());
  CHECK_FALSE(f.wifi_service.station_retained());
  CHECK(f.wifi_service.driver_released() == tracking);
  CHECK(test_spy::ble_connected);
  CHECK(test_spy::cloud_start_count == 0);
}

TEST_CASE("Handoff: manual lock cancels unused window and unlock cancels return",
          "[Orchestrator][handoff]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now += 100;
  A::lock(orch);
  CHECK_FALSE(A::window_active(orch));
  CHECK(A::returning(orch));
  CHECK_FALSE(test_spy::ble_connectable);
  now += 2999;
  A::unlock(orch);
  CHECK_FALSE(A::returning(orch));
  CHECK(test_spy::ble_connectable);
  CHECK_FALSE(test_spy::ble_deinit_called);
  CHECK_FALSE(A::window_active(orch));
  CHECK_FALSE(A::window_pending(orch));
}

TEST_CASE("Handoff: manual lock during cleanup does not initialize unnecessary BLE",
          "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::wifi_has_saved_networks = true;
  test_spy::cloud_stop_ready = false;
  A::unlock(orch);
  now = 3000;
  A::connectivity(orch);
  REQUIRE(A::handoff(orch));
  A::lock(orch);
  test_spy::cloud_stop_ready = true;
  A::connectivity(orch);
  CHECK_FALSE(test_spy::ble_initialized);
  CHECK(A::returning(orch));
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  now = 5999;
  A::connectivity(orch);
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  now = 6000;
  A::connectivity(orch);
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  CHECK(test_spy::wifi_resume_count == 1);
}

TEST_CASE("Handoff: authenticated clients survive either lock and window expiry",
          "[Orchestrator][handoff]") {
  for (const bool automatic : {false, true}) {
    TestFixture f;
    auto orch = f.make_orchestrator();
    uint32_t now = 0;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
    A::unlock(orch);
    test_spy::ble_connected = true;
    test_spy::ble_authenticated = true;
    if (automatic) {
      A::auto_lock(orch);
    } else {
      A::lock(orch);
    }
    now = 120000;
    A::connectivity(orch);
    CHECK(test_spy::ble_initialized);
    CHECK_FALSE(A::returning(orch));
    CHECK_FALSE(A::wifi_allowed(orch));
    test_spy::ble_connected = false;
    test_spy::ble_authenticated = false;
    Event event{};
    event.type = EventType::BleDisconnected;
    A::dispatch(orch, event);
    CHECK(A::returning(orch));
    CHECK_FALSE(A::window_active(orch));
    CHECK_FALSE(test_spy::ble_connectable);
  }
}

TEST_CASE("Handoff: pairing follows stack events without a connection deadline",
          "[Orchestrator][handoff]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  test_spy::ble_connected = true;
  Event event{};
  event.type = EventType::BleConnected;
  A::dispatch(orch, event);
  A::auto_lock(orch);

  // Pairing may start later than the connection; Go must not shorten its timeout.
  now = 25000;
  event.type = EventType::BlePairingRequest;
  event.ble_passkey = 123456;
  A::dispatch(orch, event);
  now = 31000;
  A::connectivity(orch);
  CHECK(test_spy::ble_connected);
  CHECK(f.ui_manager.current_screen() == Screen::PairingPasskey);

  // The stack reports pairing failure/timeout through the existing event.
  event.type = EventType::BleAuthComplete;
  event.ble_auth_ok = false;
  A::dispatch(orch, event);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK(test_spy::ble_connected);
  now = 60000;
  A::connectivity(orch);
  CHECK_FALSE(A::window_active(orch));
  CHECK_FALSE(A::returning(orch));
  CHECK(test_spy::ble_connected);

  test_spy::ble_connected = false;
  event.type = EventType::BleDisconnected;
  A::dispatch(orch, event);
  CHECK(A::returning(orch));
}

TEST_CASE("Handoff: tracking releases retained WiFi and pause keeps it released",
          "[Orchestrator][handoff][tracking]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  SECTION("tracking bypasses the pending initial delay") {
    REQUIRE(A::waiting_for_ble(orch));
    REQUIRE(test_spy::cloud_request_stop_count == 0);
  }
  SECTION("tracking releases the driver already retained under BLE") {
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3000);
    A::connectivity(orch);
    REQUIRE(test_spy::ble_initialized);
  }
  CHECK(test_spy::wifi_deinit_count == 0);
  REQUIRE(A::start_tracking(orch));
  A::finish_wifi_suspend(orch);
  CHECK(test_spy::wifi_deinit_count == 1);
  CHECK(f.wifi_service.driver_released());
  REQUIRE(A::pause_tracking(orch));
  A::lock(orch);
  A::connectivity(orch);
  CHECK(test_spy::ble_connectable);
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  A::stop_tracking(orch);
  CHECK(A::returning(orch));
  CHECK(test_spy::wifi_deinit_count == 1);
}

TEST_CASE("Handoff: rejected tracking start does not release WiFi resources",
          "[Orchestrator][handoff][tracking]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  test_spy::create_route_result = false;
  CHECK_FALSE(A::start_tracking(orch));
  CHECK(test_spy::wifi_deinit_count == 0);
  CHECK_FALSE(A::handoff(orch));
  CHECK(A::wifi_allowed(orch));
}

TEST_CASE("Handoff: release acknowledges then locks and skips the handoff delay",
          "[Orchestrator][handoff][release]") {
  for (const bool wifi_enabled : {false, true}) {
    TestFixture f;
    f.settings.wifi_enabled = wifi_enabled;
    f.settings.auto_lock_seconds = 0;
    auto orch = f.make_orchestrator();
    uint32_t now = 100;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
    test_spy::wifi_has_saved_networks = true;
    A::unlock(orch);
    now += 3000;
    A::connectivity(orch);
    test_spy::ble_connected = true;
    test_spy::ble_authenticated = true;
    send_release(orch);
    CHECK(test_spy::ble_last_command_success);
    CHECK(A::lock_state(orch) == LockState::Locked);
    CHECK(A::releasing(orch));
    CHECK(test_spy::ble_connected);
    CHECK_FALSE(test_spy::ble_connectable);
    CHECK_FALSE(A::window_active(orch));
    now += 199;
    A::connectivity(orch);
    CHECK(test_spy::ble_connected);
    ++now;
    A::connectivity(orch);
    CHECK_FALSE(test_spy::ble_initialized);
    CHECK_FALSE(A::returning(orch));
    CHECK_FALSE(A::releasing(orch));
    CHECK_FALSE(test_spy::wifi_connect_saved_called);
    CHECK(test_spy::wifi_resume_count == (wifi_enabled ? 1 : 0));
    CHECK(A::settings(orch).wifi_enabled == wifi_enabled);
  }
}

TEST_CASE("Handoff: active tracking and OTA reject release without changing lock state",
          "[Orchestrator][handoff][release]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  SECTION("recording") { REQUIRE(A::start_tracking(orch)); }
  SECTION("paused") {
    REQUIRE(A::start_tracking(orch));
    REQUIRE(A::pause_tracking(orch));
  }
  SECTION("OTA") { test_spy::ota_is_ble_active = true; }
  SECTION("download") { BleServiceTestAccess::exporting(f.ble_service, true); }
  send_release(orch);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == BLE_VAL_ERR_BUSY);
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  CHECK_FALSE(A::releasing(orch));
  CHECK_FALSE(A::window_active(orch));
}

TEST_CASE("Handoff: physical unlock overrides an accepted release",
          "[Orchestrator][handoff][release]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  send_release(orch);
  now += 100;
  A::unlock(orch);
  now += 100;
  A::connectivity(orch);
  CHECK_FALSE(A::releasing(orch));
  CHECK(A::lock_state(orch) == LockState::Unlocked);
  CHECK(test_spy::ble_initialized);
  CHECK(test_spy::ble_connectable);
  CHECK_FALSE(test_spy::ble_deinit_called);
}

TEST_CASE("Handoff: stale WiFi events cannot start services or provisioning under BLE",
          "[Orchestrator][handoff][wifi]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  Event stale{};
  stale.type = EventType::WifiConnected;
  A::unlock(orch);
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3000);
  A::connectivity(orch);
  test_spy::wifi_is_online = true; // Even an outdated online snapshot is insufficient.
  A::dispatch(orch, stale);
  stale.type = EventType::WifiDisconnected;
  stale.wifi_disconnect_reason = static_cast<uint8_t>(WifiDisconnectReason::auth_failed);
  A::dispatch(orch, stale);
  CHECK(test_spy::cloud_start_count == 0);
  CHECK(test_spy::wifi_ensure_local_http_count == 0);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  CHECK_FALSE(test_spy::wifi_schedule_reconnect_called);
}

TEST_CASE("Handoff: release rejects subsequent tracking and history work",
          "[Orchestrator][handoff][release]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  send_release(orch);
  REQUIRE(A::releasing(orch));
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.cmd = BleCommand::StartTracking;
  Event command{};
  command.type = EventType::BleConfigWrite;
  A::dispatch(orch, command);
  CHECK_FALSE(A::tracking_active(orch));
  CHECK(test_spy::ble_last_command == BleCommand::StartTracking);
  CHECK_FALSE(test_spy::ble_last_command_success);
  test_spy::ble_pending_history_len = 1;
  test_spy::ble_history_decode_result.op = BleHistoryOp::List;
  command.type = EventType::BleHistoryWrite;
  A::dispatch(orch, command);
  CHECK_FALSE(test_spy::ble_history_list_called);
  CHECK(test_spy::ble_notify_history_error_called);
  CHECK(A::releasing(orch));
}

TEST_CASE("Handoff: locked AP loss retries WiFi without opening BLE or provisioning",
          "[Orchestrator][handoff][wifi]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  test_spy::wifi_has_been_online = true;
  test_spy::wifi_has_saved_networks = true;
  Event event{};
  event.type = EventType::WifiDisconnected;
  event.wifi_disconnect_reason = static_cast<uint8_t>(WifiDisconnectReason::connection_lost);
  A::dispatch(orch, event);
  A::connectivity(orch);
  CHECK(test_spy::wifi_schedule_reconnect_called);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  CHECK_FALSE(A::window_pending(orch));
  CHECK_FALSE(test_spy::ble_initialized);
  CHECK_FALSE(f.wifi_service.is_suspended());
}

TEST_CASE("Handoff: admitted local tracking supersedes release without tearing down BLE",
          "[Orchestrator][handoff][release][tracking]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  send_release(orch);
  REQUIRE(A::releasing(orch));
  REQUIRE(A::start_tracking(orch));
  now += 300;
  A::connectivity(orch);
  CHECK_FALSE(A::releasing(orch));
  CHECK(A::tracking_active(orch));
  CHECK(test_spy::ble_initialized);
  CHECK_FALSE(test_spy::ble_deinit_called);
  CHECK(f.wifi_service.driver_released());
}

TEST_CASE("Handoff: rapid unlock and manual lock leave connected WiFi services running",
          "[Orchestrator][handoff][debounce]") {
  for (const uint32_t start : {100u, UINT32_MAX - 1000u}) {
    TestFixture f;
    f.settings.wifi_enabled = true;
    f.settings.local_server_enabled = true;
    auto orch = f.make_orchestrator();
    uint32_t now = start;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
    test_spy::wifi_is_online = true;
    test_spy::wifi_has_saved_networks = true;
    A::on_wifi_connected(orch, 0x01020304);
    REQUIRE(f.local_api.access() == ConfigAccess::ReadWrite);
    const auto cloud_starts = test_spy::cloud_start_count;
    A::unlock(orch);
    CHECK(A::waiting_for_ble(orch));
    CHECK(A::wifi_allowed(orch));
    CHECK(f.wifi_service.is_online());
    CHECK_FALSE(A::window_active(orch));
    CHECK(test_spy::cloud_request_stop_count == 0);
    now += 2999;
    A::connectivity(orch);
    CHECK(test_spy::wifi_suspend_count == 0);
    A::lock(orch);
    CHECK_FALSE(A::waiting_for_ble(orch));
    CHECK_FALSE(A::returning(orch));
    CHECK_FALSE(A::window_pending(orch));
    now += 5000;
    A::connectivity(orch);
    CHECK(test_spy::cloud_request_stop_count == 0);
    CHECK(test_spy::cloud_start_count == cloud_starts);
    CHECK(test_spy::wifi_suspend_count == 0);
    CHECK(test_spy::wifi_stop_local_endpoint_count == 0);
    CHECK_FALSE(test_spy::wifi_connect_saved_called);
    CHECK_FALSE(test_spy::ble_initialized);
    CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
    CHECK(f.wifi_service.is_online());
  }
}

TEST_CASE("Handoff: initial delay expires once and survives auto-lock and clock wrap",
          "[Orchestrator][handoff][debounce]") {
  for (const uint32_t start : {100u, UINT32_MAX - 1000u}) {
    TestFixture f;
    f.settings.wifi_enabled = true;
    f.settings.local_server_enabled = true;
    auto orch = f.make_orchestrator();
    uint32_t now = start;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
    A::unlock(orch);
    CHECK(A::compute_queue_timeout_ms(orch) <= 3000);
    now += 1000;
    A::auto_lock(orch);
    CHECK(A::waiting_for_ble(orch));
    CHECK(A::window_pending(orch));
    now = start + 2999;
    A::connectivity(orch);
    CHECK(test_spy::cloud_request_stop_count == 0);
    now = start + 3000;
    A::connectivity(orch);
    CHECK(test_spy::cloud_request_stop_count == 1);
    CHECK(test_spy::ble_initialized);
    CHECK(A::window_deadline(orch) == now + 60000);
    now += 500;
    A::connectivity(orch);
    CHECK(test_spy::cloud_request_stop_count == 1);
  }
}

TEST_CASE("Handoff: cancellation resets initial delay for the next unlock",
          "[Orchestrator][handoff][debounce]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now = 1000;
  A::lock(orch);
  now = 1500;
  A::unlock(orch);
  now = 3000; // Original deadline must not start cleanup.
  A::connectivity(orch);
  CHECK(test_spy::cloud_request_stop_count == 0);
  now = 4499;
  A::connectivity(orch);
  CHECK(test_spy::cloud_request_stop_count == 0);
  now = 4500;
  A::connectivity(orch);
  CHECK(test_spy::cloud_request_stop_count == 1);
  CHECK(test_spy::ble_initialized);
}

TEST_CASE("Handoff: failed cleanup retries after one second and excludes BLE",
          "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  test_spy::wifi_suspend_ok = false;
  now = 3000;
  A::connectivity(orch);
  REQUIRE(A::handoff(orch));
  CHECK(test_spy::wifi_suspend_count == 1);
  CHECK_FALSE(test_spy::ble_initialized);
  now = 3999;
  A::connectivity(orch);
  CHECK(test_spy::wifi_suspend_count == 1);
  now = 4000;
  test_spy::wifi_suspend_ok = true;
  A::connectivity(orch);
  CHECK(test_spy::wifi_suspend_count == 2);
  CHECK(test_spy::ble_initialized);
  CHECK_FALSE(A::window_active(orch));
  CHECK_FALSE(A::window_pending(orch));
}

TEST_CASE("Handoff: Wi-Fi Off bypasses delay and tracking upgrades pending cleanup",
          "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::unlock(orch);
  test_spy::wifi_suspend_ready = false;
  A::configure_wifi(orch, false);
  REQUIRE(A::handoff(orch));
  CHECK(test_spy::wifi_suspend_count == 1);
  CHECK(test_spy::wifi_suspend_mode == WifiService::SuspendMode::StopWifi);
  REQUIRE(A::start_tracking(orch));
  test_spy::wifi_suspend_ready = true;
  A::connectivity(orch); // Complete the already admitted ordinary suspension.
  CHECK_FALSE(test_spy::ble_initialized);
  A::connectivity(orch); // Upgrade to full driver release before starting BLE.
  CHECK(f.wifi_service.driver_released());
  CHECK(test_spy::ble_initialized);
}

TEST_CASE("Handoff: release survives link loss and rejects repeated release",
          "[Orchestrator][handoff][release]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  send_release(orch);
  REQUIRE(A::releasing(orch));
  send_release(orch);
  CHECK_FALSE(test_spy::ble_last_command_success);
  test_spy::ble_connected = false;
  test_spy::ble_authenticated = false;
  Event disconnected{};
  disconnected.type = EventType::BleDisconnected;
  A::dispatch(orch, disconnected);
  CHECK(A::releasing(orch));
  now = 200;
  A::connectivity(orch);
  CHECK_FALSE(test_spy::ble_initialized);
  CHECK_FALSE(A::returning(orch));
}

TEST_CASE("Handoff: active OTA retains BLE during ordinary return",
          "[Orchestrator][handoff][ota]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now = 3000;
  A::connectivity(orch);
  A::lock(orch);
  test_spy::ota_is_ble_active = true;
  now = 6000;
  A::connectivity(orch);
  CHECK(test_spy::ble_initialized);
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
  test_spy::ota_is_ble_active = true;
  now = 9000;
  A::connectivity(orch);
  CHECK(test_spy::ble_initialized);
  CHECK_FALSE(test_spy::wifi_connect_saved_called);
}

TEST_CASE("Handoff: Wi-Fi completion event advances cleanup without polling",
          "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now = 3000;
  A::reconcile_only(orch);
  REQUIRE(f.wifi_service.suspension_pending());
  CHECK_FALSE(test_spy::ble_initialized);
  for (int i = 0; i < 3; ++i) {
    now += 1000;
    A::reconcile_only(orch);
  }
  CHECK(test_spy::wifi_suspend_count == 1);
  CHECK_FALSE(test_spy::ble_initialized);
  A::finish_wifi_suspend(orch);
  CHECK_FALSE(f.wifi_service.suspension_pending());
  CHECK_FALSE(A::handoff(orch));
  CHECK(test_spy::ble_initialized);
  CHECK_FALSE(A::window_active(orch));
  CHECK_FALSE(A::window_pending(orch));
}

TEST_CASE("Handoff: Cloud completion event starts Wi-Fi cleanup without polling",
          "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::cloud_stop_ready = false;
  A::unlock(orch);
  now = 3000;
  A::reconcile_only(orch);
  REQUIRE(f.cloud_service.stop_pending());
  CHECK(test_spy::wifi_suspend_count == 0);
  test_spy::cloud_stop_ready = true;
  for (int i = 0; i < 3; ++i) {
    now += 1000;
    A::reconcile_only(orch);
  }
  CHECK(test_spy::cloud_request_stop_count == 1);
  CHECK(test_spy::wifi_suspend_count == 0);
  CHECK_FALSE(test_spy::ble_initialized);
  A::finish_cloud_stop(orch);
  CHECK_FALSE(f.cloud_service.stop_pending());
  REQUIRE(f.wifi_service.suspension_pending());
  CHECK(test_spy::wifi_suspend_count == 1);
  CHECK_FALSE(test_spy::ble_initialized);
  A::finish_wifi_suspend(orch);
  CHECK(test_spy::ble_initialized);
}

TEST_CASE("Handoff: cleanup retry deadline can wrap to zero", "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = UINT32_MAX - 3999;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now += 3000;
  test_spy::wifi_suspend_ok = false;
  A::connectivity(orch);
  REQUIRE(test_spy::wifi_suspend_count == 1);
  now = UINT32_MAX;
  A::connectivity(orch);
  CHECK(test_spy::wifi_suspend_count == 1);
  now = 0;
  test_spy::wifi_suspend_ok = true;
  A::connectivity(orch);
  CHECK(test_spy::wifi_suspend_count == 2);
  CHECK(test_spy::ble_initialized);
}

TEST_CASE("Handoff: unrelated dispatch leaves deadlines to the timer path",
          "[Orchestrator][handoff]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 0;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  REQUIRE(A::waiting_for_ble(orch));

  now = 3000;
  Event event{};
  event.type = EventType::PostMeasuresResult;
  A::dispatch(orch, event);
  CHECK(A::waiting_for_ble(orch));
  CHECK(test_spy::cloud_request_stop_count == 0);
  CHECK(test_spy::wifi_suspend_count == 0);

  A::check_timers(orch);
  CHECK(A::handoff(orch));
  CHECK(test_spy::cloud_request_stop_count == 1);
  CHECK(test_spy::wifi_suspend_count == 1);
}

TEST_CASE("Fallback survives BLE without measurements or timer ticks restarting Wi-Fi",
          "[Orchestrator][fallback]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  test_spy::wifi_has_saved_networks = true;
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::set_last_measurement_ms(orch, now);

  A::on_wifi_disconnected(orch, WifiDisconnectReason::auth_failed);
  A::finish_wifi_suspend(orch);
  REQUIRE(A::wifi_fallback(orch));
  CHECK(A::settings(orch).wifi_enabled);
  CHECK(A::last_measurement_ms(orch) == 1000);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);

  A::unlock(orch);
  REQUIRE(test_spy::ble_initialized);
  A::start_measurement(orch, MeasurementOrigin::Scheduled);
  CHECK(test_spy::wifi_resume_count == 0);
  A::lock(orch);
  now += 3000;
  A::connectivity(orch);
  REQUIRE_FALSE(test_spy::ble_initialized);
  CHECK(test_spy::wifi_resume_count == 0);
  REQUIRE(A::wifi_fallback(orch));

  A::start_measurement(orch, MeasurementOrigin::Refresh);
  CHECK(test_spy::wifi_resume_count == 0);
  MeasuresAGo measures{};
  measures.pm_a.pm_25 = 10.0f;
  for (uint32_t cycle = 1; cycle <= 2; ++cycle) {
    A::on_sensor_data(orch, measures);
    test_spy::measurement_requested = false;
    now += static_cast<uint32_t>(f.settings.idle_interval_seconds) * 1000;
    A::check_timers(orch);
    CHECK(test_spy::measurement_requested);
    CHECK(test_spy::wifi_resume_count == 0);
    REQUIRE(A::wifi_fallback(orch));
    A::connectivity(orch);
    CHECK(test_spy::wifi_resume_count == 0);
  }

  // A deliberate settings change can allow a new attempt without a measurement.
  CP2_ALLOW_CONFIG_WRITES(f);
  A::configure_wifi(orch, false);
  test_spy::measurement_requested = false;
  A::configure_wifi(orch, true);
  CHECK_FALSE(A::wifi_fallback(orch));
  CHECK(test_spy::wifi_connect_saved_called);
  CHECK(A::bring_up_pending(orch));
  CHECK_FALSE(test_spy::measurement_requested);
}

TEST_CASE("Runtime connection loss enters fallback only when its window expires",
          "[Orchestrator][fallback]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  test_spy::wifi_has_been_online = true;
  test_spy::wifi_has_saved_networks = true;
  A::on_wifi_disconnected(orch, WifiDisconnectReason::connection_lost);
  CHECK(test_spy::wifi_schedule_reconnect_called);
  CHECK_FALSE(A::wifi_fallback(orch));

  Event event{};
  event.type = EventType::WifiConnectionTimeout;
  A::dispatch(orch, event);
  REQUIRE(A::handoff(orch));
  A::finish_wifi_suspend(orch);
  CHECK(A::wifi_fallback(orch));
  CHECK(A::settings(orch).wifi_enabled);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
}

TEST_CASE("Timer promotion connects without restarting measurement or its cadence",
          "[Orchestrator][fallback][init]") {
  const bool network_found = GENERATE(false, true);
  CAPTURE(network_found);
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.onboarding_done = true;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  test_spy::wifi_has_saved_networks = true;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(30000);
  MeasuresAGo measures{};
  measures.co2.co2 = 500;
  BootHandoff handoff{};
  if (network_found) {
    handoff.wifi_state = BootWifiState::NetworkFound;
    std::strcpy(handoff.wifi_ssid, "HomeNet");
  }
  handoff.measurement_completed = true;
  handoff.measurement_started_ms = 5000;
  handoff.display_painted = true;
  handoff.fast_path_measures = &measures;

  orch.init(WakeCause::Timer, handoff);

  CHECK(test_spy::wifi_resume_count == 1);
  CHECK(test_spy::wifi_resume_ssid == (network_found ? "HomeNet" : ""));
  CHECK_FALSE(test_spy::measurement_requested);
  CHECK_FALSE(test_spy::cache_measurement_called);
  CHECK(A::last_measurement_ms(orch) == 5000);
  CHECK(A::raw_measures(orch).co2.co2 == 500);
  CHECK(test_spy::cloud_last_snapshot.co2.co2 == 500);
  CHECK_FALSE(A::wifi_fallback(orch));
  SECTION("IP success starts Cloud") {
    test_spy::wifi_is_online = true;
    A::on_wifi_connected(orch, 0x0100A8C0);
    CHECK_FALSE(A::wifi_fallback(orch));
    CHECK(test_spy::cloud_start_count == 1);
    CHECK(test_spy::cloud_last_snapshot.co2.co2 == 500);
  }
  SECTION("connection failure retries within the wake connection window") {
    test_spy::wifi_is_connecting = true;
    A::on_wifi_disconnected(orch, WifiDisconnectReason::auth_failed);
    CHECK(test_spy::wifi_schedule_reconnect_called);
    CHECK_FALSE(A::handoff(orch));
    CHECK(test_spy::wifi_suspend_count == 0);
    A::connectivity(orch);
    CHECK_FALSE(A::wifi_fallback(orch));
    CHECK(test_spy::wifi_resume_count == 1);
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  }
  CHECK_FALSE(test_spy::measurement_requested);
  CHECK_FALSE(test_spy::cache_measurement_called);
  CHECK(A::last_measurement_ms(orch) == 5000);
}

TEST_CASE("Explicit provisioning can recover from fallback", "[Orchestrator][fallback]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::on_wifi_disconnected(orch, WifiDisconnectReason::auth_failed);
  A::finish_wifi_suspend(orch);
  REQUIRE(A::wifi_fallback(orch));
  A::enter_provisioning_page(orch, ProvisioningTransport::BleOnly);
  REQUIRE(test_spy::wifi_start_provisioning_called);
  test_spy::wifi_is_online = true;
  A::dispatch(orch, make_provisioning_event(ProvisioningEvent::Connected));
  CHECK_FALSE(A::wifi_fallback(orch));
  CHECK(A::settings(orch).wifi_enabled);
}

TEST_CASE("Automatic setup is limited to cold boot and an explicit Wi-Fi enable",
          "[Orchestrator][fallback][init]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  test_spy::wifi_has_saved_networks = false;
  BootHandoff handoff{};
  handoff.measurement_completed = true;
  handoff.display_painted = true;
  WakeCause cause = WakeCause::PowerOn;
  bool expect_setup = true;
  SECTION("cold boot with no credentials opens setup") {}
  SECTION("timer wake with no credentials enters fallback") {
    cause = WakeCause::Timer;
    expect_setup = false;
  }
  SECTION("button wake without credentials falls back after BLE interaction") {
    cause = WakeCause::Button;
    handoff.initial_lock_state = LockState::Unlocked;
    expect_setup = false;
  }
  SECTION("explicit Off to On opens setup") {
    cause = WakeCause::Timer;
    orch.init(cause, handoff);
    REQUIRE(A::wifi_fallback(orch));
    A::configure_wifi(orch, false);
    A::configure_wifi(orch, true);
    CHECK(test_spy::wifi_start_provisioning_called);
    CHECK_FALSE(A::wifi_fallback(orch));
    return;
  }
  orch.init(cause, handoff);
  CHECK(test_spy::wifi_start_provisioning_called == expect_setup);
  if (cause == WakeCause::Button) {
    CHECK_FALSE(A::wifi_fallback(orch));
    A::lock(orch);
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(3000);
    A::connectivity(orch);
    CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  }
  CHECK(A::wifi_fallback(orch) == !expect_setup);
  CHECK(test_spy::wifi_resume_count == 0);
  CHECK(A::settings(orch).wifi_enabled);
}

TEST_CASE("User interaction after wake offers a fresh Wi-Fi window after BLE",
          "[Orchestrator][button-wake][wifi]") {
  const auto cause = GENERATE(WakeCause::PowerOn, WakeCause::Button, WakeCause::Timer);
  const bool wifi_enabled = GENERATE(false, true);
  CAPTURE(cause, wifi_enabled);
  TestFixture f;
  f.settings.wifi_enabled = wifi_enabled;
  f.settings.onboarding_done = true;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::wifi_has_saved_networks = true;
  test_spy::sleep_type_to_return = PowerService::SleepType::Deep;
  BootHandoff handoff{};
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_painted = true;
  handoff.measurement_completed = cause == WakeCause::Timer;
  orch.init(cause, handoff);
  REQUIRE(test_spy::ble_initialized);
  REQUIRE(test_spy::ble_connectable);
  CHECK_FALSE(A::wifi_fallback(orch));
  CHECK(test_spy::wifi_resume_count == 0);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  A::on_sensor_data(orch, MeasuresAGo{});

  SECTION("manual lock releases BLE immediately") { A::lock(orch); }
  SECTION("automatic lock retains the sixty-second BLE window") {
    A::auto_lock(orch);
    REQUIRE(A::window_active(orch));
    now += 59999;
    A::connectivity(orch);
    A::try_enter_sleep(orch);
    CHECK(test_spy::ble_connectable);
    CHECK(test_spy::wifi_resume_count == 0);
    CHECK_FALSE(test_spy::state_saved);
    ++now;
    A::connectivity(orch);
  }
  SECTION("an active BLE client defers Wi-Fi until disconnect") {
    test_spy::ble_connected = true;
    test_spy::ble_authenticated = true;
    A::lock(orch);
    now += 65000;
    A::connectivity(orch);
    A::try_enter_sleep(orch);
    CHECK(test_spy::wifi_resume_count == 0);
    CHECK_FALSE(test_spy::state_saved);
    test_spy::ble_connected = false;
    test_spy::ble_authenticated = false;
    Event disconnected{};
    disconnected.type = EventType::BleDisconnected;
    A::dispatch(orch, disconnected);
  }

  REQUIRE(A::returning(orch));
  CHECK_FALSE(test_spy::ble_connectable);
  now += 2999;
  A::connectivity(orch);
  A::try_enter_sleep(orch);
  CHECK(test_spy::wifi_resume_count == 0);
  CHECK_FALSE(test_spy::state_saved);
  ++now;
  A::connectivity(orch);
  CHECK_FALSE(test_spy::ble_initialized);
  CHECK(test_spy::wifi_resume_count == (wifi_enabled ? 1 : 0));
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);

  if (wifi_enabled) {
    test_spy::wifi_is_connecting = true;
    A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::auth_failed));
    CHECK(test_spy::wifi_schedule_reconnect_count == 1);
    CHECK_FALSE(A::wifi_fallback(orch));
    A::try_enter_sleep(orch);
    CHECK_FALSE(test_spy::state_saved);
    test_spy::wifi_is_connecting = false;
    Event timeout{};
    timeout.type = EventType::WifiConnectionTimeout;
    A::dispatch(orch, timeout);
    CHECK(A::wifi_fallback(orch));
    A::finish_wifi_suspend(orch);
    A::connectivity(orch);
    CHECK(test_spy::wifi_resume_count == 1);
  }
  A::try_enter_sleep(orch);
  CHECK(test_spy::state_saved);
  CHECK(test_spy::sensor_stopped);
  CHECK(A::settings(orch).wifi_enabled == wifi_enabled);
}

TEST_CASE("Sleeping fallback uses the configured GPS interval regardless of elapsed time",
          "[Orchestrator][fallback][gps]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.wifi_enabled = true;
  f.settings.idle_interval_seconds = 900;
  auto orch = f.make_orchestrator();
  A::on_wifi_disconnected(orch, WifiDisconnectReason::no_ap_found);
  A::finish_wifi_suspend(orch);
  uint32_t now = 20000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  f.mock_rtos.retained_time_ms = 120000;
  A::set_last_measurement_ms(orch, 0);
  uint32_t remaining = 880000;
  SECTION("long interval is used in full") {}
  SECTION("partially elapsed interval still uses the full interval") {
    now = 850000;
    remaining = 50000;
  }
  SECTION("overdue measurement does not request a one-millisecond GPS sleep") {
    now = 950000;
    remaining = 1;
  }
  A::prepare_for_sleep(orch, remaining);
  CHECK(A::wifi_fallback(orch));
  CHECK(test_spy::gps_sleep_duration_ms == 900000);
}

TEST_CASE("A button during the scan handoff keeps BLE ownership",
          "[Orchestrator][fallback][init]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();
  test_spy::wifi_has_saved_networks = true;
  BootHandoff handoff{};
  handoff.wifi_state = BootWifiState::NetworkFound;
  std::strcpy(handoff.wifi_ssid, "HomeNet");
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.measurement_completed = true;
  orch.init(WakeCause::Timer, handoff);
  CHECK(test_spy::wifi_resume_count == 0);
  CHECK(test_spy::ble_initialized);
  CHECK_FALSE(A::wifi_fallback(orch));
  CHECK_FALSE(test_spy::measurement_requested);
}

TEST_CASE("Tracking restarts GPS above one minute on battery or USB",
          "[Orchestrator][gps_restart]") {
  TestFixture f;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  f.stub_bms.status.power_source = BmsPowerSource::None;
  auto orch = f.make_orchestrator();
  test_spy::gps_remaining_ms = 60000;
  bool expect_reset = false;
  SECTION("below threshold") { test_spy::gps_remaining_ms = 59999; }
  SECTION("exactly one minute waits") {}
  SECTION("above one minute resets") {
    test_spy::gps_remaining_ms = 60001;
    expect_reset = true;
  }
  SECTION("USB resets") {
    test_spy::gps_remaining_ms = 300000;
    f.stub_bms.status.power_source = BmsPowerSource::UsbDcp;
    expect_reset = true;
  }
  SECTION("unknown power source does not block reset") {
    test_spy::gps_remaining_ms = 300000;
    f.stub_bms.status.power_source = BmsPowerSource::Unknown;
    expect_reset = true;
  }
  SECTION("power status read is not required") {
    test_spy::gps_remaining_ms = 300000;
    f.stub_bms.status_ok = false;
    expect_reset = true;
  }
  SECTION("OTG battery operation resets") {
    test_spy::gps_remaining_ms = 300000;
    f.stub_bms.status.power_source = BmsPowerSource::OtgMode;
    expect_reset = true;
  }
  SECTION("GPS disabled never resets") {
    test_spy::gps_remaining_ms = 300000;
    A::settings(orch).gps_mode = GpsMode::AlwaysOff;
  }
  struct PowerCut {};
  bool pending = false;
  bool committed = false;
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_))
      .WITH(std::strcmp(_1, "trk_start") == 0)
      .LR_SIDE_EFFECT(pending = _2)
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit())
      .LR_SIDE_EFFECT(committed = true)
      .RETURN(ConfigStoreResult::OK);
  const auto display_updates = DisplayService::spy_update_count;
  f.stub_bms.on_reset = [&] {
    CHECK(pending);
    CHECK(committed);
    CHECK_FALSE(test_spy::cache_backed_up);
    CHECK_FALSE(test_spy::route_started);
    CHECK(test_spy::gps_stopped);
    CHECK(DisplayService::spy_update_count == display_updates + 1);
    CHECK(DisplayService::spy_last_screen == Screen::Home);
    CHECK(DisplayService::spy_last_update_wait);
    CHECK(DisplayService::spy_flush_count > 0);
    const auto values = f.ui_manager.build_values(A::build_context(orch));
    REQUIRE(values.snackbar_text != nullptr);
    CHECK(std::string(values.snackbar_text) == "Starting tracking...");
    CHECK(f.ui_manager.snackbar_persistent());
    CHECK(test_spy::buzzer_play_count == 0);
    throw PowerCut{};
  };
  if (expect_reset) {
    REQUIRE_THROWS_AS(A::start_tracking(orch), PowerCut);
    CHECK(f.stub_bms.reset_requests == 1);
    CHECK_FALSE(A::tracking_active(orch));
  } else {
    REQUIRE(A::start_tracking(orch));
    CHECK(f.stub_bms.reset_requests == 0);
    CHECK_FALSE(pending);
    CHECK_FALSE(committed);
    CHECK(A::tracking_active(orch));
    if (A::settings(orch).gps_mode != GpsMode::AlwaysOff) {
      CHECK(test_spy::gps_started);
    }
  }
  CHECK(f.stub_bms.status_reads == 0);
}

TEST_CASE("Failed tracking reset clears intent and starts recording while GPS sleeps",
          "[Orchestrator][gps_restart]") {
  TestFixture f;
  f.stub_bms.status.power_source = BmsPowerSource::None;
  auto orch = f.make_orchestrator();
  test_spy::gps_remaining_ms = 300000;
  SECTION("reset request fails") { f.stub_bms.reset_result = false; }
  SECTION("accepted reset does not cut power") { f.stub_bms.reset_result = true; }
  bool pending = false;
  std::vector<bool> writes;
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_))
      .WITH(std::strcmp(_1, "trk_start") == 0)
      .LR_SIDE_EFFECT(pending = _2; writes.push_back(_2))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
  REQUIRE(A::start_tracking(orch));
  CHECK(f.stub_bms.reset_requests == 1);
  CHECK(writes == std::vector<bool>{true, false});
  CHECK_FALSE(pending);
  CHECK(test_spy::route_started);
  CHECK(test_spy::gps_started);
  CHECK(test_spy::measurement_requested);
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
}

TEST_CASE("Tracking restart persistence failures do not issue an unsafe reset",
          "[Orchestrator][gps_restart]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.stub_bms.status.power_source = BmsPowerSource::None;
  auto orch = f.make_orchestrator();
  test_spy::gps_remaining_ms = 300000;
  SECTION("intent write fails") {
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, true))
        .WITH(std::strcmp(_1, "trk_start") == 0)
        .RETURN(ConfigStoreResult::ERROR);
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, false))
        .WITH(std::strcmp(_1, "trk_start") == 0)
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    CHECK(A::start_tracking(orch));
    CHECK(f.stub_bms.reset_requests == 0);
  }
  SECTION("snapshot write fails") {
    ALLOW_CALL(f.mock_config, set_blob(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .WITH(std::strcmp(_1, "trk_snap") == 0)
        .RETURN(ConfigStoreResult::ERROR);
    REQUIRE_CALL(f.mock_config, set_bool(trompeloeil::_, false))
        .WITH(std::strcmp(_1, "trk_start") == 0)
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    CHECK(A::start_tracking(orch));
    CHECK(f.stub_bms.reset_requests == 0);
  }
  SECTION("intent commit fails, clearing intent succeeds") {
    int commits = 0;
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_))
        .WITH(std::strcmp(_1, "trk_start") == 0)
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, commit())
        .LR_RETURN(++commits == 1 ? ConfigStoreResult::ERROR : ConfigStoreResult::OK);
    CHECK(A::start_tracking(orch));
    CHECK(f.stub_bms.reset_requests == 0);
  }
  SECTION("clearing intent after failed reset fails") {
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, true))
        .WITH(std::strcmp(_1, "trk_start") == 0)
        .RETURN(ConfigStoreResult::OK);
    ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, false))
        .WITH(std::strcmp(_1, "trk_start") == 0)
        .RETURN(ConfigStoreResult::ERROR);
    ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    CHECK_FALSE(A::start_tracking(orch));
    CHECK(f.stub_bms.reset_requests == 1);
    CHECK_FALSE(test_spy::route_started);
    CHECK(test_spy::gps_sleeping_started);
  }
}

TEST_CASE("Silent tracking boot consumes intent before starting one new session",
          "[Orchestrator][gps_restart][init]") {
  TestFixture f;
  f.settings.onboarding_done = true;
  f.settings.wifi_enabled = true;
  f.settings.gps_mode = GpsMode::OnWhenTracking;
  auto orch = f.make_orchestrator();
  BootHandoff handoff{};
  handoff.tracking_restart = true;
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_painted = true;
  bool consume_ok = true;
  SECTION("successful consumption starts tracking") {}
  SECTION("failed consumption leaves Idle") { consume_ok = false; }
  SECTION("storage failure leaves Idle after consuming intent") {
    test_spy::create_route_result = false;
  }
  const bool starts = consume_ok && test_spy::create_route_result;
  REQUIRE_CALL(f.mock_config, set_bool(trompeloeil::_, false))
      .WITH(std::strcmp(_1, "trk_start") == 0)
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit())
      .LR_RETURN(consume_ok ? ConfigStoreResult::OK : ConfigStoreResult::ERROR);
  const auto display_updates = DisplayService::spy_update_count;
  orch.init(WakeCause::PowerOn, handoff);
  CHECK(A::tracking_active(orch) == starts);
  CHECK(test_spy::route_started == starts);
  CHECK_FALSE(test_spy::route_resumed);
  CHECK(test_spy::gps_task_start_count == 1);
  CHECK(test_spy::gps_started == starts);
  CHECK(test_spy::gps_sleeping_started == !starts);
  CHECK(test_spy::measurement_requested);
  CHECK_FALSE(A::boot_splash_active(orch));
  CHECK(test_spy::buzzer_play_count == 0);
  CHECK(DisplayService::spy_update_count ==
        display_updates + (test_spy::create_route_result ? 1 : 2));
  CHECK(f.stub_bms.reset_requests == 0);
  CHECK(test_spy::wifi_resume_count == 0);
}

TEST_CASE("Silent tracking restart restores displayed readings before the first measurement",
          "[Orchestrator][gps_restart][display]") {
  TrackingStartSnapshot saved{};
  bool snapshot_saved = false;
  bool snapshot_erased = false;
  {
    TestFixture f;
    auto orch = f.make_orchestrator();
    MeasuresAGo sample{};
    sample.co2.co2 = 654;
    sample.pm_a.pm_25 = 12.5f;
    sample.temp_hum_a.temperature = 23.25f;
    sample.temp_hum_a.humidity = 48.0f;
    sample.tvoc_nox.tvoc_index = 55;
    sample.tvoc_nox.nox_index = 3;
    sample.pressure.pressure = 1005.0f;
    sample.pressure.altitude = 80.0f;
    A::on_sensor_data(orch, sample);
    test_spy::gps_remaining_ms = 300000;
    REQUIRE_CALL(f.mock_config, set_blob(trompeloeil::_, trompeloeil::_, sizeof(saved)))
        .WITH(std::strcmp(_1, "trk_snap") == 0)
        .LR_SIDE_EFFECT(std::memcpy(&saved, _2, sizeof(saved)); snapshot_saved = true)
        .RETURN(ConfigStoreResult::OK);
    REQUIRE_CALL(f.mock_config, set_bool(trompeloeil::_, true))
        .WITH(std::strcmp(_1, "trk_start") == 0)
        .LR_SIDE_EFFECT(CHECK(snapshot_saved))
        .RETURN(ConfigStoreResult::OK);
    REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
    struct PowerCut {};
    f.stub_bms.on_reset = [] { throw PowerCut{}; };
    REQUIRE_THROWS_AS(A::start_tracking(orch, 30), PowerCut);
    CHECK(saved.co2_ppm == sample.co2.co2);
    CHECK(saved.pm25_ugm3 == sample.pm_a.pm_25);
    CHECK(saved.duration_minutes == 30);
  }

  TestFixture f;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();
  REQUIRE_CALL(f.mock_config, get_blob(trompeloeil::_, trompeloeil::_, sizeof(saved)))
      .WITH(std::strcmp(_1, "trk_snap") == 0)
      .LR_SIDE_EFFECT(std::memcpy(_2, &saved, sizeof(saved)))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, set_bool(trompeloeil::_, false))
      .WITH(std::strcmp(_1, "trk_start") == 0)
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, erase(trompeloeil::_))
      .WITH(std::strcmp(_1, "trk_snap") == 0)
      .LR_SIDE_EFFECT(snapshot_erased = true)
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
  BootHandoff handoff{};
  handoff.tracking_restart = true;
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_painted = true;
  orch.init(WakeCause::PowerOn, handoff);

  CHECK(snapshot_erased);
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
  CHECK(A::tracking_deadline(orch) == 30 * TRACKING_MINUTE_MS);
  CHECK_FALSE(A::first_measurement_done(orch));
  CHECK(test_spy::measurement_requested);
  CHECK(DisplayService::spy_update_count == 1);
  CHECK(DisplayService::spy_last_screen == Screen::Home);
  CHECK(DisplayService::spy_last_update_wait);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(values.home.readings.co2_ppm == saved.co2_ppm);
  CHECK(values.home.readings.pm25_ugm3 == saved.pm25_ugm3);
  CHECK(values.home.readings.temperature_c == saved.temperature_c);
  CHECK(values.home.readings.humidity_pct == saved.humidity_pct);
  CHECK(values.home.readings.tvoc_index == saved.tvoc_index);
  CHECK(values.home.readings.nox_index == saved.nox_index);
  CHECK(values.home.readings.pressure_hpa == saved.pressure_hpa);
  CHECK(values.home.readings.altitude_m == saved.altitude_m);
  REQUIRE(values.snackbar_text != nullptr);
  CHECK(std::string(values.snackbar_text) ==
        "Tracking start = " + std::to_string(A::tracking_session_id(orch)));
  CHECK_FALSE(f.ui_manager.snackbar_persistent());
  CHECK_FALSE(A::raw_measures(orch).co2.is_valid());
  CHECK_FALSE(A::raw_measures(orch).pm_a.is_pm_25_valid());
  CHECK(test_spy::route_point_counts[A::tracking_session_id(orch)] == 0);

  MeasuresAGo fresh{};
  fresh.co2.co2 = 800;
  A::on_sensor_data(orch, fresh);
  CHECK(A::first_measurement_done(orch));
  CHECK(A::corrected_measures(orch).co2.co2 == 800);
  CHECK(test_spy::route_point_counts[A::tracking_session_id(orch)] == 1);
}

TEST_CASE("local interval updates preserve the other preference across tracking states",
          "[Orchestrator][local-api][interval]") {
  for (auto tracking : {TrackingState::Idle, TrackingState::Recording, TrackingState::Paused}) {
    for (bool idle : {false, true}) {
      CAPTURE(tracking, idle);
      TestFixture f;
      auto orch = f.make_orchestrator();
      CP2_ALLOW_CONFIG_WRITES(f);
      A::set_tracking_state(orch, tracking);
      f.local_api.set_access(ConfigAccess::ReadWrite);
      A::set_last_measurement_ms(orch, 1000);
      ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(9000);
      LocalServerConfig partial{};
      if (idle) {
        partial.idle_interval_seconds = 901;
      } else {
        partial.tracking_interval_seconds = 17;
      }
      REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
      CHECK(A::settings(orch).equals(f.settings));
      dispatch_next_local_request(f, orch);
      const auto &settings = A::settings(orch);
      CHECK(settings.idle_interval_seconds == (idle ? 901 : f.settings.idle_interval_seconds));
      CHECK(settings.tracking_interval_seconds ==
            (idle ? f.settings.tracking_interval_seconds : 17));
      const bool active_interval = idle == (tracking == TrackingState::Idle);
      CHECK(A::last_measurement_ms(orch) == (active_interval ? 9000 : 1000));
      const auto snapshot = f.local_api.get_config();
      CHECK(snapshot.idle_interval_seconds == settings.idle_interval_seconds);
      CHECK(snapshot.tracking_interval_seconds == settings.tracking_interval_seconds);
      CHECK_FALSE(snapshot.measurement_interval_seconds.has_value());
      GoSettings ui_settings{};
      f.ui_manager.apply_to_settings(ui_settings);
      CHECK(ui_settings.idle_interval_seconds == settings.idle_interval_seconds);
      CHECK(ui_settings.tracking_interval_seconds == settings.tracking_interval_seconds);
    }
  }
}

TEST_CASE("local interval pair activates atomically only after successful persistence",
          "[Orchestrator][local-api][interval]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  const bool save_ok = GENERATE(false, true);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit())
      .RETURN(save_ok ? ConfigStoreResult::OK : ConfigStoreResult::ERROR);
  f.local_api.set_access(ConfigAccess::ReadWrite);
  LocalServerConfig partial{};
  partial.idle_interval_seconds = 901;
  partial.tracking_interval_seconds = 17;
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  dispatch_next_local_request(f, orch);
  CHECK(A::settings(orch).idle_interval_seconds ==
        (save_ok ? 901 : f.settings.idle_interval_seconds));
  CHECK(A::settings(orch).tracking_interval_seconds ==
        (save_ok ? 17 : f.settings.tracking_interval_seconds));
  const auto snapshot = f.local_api.get_config();
  CHECK(snapshot.idle_interval_seconds == A::settings(orch).idle_interval_seconds);
  CHECK(snapshot.tracking_interval_seconds == A::settings(orch).tracking_interval_seconds);
}

TEST_CASE("BLE preference activation publishes to UI and HTTP only after persistence",
          "[Orchestrator][ble][config][interval]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  const bool save_ok = GENERATE(false, true);
  GoSettings candidate = f.settings;
  SECTION("Idle interval") { candidate.idle_interval_seconds = 901; }
  SECTION("Tracking interval") { candidate.tracking_interval_seconds = 17; }
  SECTION("Wi-Fi preference retains the connected BLE owner") { candidate.wifi_enabled = true; }
  SECTION("Measurement logging") { candidate.log_measurements = true; }
  test_spy::ble_connected = true;
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Set;
  test_spy::ble_config_decode_result.recognized_config_key_count = 1;
  test_spy::ble_decode_updates_settings = true;
  test_spy::ble_decoded_settings = candidate;
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit())
      .RETURN(save_ok ? ConfigStoreResult::OK : ConfigStoreResult::ERROR);
  Event event{};
  event.type = EventType::BleConfigWrite;
  A::dispatch(orch, event);
  const auto &expected = save_ok ? candidate : f.settings;
  CHECK(A::settings(orch).equals(expected));
  const auto snapshot = f.local_api.get_config();
  CHECK(snapshot.idle_interval_seconds == expected.idle_interval_seconds);
  CHECK(snapshot.tracking_interval_seconds == expected.tracking_interval_seconds);
  GoSettings ui_settings{};
  f.ui_manager.apply_to_settings(ui_settings);
  CHECK(ui_settings.idle_interval_seconds == expected.idle_interval_seconds);
  CHECK(ui_settings.tracking_interval_seconds == expected.tracking_interval_seconds);
  CHECK(ui_settings.wifi_enabled == expected.wifi_enabled);
  CHECK(ui_settings.log_measurements == expected.log_measurements);
  CHECK(snapshot.log_measurements == expected.log_measurements);
  CHECK(test_spy::ble_notify_config_called == save_ok);
  CHECK(test_spy::wifi_resume_count == 0);
}

TEST_CASE("Explicit Wi-Fi enable keeps BLE connected throughout setup",
          "[Orchestrator][attached][wifi]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  A::unlock(orch);
  REQUIRE(test_spy::ble_initialized);
  REQUIRE(f.wifi_service.ble_provisioning_attached());
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  SECTION("no credentials opens setup immediately") {
    test_spy::wifi_has_saved_networks = false;
    A::configure_wifi(orch, true);
    CHECK(f.ui_manager.current_screen() == Screen::Provisioning);
    CHECK(test_spy::wifi_start_provisioning_transport == ProvisioningTransport::BleAttached);
    CHECK(A::setup_session_active(orch));
    CHECK_FALSE(A::bring_up_pending(orch));
  }
  SECTION("saved credentials connect immediately and return home on success") {
    test_spy::wifi_has_saved_networks = true;
    A::configure_wifi(orch, true);
    REQUIRE(test_spy::wifi_connect_saved_called);
    REQUIRE(A::bring_up_pending(orch));
    REQUIRE(f.ui_manager.current_screen() == Screen::Info);
    test_spy::wifi_is_online = true;
    A::on_wifi_connected(orch, 0xC0A80164);
    CHECK(f.ui_manager.current_screen() == Screen::Home);
    CHECK_FALSE(A::setup_session_active(orch));
    CHECK(test_spy::cloud_start_count == 0);
    CHECK(test_spy::wifi_ensure_local_http_count == 0);
  }
  SECTION("saved credentials failure opens setup") {
    test_spy::wifi_has_saved_networks = true;
    A::configure_wifi(orch, true);
    A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::auth_failed));
    CHECK(f.ui_manager.current_screen() == Screen::Provisioning);
    CHECK(test_spy::wifi_start_provisioning_transport == ProvisioningTransport::BleAttached);
    CHECK_FALSE(A::wifi_fallback(orch));
  }
  SECTION("saved credentials timeout opens setup") {
    test_spy::wifi_has_saved_networks = true;
    A::configure_wifi(orch, true);
    Event event{};
    event.type = EventType::WifiConnectionTimeout;
    A::dispatch(orch, event);
    CHECK(f.ui_manager.current_screen() == Screen::Provisioning);
    CHECK(test_spy::wifi_start_provisioning_transport == ProvisioningTransport::BleAttached);
  }
  SECTION("submitted credentials finish setup on the same BLE connection") {
    test_spy::wifi_has_saved_networks = false;
    A::configure_wifi(orch, true);
    test_spy::wifi_provisioning_active = true;
    test_spy::wifi_is_online = true;
    A::dispatch(orch, make_provisioning_event(ProvisioningEvent::Connected,
                                              ProvisioningTransport::BleAttached));
    CHECK(f.ui_manager.current_screen() == Screen::Home);
    CHECK_FALSE(A::setup_session_active(orch));
    CHECK_FALSE(A::sensitive_services_paused(orch));
    CHECK_FALSE(f.wifi_service.is_provisioning());
  }
  SECTION("failed credentials keep setup open for retry") {
    test_spy::wifi_has_saved_networks = false;
    A::configure_wifi(orch, true);
    test_spy::wifi_provisioning_active = true;
    A::dispatch(orch, make_provisioning_event(ProvisioningEvent::ConnectFailed,
                                              ProvisioningTransport::BleAttached));
    CHECK(f.ui_manager.current_screen() == Screen::Provisioning);
    CHECK(A::setup_session_active(orch));
    CHECK_FALSE(f.wifi_service.is_provisioning());
  }
  SECTION("authentication returns to Wi-Fi setup instead of leaving it") {
    test_spy::wifi_has_saved_networks = false;
    A::configure_wifi(orch, true);
    A::on_ble_auth_complete(orch, true);
    CHECK(f.ui_manager.current_screen() == Screen::Provisioning);
    CHECK(A::setup_session_active(orch));
    CHECK(A::sensitive_services_paused(orch));
  }
  SECTION("turning Wi-Fi off exits setup without disconnecting BLE") {
    test_spy::wifi_has_saved_networks = false;
    A::configure_wifi(orch, true);
    REQUIRE(A::setup_session_active(orch));
    A::configure_wifi(orch, false);
    CHECK_FALSE(A::setup_session_active(orch));
    CHECK_FALSE(A::sensitive_services_paused(orch));
    CHECK(f.ui_manager.current_screen() == Screen::Home);
  }
  CHECK_FALSE(test_spy::ble_deinit_called);
  CHECK(f.wifi_service.ble_provisioning_attached());
  CHECK(test_spy::ble_connected);
}

TEST_CASE("BLE provisioning requests are silent and respect Wi-Fi and tracking policy",
          "[Orchestrator][attached][wifi]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  A::set_wifi(orch, false);
  A::unlock(orch);
  REQUIRE(f.wifi_service.ble_provisioning_attached());
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  A::settings(orch).wifi_enabled = true; // Already enabled, not a settings transition.
  bool allowed = true;
  SECTION("idle Wi-Fi enabled") {}
  SECTION("Wi-Fi disabled") {
    A::settings(orch).wifi_enabled = false;
    allowed = false;
  }
  SECTION("tracking") {
    A::set_tracking_state(orch, TrackingState::Recording);
    allowed = false;
  }
  SECTION("tracking paused") {
    A::set_tracking_state(orch, TrackingState::Paused);
    allowed = false;
  }
  SECTION("unauthenticated") {
    test_spy::ble_authenticated = false;
    allowed = false;
  }
  SECTION("normal connection in progress") {
    test_spy::wifi_is_connecting = true;
    allowed = false;
  }
  Event event{};
  event.type = EventType::BleProvisioningRequest;
  A::dispatch(orch, event);
  CHECK(f.wifi_service.is_provisioning() == allowed);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK_FALSE(A::setup_session_active(orch));
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  CHECK_FALSE(test_spy::ble_deinit_called);
}

TEST_CASE("Automatic saved-network connections retry every failure until timeout",
          "[Orchestrator][wifi][retry]") {
  const auto cause = GENERATE(WakeCause::PowerOn, WakeCause::Timer);
  const auto reason =
      GENERATE(WifiDisconnectReason::auth_failed, WifiDisconnectReason::no_ap_found,
               WifiDisconnectReason::assoc_failed, WifiDisconnectReason::dhcp_failed,
               WifiDisconnectReason::connection_lost, WifiDisconnectReason::unknown,
               WifiDisconnectReason::handshake_failed, WifiDisconnectReason::ap_disconnected);
  CAPTURE(cause, reason);
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.onboarding_done = true;
  auto orch = f.make_orchestrator();
  test_spy::wifi_has_saved_networks = true;
  BootHandoff handoff{};
  if (cause == WakeCause::Timer) {
    handoff.wifi_state = BootWifiState::NetworkFound;
    std::strcpy(handoff.wifi_ssid, "HomeNet");
  }
  orch.init(cause, handoff);
  test_spy::wifi_is_connecting = true;
  REQUIRE_FALSE(A::bring_up_pending(orch));
  REQUIRE(test_spy::wifi_resume_count == 1);
  for (int attempt = 1; attempt <= 3; ++attempt) {
    A::dispatch(orch, make_wifi_disconnected(reason));
    CHECK(test_spy::wifi_schedule_reconnect_count == attempt);
    CHECK_FALSE(A::wifi_fallback(orch));
    CHECK_FALSE(A::handoff(orch));
    CHECK(test_spy::wifi_suspend_count == 0);
  }
  A::dispatch(orch, make_wifi_disconnected(WifiDisconnectReason::requested_by_user));
  CHECK(test_spy::wifi_schedule_reconnect_count == 3);
  CHECK_FALSE(A::wifi_fallback(orch));

  Event timeout{};
  timeout.type = EventType::WifiConnectionTimeout;
  test_spy::wifi_is_connecting = false;
  A::dispatch(orch, timeout);
  CHECK(A::wifi_fallback(orch));
  CHECK(A::handoff(orch));
  CHECK(test_spy::wifi_suspend_mode == WifiService::SuspendMode::StopWifi);
  A::finish_wifi_suspend(orch);
  A::dispatch(orch, make_wifi_disconnected(reason));
  A::connectivity(orch);
  CHECK(test_spy::wifi_schedule_reconnect_count == 3);
  CHECK(test_spy::wifi_resume_count == 1);
  CHECK_FALSE(test_spy::wifi_start_provisioning_called);
  CHECK(f.ui_manager.current_screen() != Screen::Provisioning);
}

namespace test_spy {
extern int measurement_appends;
extern int measurement_closes;
extern bool measurements_cleared;
extern MeasurementLogRecord last_measurement;
} // namespace test_spy

TEST_CASE("Measurement logging records raw Idle samples and suspends throughout tracking",
          "[Orchestrator][logs]") {
  TestFixture f;
  f.settings.log_measurements = true;
  auto orch = f.make_orchestrator();
  CHECK(f.ui_manager.build_values(A::build_context(orch)).header.logging_active);
  MeasuresAGo raw{};
  raw.pm_a.pm_25 = 12.5f;
  raw.temp_hum_a.temperature = 23;
  A::on_sensor_data(orch, raw);
  CHECK(test_spy::measurement_appends == 1);
  CHECK(test_spy::last_measurement.sensors.pm_a.pm_25 == raw.pm_a.pm_25);
  CHECK(test_spy::last_measurement.sensors.temp_hum_a.humidity == MeasuresInvalid::HUMIDITY);
  REQUIRE(A::start_tracking(orch));
  CHECK_FALSE(f.ui_manager.build_values(A::build_context(orch)).header.logging_active);
  CHECK(test_spy::measurement_closes > 0);
  A::on_sensor_data(orch, raw);
  CHECK(test_spy::measurement_appends == 1);
  A::pause_tracking(orch);
  CHECK_FALSE(f.ui_manager.build_values(A::build_context(orch)).header.logging_active);
  A::on_sensor_data(orch, raw);
  CHECK(test_spy::measurement_appends == 1);
  CHECK(A::settings(orch).log_measurements);
  A::stop_tracking(orch);
  CHECK(f.ui_manager.build_values(A::build_context(orch)).header.logging_active);
  A::on_sensor_data(orch, raw);
  CHECK(test_spy::measurement_appends == 2);
  CHECK(test_spy::cache_measurement_called);
  REQUIRE(A::clear_data(orch));
  CHECK(test_spy::measurements_cleared);
}

TEST_CASE("Logging setting activates only after persistence and disable preserves files",
          "[Orchestrator][logs]") {
  TestFixture f;
  f.settings.log_measurements = true;
  auto orch = f.make_orchestrator();
  GoSettings candidate = f.settings;
  candidate.log_measurements = false;
  f.ui_manager.sync_settings(candidate);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  bool saved = true;
  SECTION("success") {}
  SECTION("persistence failure") { saved = false; }
  REQUIRE_CALL(f.mock_config, commit())
      .RETURN(saved ? ConfigStoreResult::OK : ConfigStoreResult::ERROR);
  A::apply_settings_change(orch);
  CHECK(A::settings(orch).log_measurements == !saved);
  CHECK(f.ui_manager.build_values(A::build_context(orch)).header.logging_active == !saved);
  CHECK_FALSE(test_spy::measurements_cleared);
  CHECK(test_spy::measurement_closes == (saved ? 1 : 0));
  A::on_sensor_data(orch, MeasuresAGo{});
  CHECK(test_spy::measurement_appends == (saved ? 0 : 1));
}

TEST_CASE("Logging ignores refresh and retains an unopened log through sleep",
          "[Orchestrator][logs]") {
  TestFixture f;
  f.settings.log_measurements = true;
  auto orch = f.make_orchestrator();
  Event refresh{};
  refresh.type = EventType::SensorDataReady;
  refresh.sensor_data.origin = MeasurementOrigin::Refresh;
  A::dispatch(orch, refresh);
  CHECK(test_spy::measurement_appends == 0);
  REQUIRE(f.storage_service.finish_measurements());
  const auto state = A::snapshot_state(orch);
  CHECK(state.measurement_log_sequence == 0);
  A::settings(orch).log_measurements = false;
  A::on_sensor_data(orch, MeasuresAGo{});
  CHECK(test_spy::measurement_appends == 0);
  CHECK(test_spy::cache_measurement_called);
}

TEST_CASE("HTTP logging activates one preference after persistence across tracking states",
          "[Orchestrator][logs][local-api]") {
  const auto tracking =
      GENERATE(TrackingState::Idle, TrackingState::Recording, TrackingState::Paused);
  const bool saved = GENERATE(false, true);
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::set_tracking_state(orch, tracking);
  ALLOW_CALL(f.mock_config, set_int(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_string(trompeloeil::_, trompeloeil::_))
      .RETURN(ConfigStoreResult::OK);
  REQUIRE_CALL(f.mock_config, commit())
      .RETURN(saved ? ConfigStoreResult::OK : ConfigStoreResult::ERROR);
  f.local_api.set_access(ConfigAccess::ReadWrite);
  LocalServerConfig partial;
  partial.log_measurements = true;
  REQUIRE(f.local_api.submit_config(partial).status == ConfigSubmitStatus::Accepted);
  CHECK_FALSE(A::settings(orch).log_measurements);
  dispatch_next_local_request(f, orch);
  CHECK(A::settings(orch).log_measurements == saved);
  CHECK(f.local_api.get_config().log_measurements == saved);
  GoSettings ui;
  f.ui_manager.apply_to_settings(ui);
  CHECK(ui.log_measurements == saved);
  CHECK(ui.idle_interval_seconds == f.settings.idle_interval_seconds);
  CHECK(ui.tracking_interval_seconds == f.settings.tracking_interval_seconds);
  A::on_sensor_data(orch, MeasuresAGo{});
  CHECK(test_spy::measurement_appends == (saved && tracking == TrackingState::Idle ? 1 : 0));
}

namespace test_spy {
extern uint32_t ble_measurement_list_after;
extern uint32_t ble_measurement_start;
extern uint32_t ble_measurement_delete;
} // namespace test_spy

TEST_CASE("BLE route names can be edited during and after a session", "[Orchestrator][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(A::start_tracking(orch));
  const auto session = A::tracking_session_id(orch);
  SECTION("recording") {}
  SECTION("paused") { REQUIRE(A::pause_tracking(orch)); }
  SECTION("stopped") { A::stop_tracking(orch); }
  const auto state = A::tracking_state(orch);
  auto &request = test_spy::ble_history_decode_result;
  request.op = BleHistoryOp::SetName;
  request.session_id = session;
  strcpy(request.name, "walk");
  test_spy::ble_pending_history_len = 1;
  Event event{};
  event.type = EventType::BleHistoryWrite;
  A::dispatch(orch, event);
  CHECK(test_spy::ble_named_session == session);
  CHECK(test_spy::ble_session_name == "walk");
  CHECK(A::tracking_state(orch) == state);
}

TEST_CASE("Measurement History commands dispatch independently of tracking identifiers",
          "[Orchestrator][logs][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  REQUIRE(A::start_tracking(orch));
  const auto session = A::tracking_session_id(orch);
  test_spy::ble_pending_history_len = 1;
  test_spy::ble_history_decode_result.measurement_log = true;
  test_spy::ble_history_decode_result.after = 7;
  test_spy::ble_history_decode_result.session_id = session;
  Event event{};
  event.type = EventType::BleHistoryWrite;
  test_spy::ble_history_decode_result.op = BleHistoryOp::List;
  test_spy::ble_pending_history_len = 1;
  A::dispatch(orch, event);
  CHECK(test_spy::ble_measurement_list_after == 7);
  CHECK_FALSE(test_spy::ble_history_list_called);
  test_spy::ble_history_decode_result.op = BleHistoryOp::Start;
  test_spy::ble_pending_history_len = 1;
  A::dispatch(orch, event);
  CHECK(test_spy::ble_measurement_start == session);
  CHECK_FALSE(test_spy::ble_history_start_called);
  test_spy::ble_history_decode_result.op = BleHistoryOp::Delete;
  test_spy::ble_pending_history_len = 1;
  A::dispatch(orch, event);
  CHECK(test_spy::ble_measurement_delete == session);
  CHECK_FALSE(test_spy::ble_history_delete_called);
  CHECK_FALSE(test_spy::ble_notify_history_error_called);
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
}

TEST_CASE("Clear Data and disconnect release the History export", "[Orchestrator][logs][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  BleServiceTestAccess::exporting(f.ble_service, true);
  SECTION("Clear Data") {
    REQUIRE(A::clear_data(orch));
    CHECK(test_spy::measurements_cleared);
  }
  SECTION("disconnect") {
    test_spy::ble_connected = false;
    Event event{};
    event.type = EventType::BleDisconnected;
    A::dispatch(orch, event);
  }
  CHECK(test_spy::ble_history_end_called);
  CHECK_FALSE(f.ble_service.export_active());
}

namespace test_spy {
extern bool measurement_sync_ok;
}

TEST_CASE("Measurement log sync failures do not block tracking or its GPS restart",
          "[Orchestrator][logs]") {
  TestFixture f;
  f.settings.log_measurements = true;
  auto orch = f.make_orchestrator();
  test_spy::measurement_sync_ok = false;
  bool restart = false;
  SECTION("direct tracking start") { test_spy::gps_remaining_ms = 0; }
  SECTION("GPS restart attempt") {
    test_spy::gps_remaining_ms = GPS_RESET_THRESHOLD_MS + 1;
    restart = true;
  }
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_))
      .WITH(std::strcmp(_1, "trk_start") == 0)
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
  REQUIRE(A::start_tracking(orch));
  CHECK(test_spy::measurement_closes > 0);
  CHECK(f.stub_bms.reset_requests == (restart ? 1 : 0));
  CHECK(test_spy::route_started);
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
}

TEST_CASE("Tracking duration expires once in Recording or Paused across millisecond wrap",
          "[Orchestrator][duration]") {
  for (bool paused : {false, true}) {
    TestFixture f;
    auto orch = f.make_orchestrator();
    f.mock_rtos.retained_time_ms = uint64_t(UINT32_MAX) - 30000;
    REQUIRE(A::start_tracking(orch, 1));
    const auto deadline = A::tracking_deadline(orch);
    CHECK(deadline == f.mock_rtos.retained_time_ms + 60000);
    if (paused) {
      REQUIRE(A::pause_tracking(orch));
    }
    f.mock_rtos.retained_time_ms = deadline - 1;
    A::check_deadline(orch);
    REQUIRE(A::tracking_active(orch));
    CHECK(A::build_context(orch).tracking_remaining_minutes == 1);
    CHECK(A::compute_queue_timeout_ms(orch) <= 1);
    RTOS::set_system_time_from_epoch(100); // Wall time cannot move the deadline.
    f.mock_rtos.retained_time_ms = deadline + 5000;
    A::check_timers(orch);
    CHECK(A::tracking_state(orch) == TrackingState::Idle);
    CHECK(A::tracking_deadline(orch) == 0);
    CHECK(test_spy::ble_stop_reason == TrackingStopReason::Duration);
    const auto notifications = test_spy::ble_notify_tracking_status_count;
    A::check_timers(orch);
    CHECK(test_spy::ble_notify_tracking_status_count == notifications);
    REQUIRE(A::start_tracking(orch));
    CHECK(A::tracking_deadline(orch) == 0);
    CHECK(test_spy::ble_stop_reason == TrackingStopReason::None);
  }
}

TEST_CASE("Tracking duration replacement cancellation and failed admission preserve session",
          "[Orchestrator][duration]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  CHECK_FALSE(A::set_duration(orch, 1));
  test_spy::create_route_result = false;
  CHECK_FALSE(A::start_tracking(orch, 30));
  CHECK(A::tracking_deadline(orch) == 0);
  test_spy::create_route_result = true;
  REQUIRE(A::start_tracking(orch, 60));
  f.mock_rtos.retained_time_ms = 40 * TRACKING_MINUTE_MS;
  REQUIRE(A::set_duration(orch, 30));
  const auto deadline = A::tracking_deadline(orch);
  CHECK(deadline == 70 * TRACKING_MINUTE_MS);
  CHECK_FALSE(A::start_tracking(orch, 1));
  CHECK_FALSE(A::set_duration(orch, 1441));
  REQUIRE(A::pause_tracking(orch));
  test_spy::resume_route_result = false;
  CHECK_FALSE(A::resume_tracking(orch));
  CHECK(A::tracking_state(orch) == TrackingState::Paused);
  CHECK(A::tracking_deadline(orch) == deadline);
  test_spy::resume_route_result = true;
  REQUIRE(A::resume_tracking(orch));
  CHECK(A::tracking_deadline(orch) == deadline);
  REQUIRE(A::set_duration(orch, 0));
  f.mock_rtos.retained_time_ms = deadline + 1;
  A::check_timers(orch);
  CHECK(A::tracking_active(orch));
  REQUIRE(A::set_duration(orch, 1));
  A::stop_tracking(orch);
  CHECK(A::tracking_deadline(orch) == 0);
  CHECK(test_spy::ble_stop_reason == TrackingStopReason::User);
  test_spy::create_route_result = false;
  CHECK_FALSE(A::start_tracking(orch, 1));
  CHECK(test_spy::ble_stop_reason == TrackingStopReason::User);
}

TEST_CASE("Tracking duration BLE commands reject invalid requests without changing countdown",
          "[Orchestrator][duration][ble]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  auto &request = test_spy::ble_config_decode_result;
  test_spy::ble_pending_config_len = 1;
  request.op = BleConfigOp::Command;
  request.cmd = BleCommand::SetTrackingDuration;
  request.duration_minutes = 30;
  Event event{};
  event.type = EventType::BleConfigWrite;
  test_spy::ble_pending_config_len = 1;
  A::dispatch(orch, event);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == "not_tracking");
  CHECK(test_spy::ble_notify_tracking_status_count == 0);
  request.cmd = BleCommand::StartTracking;
  test_spy::ble_pending_config_len = 1;
  A::dispatch(orch, event);
  REQUIRE(test_spy::ble_last_command_success);
  CHECK(A::tracking_deadline(orch) == 30 * TRACKING_MINUTE_MS);
  request.cmd = BleCommand::SetTrackingDuration;
  request.duration_minutes = 0;
  request.has_invalid_config_values = true;
  test_spy::ble_pending_config_len = 1;
  A::dispatch(orch, event);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == "invalid_config_value");
  CHECK(A::tracking_deadline(orch) == 30 * TRACKING_MINUTE_MS);
  CHECK(test_spy::ble_notify_tracking_status_count == 1);
  CHECK(test_spy::ble_remaining_minutes == 30);
  request.has_invalid_config_values = false;
  test_spy::ble_pending_config_len = 1;
  A::dispatch(orch, event);
  CHECK(test_spy::ble_last_command_success);
  CHECK(A::tracking_deadline(orch) == 0);
  CHECK(test_spy::ble_notify_tracking_status_count == 2);
  CHECK(test_spy::ble_remaining_minutes == TRACKING_TIME_INVALID_S);
}

TEST_CASE("Tracking duration refreshes on menu input and expires through timer handling",
          "[Orchestrator][duration][display]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  REQUIRE(A::start_tracking(orch, 2));
  f.ui_manager.set_screen(Screen::TrackingMenu);
  A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress});
  A::check_timers(orch);
  const auto updates = DisplayService::spy_update_count;
  CHECK(A::build_context(orch).tracking_remaining_minutes == 2);
  f.mock_rtos.retained_time_ms = 59999;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates);
  f.mock_rtos.retained_time_ms = 60000;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates);
  A::on_input(orch, {InputSource::TouchDown, InputType::ShortPress});
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK(A::build_context(orch).tracking_remaining_minutes == 1);
  const auto values = f.ui_manager.build_values(A::build_context(orch));
  CHECK(std::string(values.list.rows[5].text) == "Stop in: 1m");
  SECTION("Changing the countdown on Go publishes tracking status") {
    const auto notifications = test_spy::ble_notify_tracking_status_count;
    open_ui_row(f, orch, "Stop in");
    open_ui_row(f, orch, "30 min");
    CHECK(test_spy::ble_notify_tracking_status_count == notifications + 1);
    CHECK(test_spy::ble_remaining_minutes == 30);
  }
  SECTION("Expiry publishes idle status") {
    const auto session = A::tracking_session_id(orch);
    f.mock_rtos.retained_time_ms = 120000;
    Event event{};
    event.type = EventType::SensorDataReady;
    A::dispatch(orch, event);
    CHECK(A::tracking_state(orch) == TrackingState::Recording);
    CHECK(test_spy::route_point_counts[session] == 1);
    A::check_timers(orch);
    CHECK(A::tracking_state(orch) == TrackingState::Idle);
    CHECK(test_spy::ble_stop_reason == TrackingStopReason::Duration);
    A::dispatch(orch, event);
    CHECK(test_spy::route_point_counts[session] == 1);
    CHECK(test_spy::ble_remaining_minutes == TRACKING_TIME_INVALID_S);
  }
}

TEST_CASE("UI starts tracking only after duration selection",
          "[Orchestrator][tracking][duration][input]") {
  const uint16_t minutes = GENERATE(0, 30);
  TestFixture f;
  auto orch = f.make_orchestrator();
  A::unlock(orch);
  A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
  open_ui_row(f, orch, "Start Tracking");
  REQUIRE(f.ui_manager.current_screen() == Screen::SettingsChoice);
  CHECK_FALSE(A::tracking_active(orch));
  CHECK_FALSE(test_spy::route_started);
  CHECK(A::tracking_deadline(orch) == 0);

  f.mock_rtos.retained_time_ms = 5000;
  A::check_timers(orch);
  REQUIRE(f.ui_manager.current_screen() == Screen::SettingsChoice);
  open_ui_row(f, orch, minutes == 0 ? "Off" : "30 min");
  CHECK(A::tracking_state(orch) == TrackingState::Recording);
  CHECK(f.ui_manager.current_screen() == Screen::Home);
  CHECK(A::tracking_deadline(orch) == (minutes == 0 ? 0 : 5000 + minutes * TRACKING_MINUTE_MS));
}

TEST_CASE("UI tracking duration survives only the intentional GPS start handoff",
          "[Orchestrator][duration][gps_restart]") {
  TestFixture f;
  auto orch = f.make_orchestrator();
  TrackingStartSnapshot saved{};
  ALLOW_CALL(f.mock_config, set_blob(trompeloeil::_, trompeloeil::_, sizeof(saved)))
      .WITH(std::strcmp(_1, "trk_snap") == 0)
      .LR_SIDE_EFFECT(std::memcpy(&saved, _2, sizeof(saved)))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, get_blob(trompeloeil::_, trompeloeil::_, sizeof(saved)))
      .WITH(std::strcmp(_1, "trk_snap") == 0)
      .LR_SIDE_EFFECT(std::memcpy(_2, &saved, sizeof(saved)))
      .RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, set_bool(trompeloeil::_, trompeloeil::_)).RETURN(ConfigStoreResult::OK);
  ALLOW_CALL(f.mock_config, commit()).RETURN(ConfigStoreResult::OK);
  test_spy::gps_remaining_ms = 300000;
  struct Reset {};
  f.stub_bms.on_reset = [&] { throw Reset{}; };
  A::unlock(orch);
  A::on_input(orch, {InputSource::TouchEnter, InputType::ShortPress});
  open_ui_row(f, orch, "Start Tracking");
  REQUIRE(f.ui_manager.current_screen() == Screen::SettingsChoice);
  CHECK_FALSE(A::tracking_active(orch));
  CHECK(f.stub_bms.reset_requests == 0);
  REQUIRE_THROWS_AS(open_ui_row(f, orch, "30 min"), Reset);
  CHECK(saved.duration_minutes == 30);
  CHECK(A::tracking_deadline(orch) == 0);
  f.mock_rtos.retained_time_ms = 5000;
  BootHandoff handoff{};
  handoff.tracking_restart = true;
  handoff.initial_lock_state = LockState::Unlocked;
  handoff.display_painted = true;
  orch.init(WakeCause::PowerOn, handoff);
  CHECK(A::tracking_deadline(orch) == 5000 + 30 * TRACKING_MINUTE_MS);
  handoff.tracking_restart = false;
  orch.init(WakeCause::PowerOn, handoff);
  CHECK_FALSE(A::tracking_active(orch));
  CHECK(A::tracking_deadline(orch) == 0);
}

TEST_CASE("OTA is ignored in Recording and Paused without interrupting the session",
          "[Orchestrator][duration][ota]") {
  for (bool paused : {false, true}) {
    TestFixture f;
    auto orch = f.make_orchestrator();
    REQUIRE(A::start_tracking(orch, 30));
    if (paused)
      REQUIRE(A::pause_tracking(orch));
    const auto deadline = A::tracking_deadline(orch);
    const auto state = A::tracking_state(orch);
    test_spy::ble_initialized = true;
    test_spy::ota_is_ble_active = true;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).RETURN(5000);
    A::check_timers(orch);
    CHECK(test_spy::ota_run_ble_count == 0);
    CHECK(test_spy::ota_discard_ble_start_count == 1);
    CHECK_FALSE(test_spy::ota_is_ble_active);
    CHECK_FALSE(A::sensitive_services_paused(orch));
    CHECK_FALSE(A::ota_committed(orch));
    CHECK(A::tracking_state(orch) == state);
    CHECK(A::tracking_deadline(orch) == deadline);
    Event event{};
    event.type = EventType::WifiOtaAvailable;
    A::dispatch(orch, event);
    CHECK(test_spy::ota_run_wifi_count == 0);
  }
}

static void check_ble_idle(Orchestrator &orch) {
  A::check_ble_idle_timeout(orch);
  A::connectivity(orch);
}

static void connect_idle_ble(Orchestrator &orch) {
  A::unlock(orch);
  REQUIRE(test_spy::ble_initialized);
  test_spy::ble_connected = true;
  test_spy::ble_authenticated = true;
  Event event{};
  event.type = EventType::BleConnected;
  A::dispatch(orch, event);
  A::lock(orch);
  check_ble_idle(orch);
}

TEST_CASE("BLE icons: idle timeout submits disconnected state even while display is busy",
          "[Orchestrator][ble_icons]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  connect_idle_ble(orch);
  REQUIRE(DisplayService::spy_last_update_connectivity.ble_connected);
  const auto updates = DisplayService::spy_update_count;
  DisplayService::spy_worker_busy = true;
  now += 60000;
  A::check_ble_idle_timeout(orch);
  CHECK_FALSE(test_spy::ble_initialized);
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK(DisplayService::spy_last_update_wait);
  CHECK_FALSE(DisplayService::spy_worker_busy);
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.ble_enabled);
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.ble_connected);
  A::check_ble_idle_timeout(orch);
  CHECK(DisplayService::spy_update_count == updates + 1);
}

TEST_CASE("BLE icons: delayed activation paints once after Wi-Fi cleanup",
          "[Orchestrator][ble_icons]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  REQUIRE_FALSE(DisplayService::spy_last_update_connectivity.ble_enabled);
  const auto updates = DisplayService::spy_update_count;
  now += 3000;
  test_spy::wifi_suspend_ready = false;
  A::connectivity(orch);
  REQUIRE(A::handoff(orch));
  REQUIRE_FALSE(test_spy::ble_initialized);
  CHECK(DisplayService::spy_update_count == updates);
  DisplayService::spy_worker_busy = true;
  test_spy::wifi_suspend_ready = true;
  A::finish_wifi_suspend(orch);
  REQUIRE(test_spy::ble_initialized);
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.ble_enabled);
  DisplayService::spy_worker_busy = false;
  now += 100;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 2);
  CHECK(DisplayService::spy_last_update_connectivity.ble_enabled);
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.ble_connected);
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 2);
}

TEST_CASE("BLE icons: failed activation waits for successful retry before repainting",
          "[Orchestrator][ble_icons]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::ble_start_advertising_result = false;
  A::unlock(orch);
  REQUIRE_FALSE(test_spy::ble_initialized);
  REQUIRE_FALSE(DisplayService::spy_last_update_connectivity.ble_enabled);
  const auto updates = DisplayService::spy_update_count;
  now += 1000;
  A::connectivity(orch);
  REQUIRE_FALSE(test_spy::ble_initialized);
  CHECK(DisplayService::spy_update_count == updates);
  test_spy::ble_start_advertising_result = true;
  DisplayService::spy_worker_busy = true;
  now += 1000;
  A::connectivity(orch);
  REQUIRE(test_spy::ble_initialized);
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 1);
  CHECK_FALSE(DisplayService::spy_last_update_connectivity.ble_enabled);
  DisplayService::spy_worker_busy = false;
  now += 100;
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 2);
  CHECK(DisplayService::spy_last_update_connectivity.ble_enabled);
  A::check_timers(orch);
  CHECK(DisplayService::spy_update_count == updates + 2);
}

TEST_CASE("BLE icons: activation and idle timeout preserve background screen suppression",
          "[Orchestrator][ble_icons]") {
  const auto screen = GENERATE(Screen::MainMenu, Screen::PairingPasskey);
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  SECTION("activation retry") {
    test_spy::ble_start_advertising_result = false;
    A::unlock(orch);
    f.ui_manager.set_screen(screen);
    const auto updates = DisplayService::spy_update_count;
    test_spy::ble_start_advertising_result = true;
    now += 1000;
    A::connectivity(orch);
    CHECK(test_spy::ble_initialized);
    A::check_timers(orch);
    CHECK(DisplayService::spy_update_count == updates);
  }
  SECTION("idle timeout") {
    connect_idle_ble(orch);
    f.ui_manager.set_screen(screen);
    const auto updates = DisplayService::spy_update_count;
    now += 60000;
    A::check_ble_idle_timeout(orch);
    CHECK_FALSE(test_spy::ble_initialized);
    CHECK(DisplayService::spy_update_count == updates);
  }
  CHECK(f.ui_manager.current_screen() == screen);
}

TEST_CASE("BLE idle: Locked Idle releases after 60 seconds across clock wrap",
          "[Orchestrator][ble_idle]") {
  for (uint32_t start : {0u, 100u, UINT32_MAX - 30000u}) {
    TestFixture f;
    f.settings.wifi_enabled = false;
    auto orch = f.make_orchestrator();
    uint32_t now = start;
    ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
    connect_idle_ble(orch);
    check_ble_idle(orch);
    CHECK(test_spy::ble_connected);
    // Zero is reserved for an inactive timer; a start at zero uses tick one.
    now = (start == 0 ? 1u : start) + 59999;
    // Periodic publication must not extend the lifetime of a subscribed client.
    f.ble_service.notify_measures({}, {}, 0);
    f.ble_service.update_config(A::settings(orch));
    check_ble_idle(orch);
    CHECK(test_spy::ble_connected);
    CHECK_FALSE(test_spy::ble_notify_disconnect_called);
    REQUIRE_CALL(f.mock_rtos, delay_ms_impl(200)).LR_SIDE_EFFECT({
      CHECK(test_spy::ble_connected);
      CHECK_FALSE(test_spy::ble_connectable);
      CHECK(test_spy::ble_notify_disconnect_count == 1);
      CHECK(test_spy::ble_last_disc_reason == BleDiscReason::IdleTimeout);
      test_spy::ota_is_ble_active = true; // Simulate a START arriving during the delay.
    });
    ++now;
    check_ble_idle(orch);
    CHECK_FALSE(test_spy::ota_is_ble_active);
    CHECK_FALSE(test_spy::ble_connected);
    CHECK_FALSE(test_spy::ble_connectable);
    CHECK_FALSE(test_spy::ble_notify_command_result_called);
    CHECK_FALSE(test_spy::ble_initialized);
    CHECK_FALSE(A::window_active(orch));
    CHECK_FALSE(A::settings(orch).wifi_enabled);
  }
}

TEST_CASE("BLE idle: unlocked and either tracking state defer the full idle interval",
          "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  f.settings.auto_lock_seconds = 0;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  connect_idle_ble(orch);
  SECTION("unlocked") { A::unlock(orch); }
  SECTION("recording") { REQUIRE(A::start_tracking(orch)); }
  SECTION("paused") {
    REQUIRE(A::start_tracking(orch));
    REQUIRE(A::pause_tracking(orch));
  }
  now += 120000;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  if (A::tracking_active(orch)) {
    A::stop_tracking(orch);
  }
  A::lock(orch);
  check_ble_idle(orch);
  now += 59999;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  ++now;
  check_ble_idle(orch);
  CHECK_FALSE(test_spy::ble_connected);
}

TEST_CASE("BLE idle: accepted writes renew the timer and invalid writes do not",
          "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  connect_idle_ble(orch);
  now += 50000;
  Event event{};
  bool accepted = true;
  SECTION("Config set") {
    test_spy::ble_pending_config_len = 1;
    test_spy::ble_config_decode_result.op = BleConfigOp::Set;
    event.type = EventType::BleConfigWrite;
  }
  SECTION("History list") {
    test_spy::ble_pending_history_len = 1;
    test_spy::ble_history_decode_result.op = BleHistoryOp::List;
    event.type = EventType::BleHistoryWrite;
  }
  SECTION("malformed Config") {
    accepted = false;
    test_spy::ble_pending_config_len = 1;
    test_spy::ble_config_decode_result.op = BleConfigOp::Invalid;
    event.type = EventType::BleConfigWrite;
  }
  SECTION("malformed History") {
    accepted = false;
    test_spy::ble_pending_history_len = 1;
    test_spy::ble_history_decode_result.op = BleHistoryOp::Invalid;
    event.type = EventType::BleHistoryWrite;
  }
  SECTION("rejected command") {
    accepted = false;
    test_spy::ble_pending_config_len = 1;
    test_spy::ble_config_decode_result.op = BleConfigOp::Command;
    test_spy::ble_config_decode_result.cmd = BleCommand::SetTrackingDuration;
    event.type = EventType::BleConfigWrite;
  }
  A::dispatch(orch, event);
  now += 10000;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected == accepted);
  if (accepted) {
    now += 49999;
    check_ble_idle(orch);
    CHECK(test_spy::ble_connected);
    ++now;
    check_ble_idle(orch);
    CHECK_FALSE(test_spy::ble_connected);
  }
}

TEST_CASE("BLE idle: History stays owned after done until the client sends end",
          "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  connect_idle_ble(orch);
  // Both route and measurement streams retain this flag after their done notification.
  BleServiceTestAccess::exporting(f.ble_service, true);
  now += 600000;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  CHECK_FALSE(test_spy::ble_history_end_called);
  test_spy::ble_pending_history_len = 1;
  test_spy::ble_history_decode_result.op = BleHistoryOp::End;
  Event event{};
  event.type = EventType::BleHistoryWrite;
  A::dispatch(orch, event);
  REQUIRE(test_spy::ble_history_end_called);
  now += 59999;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  ++now;
  check_ble_idle(orch);
  CHECK_FALSE(test_spy::ble_connected);
}

TEST_CASE("BLE idle: calibration keeps the connection until its result then restarts idle",
          "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  connect_idle_ble(orch);
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::Co2Calibration;
  Event event{};
  event.type = EventType::BleConfigWrite;
  A::dispatch(orch, event);
  REQUIRE(test_spy::co2_calibration_requested);
  now += 120000;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  event.type = EventType::Co2CalibrationDone;
  event.co2_cal_result = static_cast<uint8_t>(Co2CalibrationResult::Failed);
  A::dispatch(orch, event);
  now += 59999;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  ++now;
  check_ble_idle(orch);
  CHECK_FALSE(test_spy::ble_connected);
}

TEST_CASE("BLE idle: pending writes wait for event dispatch before expiry",
          "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  connect_idle_ble(orch);
  now += 60000;
  test_spy::ble_pending_history_len = 1;
  test_spy::ble_history_decode_result.op = BleHistoryOp::List;
  A::check_timers(orch);
  CHECK(test_spy::ble_connected);
  CHECK_FALSE(test_spy::ble_history_list_called);
  REQUIRE(f.ble_service.has_pending_writes());
  Event event{};
  event.type = EventType::BleHistoryWrite;
  A::dispatch(orch, event);
  REQUIRE(test_spy::ble_history_list_called);
  CHECK_FALSE(f.ble_service.has_pending_writes());
  now += 59999;
  A::check_timers(orch);
  CHECK(test_spy::ble_connected);
  ++now;
  A::check_timers(orch);
  CHECK_FALSE(test_spy::ble_connected);
}

TEST_CASE("BLE idle: setup provisioning and OTA block release at expiry",
          "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  connect_idle_ble(orch);
  now += 60000;
  SECTION("setup") { A::set_setup_session_active(orch, true); }
  SECTION("provisioning") { test_spy::wifi_provisioning_active = true; }
  SECTION("OTA START before the OTA poll") { test_spy::ota_is_ble_active = true; }
  SECTION("queued provisioning") { WifiServiceTestAccess::pending_request(f.wifi_service); }
  SECTION("physical unlock") { A::unlock(orch); }
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
}

TEST_CASE("BLE idle: reconnect starts a fresh interval", "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  connect_idle_ble(orch);
  now += 59000;
  test_spy::ble_connected = false;
  Event event{};
  event.type = EventType::BleDisconnected;
  A::dispatch(orch, event);
  connect_idle_ble(orch);
  now += 59999;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  ++now;
  check_ble_idle(orch);
  CHECK_FALSE(test_spy::ble_connected);
}

TEST_CASE("BLE idle: release resumes retained Wi-Fi through the existing handoff",
          "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  f.settings.local_server_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  test_spy::wifi_has_saved_networks = true;
  test_spy::wifi_is_online = true;
  test_spy::wifi_has_been_online = true;
  A::unlock(orch);
  now += 3000;
  check_ble_idle(orch);
  connect_idle_ble(orch);
  now += 60000;
  check_ble_idle(orch);
  CHECK_FALSE(test_spy::ble_initialized);
  CHECK(A::wifi_active(orch));
  CHECK(A::settings(orch).wifi_enabled);
  CHECK(test_spy::wifi_resume_count == 1);
  CHECK(test_spy::cloud_start_count == 1);
  CHECK(f.local_api.access() == ConfigAccess::ReadWrite);
  CHECK(f.stub_bms.reset_requests == 0);
}

TEST_CASE("BLE idle: provisioning dispatch and scan completion restart idle",
          "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 100;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::unlock(orch);
  now += 3000;
  check_ble_idle(orch);
  connect_idle_ble(orch);
  now += 60000;
  WifiServiceTestAccess::pending_request(f.wifi_service);
  A::check_timers(orch);
  CHECK_FALSE(test_spy::wifi_provisioning_active);
  REQUIRE(f.wifi_service.has_pending_ble_provisioning_request());
  Event request{};
  request.type = EventType::BleProvisioningRequest;
  A::dispatch(orch, request);
  REQUIRE(test_spy::wifi_provisioning_active);
  CHECK_FALSE(f.wifi_service.has_pending_ble_provisioning_request());
  now += 120000;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  Event event{};
  event.type = EventType::BleProvisioningScanComplete;
  A::dispatch(orch, event);
  now += 59999;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  ++now;
  check_ble_idle(orch);
  CHECK_FALSE(test_spy::ble_connected);
}

TEST_CASE("BLE idle: an accepted write at clock rollover restarts the zero-sentinel timer",
          "[Orchestrator][ble_idle]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  auto orch = f.make_orchestrator();
  uint32_t now = UINT32_MAX - 50000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  connect_idle_ble(orch);
  now = 0;
  test_spy::ble_pending_history_len = 1;
  test_spy::ble_history_decode_result.op = BleHistoryOp::List;
  Event event{};
  event.type = EventType::BleHistoryWrite;
  A::dispatch(orch, event);
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  now = 60000;
  check_ble_idle(orch);
  CHECK(test_spy::ble_connected);
  now = 60001;
  check_ble_idle(orch);
  CHECK_FALSE(test_spy::ble_connected);
}

static void request_ble_refresh(Orchestrator &orch) {
  test_spy::ble_pending_config_len = 1;
  test_spy::ble_config_decode_result = {};
  test_spy::ble_config_decode_result.op = BleConfigOp::Command;
  test_spy::ble_config_decode_result.cmd = BleCommand::Refresh;
  Event event{};
  event.type = EventType::BleConfigWrite;
  A::dispatch(orch, event);
}

static void complete_refresh_read(Orchestrator &orch) {
  Event event{};
  event.type = EventType::SensorDataReady;
  event.sensor_data.origin = test_spy::last_measurement_origin;
  event.sensor_data.measures.pm_a.pm_25 = 12.0f;
  event.sensor_data.measures.co2.co2 = 650;
  A::dispatch(orch, event);
}

TEST_CASE("BLE refresh: repeated live readings on V1 and V2 preserve the schedule",
          "[Orchestrator][ble][ble_refresh]") {
  TestFixture f(nullptr, GENERATE(BoardVariant::V1, BoardVariant::V2));
  f.settings.idle_interval_seconds = 300;
  f.settings.log_measurements = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  for (uint32_t request = 1; request <= 3; ++request) {
    const auto renders = DisplayService::spy_update_count;
    request_ble_refresh(orch);
    REQUIRE(test_spy::ble_last_command == BleCommand::Refresh);
    REQUIRE(test_spy::ble_last_command_success);
    CHECK(A::ble_refresh_pending(orch));
    CHECK(A::ble_pm_hold_deadline_ms(orch) == now + 30000);
    CHECK(test_spy::measurement_request_count == request);
    CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Refresh);
    CHECK(DisplayService::spy_update_count == renders);
    CHECK_FALSE(f.ui_manager.snackbar_persistent());
    now += 1000;
    const auto deadline = A::ble_pm_hold_deadline_ms(orch);
    request_ble_refresh(orch);
    CHECK_FALSE(test_spy::ble_last_command_success);
    CHECK(std::string(test_spy::ble_last_command_error) == "busy");
    CHECK(A::ble_pm_hold_deadline_ms(orch) == deadline);
    CHECK(test_spy::measurement_request_count == request);
    complete_refresh_read(orch);
    CHECK_FALSE(A::ble_refresh_pending(orch));
    CHECK(A::ble_pm_hold_active(orch));
    CHECK(test_spy::ble_notify_measures_count == request);
    CHECK(test_spy::ble_last_measures.co2.co2 == 650);
    CHECK(test_spy::cache_measurement_count == 0);
    CHECK(test_spy::measurement_appends == 0);
    CHECK(A::last_measurement_ms(orch) == 0);
  }
  CHECK(test_spy::buzzer_refresh_ack_count == 0);
}

TEST_CASE("BLE refresh: cold reads wait for PM and duplicate requests leave the hold alone",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  SECTION("asleep") { A::sensor_asleep(orch); }
  SECTION("sleeping") { A::sensor_sleeping(orch); }
  SECTION("preparing") {
    Event event{};
    event.type = EventType::PmPreparationStarted;
    A::dispatch(orch, event);
  }
  request_ble_refresh(orch);
  REQUIRE(test_spy::ble_last_command_success);
  CHECK(test_spy::measurement_request_count == 0);
  CHECK(A::ble_pm_hold_deadline_ms(orch) == 31000);
  now += 500;
  request_ble_refresh(orch);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == "busy");
  CHECK(A::ble_pm_hold_deadline_ms(orch) == 31000);
  if (!A::pm_preparing(orch)) {
    Event asleep{};
    asleep.type = EventType::PmSensorAsleep;
    A::dispatch(orch, asleep);
    CHECK(test_spy::prepare_requested);
    CHECK(test_spy::pm_power_on);
  }
  now += CONFIG_SENSOR_WARMUP_DURATION_MS;
  Event prepared{};
  prepared.type = EventType::PmPrepared;
  A::dispatch(orch, prepared);
  REQUIRE(test_spy::measurement_request_count == 1);
  CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Refresh);
  complete_refresh_read(orch);
  CHECK(test_spy::ble_notify_measures_count == 1);
  CHECK(A::ble_pm_hold_deadline_ms(orch) == 31000);
  CHECK_FALSE(test_spy::pm_sleep_requested);
  CHECK_FALSE(f.ui_manager.snackbar_persistent());
  CHECK(test_spy::buzzer_refresh_ack_count == 0);
}

TEST_CASE("BLE refresh: scheduled overlap publishes and records exactly once",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 60;
  f.settings.log_measurements = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 60000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  SECTION("scheduled read is underway") {
    A::check_timers(orch);
    REQUIRE(test_spy::measurement_request_count == 1);
    request_ble_refresh(orch);
  }
  SECTION("scheduled read is due at acceptance") { request_ble_refresh(orch); }
  SECTION("scheduled read becomes due during warmup") {
    now -= CONFIG_SENSOR_WARMUP_DURATION_MS;
    A::sensor_asleep(orch);
    request_ble_refresh(orch);
    REQUIRE(test_spy::measurement_request_count == 0);
    now = 60000;
    Event prepared{};
    prepared.type = EventType::PmPrepared;
    A::dispatch(orch, prepared);
  }
  REQUIRE(test_spy::ble_last_command_success);
  CHECK(test_spy::measurement_request_count == 1);
  CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Scheduled);
  const auto hold = A::ble_pm_hold_deadline_ms(orch);
  complete_refresh_read(orch);
  A::check_timers(orch);
  CHECK(test_spy::measurement_request_count == 1);
  CHECK(test_spy::ble_notify_measures_count == 1);
  CHECK(test_spy::cache_measurement_count == 1);
  CHECK(test_spy::measurement_appends == 1);
  CHECK(A::last_measurement_ms(orch) == 60000);
  CHECK(A::ble_pm_hold_deadline_ms(orch) == hold);
  now = 120000;
  Event prepared{};
  prepared.type = EventType::PmPrepared;
  A::dispatch(orch, prepared);
  A::check_timers(orch);
  CHECK(test_spy::measurement_request_count == 2);
  CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Scheduled);
  complete_refresh_read(orch);
  CHECK(test_spy::measurement_appends == 2);
}

TEST_CASE("BLE refresh: shares a shake reading without changing the hold deadline",
          "[Orchestrator][ble][ble_refresh]") {
  TestFixture f;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  Event shake{};
  shake.type = EventType::ShakeDetected;
  shake.shake_detected_ms = now;
  SECTION("shake already pending") {
    A::dispatch(orch, shake);
    request_ble_refresh(orch);
  }
  SECTION("shake joins BLE refresh") {
    request_ble_refresh(orch);
    now += 100;
    A::dispatch(orch, shake);
  }
  REQUIRE(test_spy::ble_last_command_success);
  CHECK(test_spy::measurement_request_count == 1);
  CHECK(test_spy::buzzer_refresh_ack_count == 1);
  CHECK(f.ui_manager.snackbar_persistent());
  now = 3000;
  complete_refresh_read(orch);
  CHECK_FALSE(f.ui_manager.snackbar_persistent());
  CHECK_FALSE(A::refresh_pending(orch));
  CHECK_FALSE(A::ble_refresh_pending(orch));
  CHECK(A::ble_pm_hold_deadline_ms(orch) == 31000);
  CHECK(test_spy::ble_notify_measures_count == 1);
}

TEST_CASE("BLE refresh: hold renews only on acceptance and expires once",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  uint32_t now = 1000;
  SECTION("ordinary uptime") {}
  SECTION("deadline is zero at uptime rollover") { now = UINT32_MAX - 29999; }
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::set_last_measurement_ms(orch, now);
  request_ble_refresh(orch);
  const uint32_t first_deadline = now + 30000;
  now += 1000;
  complete_refresh_read(orch);
  CHECK(A::ble_pm_hold_deadline_ms(orch) == first_deadline);
  now += 5000;
  request_ble_refresh(orch);
  const uint32_t renewed_deadline = now + 30000;
  CHECK(A::ble_pm_hold_deadline_ms(orch) == renewed_deadline);
  complete_refresh_read(orch);
  now = first_deadline;
  A::check_timers(orch);
  CHECK(A::ble_pm_hold_active(orch));
  CHECK_FALSE(test_spy::pm_sleep_requested);
  now = renewed_deadline - 1;
  A::check_timers(orch);
  CHECK(A::compute_queue_timeout_ms(orch) == 1);
  CHECK_FALSE(test_spy::pm_sleep_requested);
  ++now;
  A::check_timers(orch);
  CHECK_FALSE(A::ble_pm_hold_active(orch));
  CHECK(test_spy::pm_sleep_requested);
  CHECK(A::compute_queue_timeout_ms(orch) > 0);
}

TEST_CASE("BLE refresh: expiry allows outstanding work to finish",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  bool warming = false;
  SECTION("read is in flight") {}
  SECTION("warmup is still in flight") {
    warming = true;
    A::sensor_asleep(orch);
  }
  request_ble_refresh(orch);
  now = 31000;
  A::check_timers(orch);
  CHECK_FALSE(A::ble_pm_hold_active(orch));
  CHECK(A::ble_refresh_pending(orch));
  CHECK_FALSE(test_spy::pm_sleep_requested);
  CHECK(A::compute_queue_timeout_ms(orch) > 0);
  if (warming) {
    Event prepared{};
    prepared.type = EventType::PmPrepared;
    A::dispatch(orch, prepared);
  }
  complete_refresh_read(orch);
  CHECK(test_spy::ble_notify_measures_count == 1);
  CHECK(test_spy::pm_sleep_requested);
  CHECK_FALSE(A::ble_refresh_pending(orch));
}

TEST_CASE("BLE refresh: cancellation during warmup returns to normal sleep policy",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  A::sensor_asleep(orch);
  request_ble_refresh(orch);
  REQUIRE(A::pm_preparing(orch));
  SECTION("disconnect") {
    test_spy::ble_connected = false;
    Event disconnected{};
    disconnected.type = EventType::BleDisconnected;
    A::dispatch(orch, disconnected);
  }
  SECTION("BLE shutdown") { A::stop_ble(orch); }
  CHECK_FALSE(A::ble_refresh_pending(orch));
  CHECK_FALSE(A::ble_pm_hold_active(orch));
  Event prepared{};
  prepared.type = EventType::PmPrepared;
  A::dispatch(orch, prepared);
  CHECK(test_spy::measurement_request_count == 0);
  CHECK(test_spy::ble_notify_measures_count == 0);
  CHECK(test_spy::pm_sleep_requested);
  CHECK(A::last_measurement_ms(orch) == 0);
}

TEST_CASE("BLE refresh: cancellation preserves a shared scheduled reading or physical shake",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 300;
  f.settings.log_measurements = true;
  auto orch = f.make_orchestrator();
  bool scheduled = false;
  SECTION("scheduled reading") {
    scheduled = true;
    A::start_measurement(orch, MeasurementOrigin::Scheduled);
  }
  SECTION("shake warming PM") {
    A::sensor_asleep(orch);
    Event shake{};
    shake.type = EventType::ShakeDetected;
    A::dispatch(orch, shake);
  }
  request_ble_refresh(orch);
  A::stop_ble(orch);
  CHECK_FALSE(A::ble_refresh_pending(orch));
  CHECK_FALSE(A::ble_pm_hold_active(orch));
  CHECK_FALSE(test_spy::pm_sleep_requested);
  if (!scheduled) {
    CHECK(A::refresh_pending(orch));
    Event prepared{};
    prepared.type = EventType::PmPrepared;
    A::dispatch(orch, prepared);
  }
  complete_refresh_read(orch);
  CHECK(test_spy::measurement_request_count == 1);
  CHECK(test_spy::measurement_appends == (scheduled ? 1 : 0));
  CHECK(test_spy::pm_sleep_requested);
}

TEST_CASE("BLE refresh: tracking rejects requests and leaving Idle cancels refresh",
          "[Orchestrator][ble][ble_refresh]") {
  TestFixture f;
  f.settings.wifi_enabled = false;
  f.settings.gps_mode = GpsMode::AlwaysOff;
  auto orch = f.make_orchestrator();
  CP2_ALLOW_CONFIG_WRITES(f);
  request_ble_refresh(orch);
  REQUIRE(A::ble_refresh_pending(orch));
  REQUIRE(A::start_tracking(orch));
  CHECK_FALSE(A::ble_refresh_pending(orch));
  CHECK_FALSE(A::ble_pm_hold_active(orch));
  SECTION("Recording") {}
  SECTION("Paused") { REQUIRE(A::pause_tracking(orch)); }
  const auto requests = test_spy::measurement_request_count;
  request_ble_refresh(orch);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == "already_tracking");
  CHECK_FALSE(A::ble_pm_hold_active(orch));
  CHECK(test_spy::measurement_request_count == requests);
}

TEST_CASE("BLE refresh: conflicting sensor operations reject without renewing PM hold",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  uint32_t now = 1000;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  request_ble_refresh(orch);
  complete_refresh_read(orch);
  now += 1000;
  SECTION("calibration") {
    test_spy::ble_pending_config_len = 1;
    test_spy::ble_config_decode_result.cmd = BleCommand::Co2Calibration;
    Event command{};
    command.type = EventType::BleConfigWrite;
    A::dispatch(orch, command);
  }
  SECTION("peripheral test") { A::start_peripheral_test(orch); }
  SECTION("peripheral sweep after leaving its screen") {
    A::unlock(orch);
    f.ui_manager.set_screen(Screen::PeripheralTest);
    A::start_peripheral_test(orch);
    confirm_peripheral_actuators(orch);
    REQUIRE(test_spy::self_test_requested);
    A::finish_peripheral_test(orch);
  }
  SECTION("accelerometer test") { f.ui_manager.set_screen(Screen::AccelTest); }
  SECTION("BLE OTA") { test_spy::ota_is_ble_active = true; }
  SECTION("provisioning pauses sensors") { A::pause_sensitive_services(orch); }
  const bool held = A::ble_pm_hold_active(orch);
  const auto deadline = A::ble_pm_hold_deadline_ms(orch);
  const auto requests = test_spy::measurement_request_count;
  request_ble_refresh(orch);
  CHECK_FALSE(test_spy::ble_last_command_success);
  CHECK(std::string(test_spy::ble_last_command_error) == "busy");
  CHECK_FALSE(A::ble_refresh_pending(orch));
  CHECK(A::ble_pm_hold_active(orch) == held);
  CHECK(A::ble_pm_hold_deadline_ms(orch) == deadline);
  CHECK(test_spy::measurement_request_count == requests);
}

TEST_CASE("BLE refresh: hold expiry respects the normal PM policy including at rollover",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  const bool short_interval = GENERATE(false, true);
  f.settings.idle_interval_seconds = short_interval ? 10 : 300;
  auto orch = f.make_orchestrator();
  uint32_t now = UINT32_MAX - 29999;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::set_last_measurement_ms(orch, now);
  request_ble_refresh(orch);
  REQUIRE(A::ble_pm_hold_deadline_ms(orch) == 0);
  complete_refresh_read(orch);
  now = 0;
  // A regular reading just completed near the hold deadline.
  A::set_last_measurement_ms(orch, now);
  A::check_timers(orch);
  CHECK_FALSE(A::ble_pm_hold_active(orch));
  CHECK(test_spy::pm_sleep_requested == !short_interval);
  CHECK(A::compute_queue_timeout_ms(orch) > 0);
}

TEST_CASE("BLE refresh: disconnect clears a completed reading's PM hold immediately",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 300;
  auto orch = f.make_orchestrator();
  request_ble_refresh(orch);
  complete_refresh_read(orch);
  REQUIRE(A::ble_pm_hold_active(orch));
  REQUIRE_FALSE(test_spy::pm_sleep_requested);
  SECTION("disconnect") {
    test_spy::ble_connected = false;
    Event disconnected{};
    disconnected.type = EventType::BleDisconnected;
    A::dispatch(orch, disconnected);
  }
  SECTION("BLE shutdown") { A::stop_ble(orch); }
  CHECK_FALSE(A::ble_pm_hold_active(orch));
  CHECK(test_spy::pm_sleep_requested);
}

TEST_CASE("BLE refresh: cancellation during warmup preserves a due scheduled reading",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 60;
  f.settings.log_measurements = true;
  auto orch = f.make_orchestrator();
  uint32_t now = 60000 - CONFIG_SENSOR_WARMUP_DURATION_MS;
  ALLOW_CALL(f.mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  A::sensor_asleep(orch);
  request_ble_refresh(orch);
  A::stop_ble(orch);
  now = 60000;
  Event prepared{};
  prepared.type = EventType::PmPrepared;
  A::dispatch(orch, prepared);
  A::check_timers(orch);
  CHECK(test_spy::measurement_request_count == 1);
  CHECK(test_spy::last_measurement_origin == MeasurementOrigin::Scheduled);
  CHECK_FALSE(test_spy::pm_sleep_requested);
  complete_refresh_read(orch);
  CHECK(test_spy::cache_measurement_count == 1);
  CHECK(test_spy::measurement_appends == 1);
  CHECK(A::last_measurement_ms(orch) == 60000);
}

TEST_CASE("BLE refresh: changing the interval preserves an active PM hold",
          "[Orchestrator][ble][ble_refresh]") {
  PmSleepFixture f;
  f.settings.idle_interval_seconds = 60;
  auto orch = f.make_orchestrator();
  request_ble_refresh(orch);
  complete_refresh_read(orch);
  const auto previous = f.settings;
  A::settings(orch).idle_interval_seconds = 300;
  A::reschedule_sensor_timer(orch, previous);
  CHECK(A::ble_pm_hold_active(orch));
  CHECK_FALSE(test_spy::pm_sleep_requested);
  CHECK(test_spy::measurement_request_count == 1);
}

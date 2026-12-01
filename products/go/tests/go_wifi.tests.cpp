/**
 * AirGradient Go — WifiService unit tests
 *
 * Drives saved-credentials, factory-fallback, callback adapters, the
 * initial-connect deadline, and shutdown behaviour through friend-class
 * access. WifiManager is the real one, linked against a fake WifiHal.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "go_wifi.h"

#include "fake_config_store.h"
#include "go_events.h"
#include "hal/ble_server.h"
#include "hal/http_server.h"
#include "hal/wifi_hal.h"
#include "mock_ble.h"
#include "rtos.h"
#include "services/local_server.h"
#include "services/provisioning_manager.h"
#include "services/wifi_manager.h"
#include "types/provisioning_types.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int LOCAL_API_ROUTE_COUNT = 6;

// ---------------------------------------------------------------------------
// FakeWifiHal — minimal in-memory HAL for WifiManager
// ---------------------------------------------------------------------------

class FakeWifiHal : public WifiHal {
public:
  uint32_t init_calls = 0;
  uint32_t deinit_calls = 0;
  WifiStatus init_status = WifiStatus::Ok;
  WifiStatus stop_mdns_status = WifiStatus::Ok;
  WifiStatus init() override {
    ++init_calls;
    return init_status;
  }
  void deinit() override { ++deinit_calls; }

  WifiStatus set_mode(WifiMode mode) override {
    _mode = mode;
    last_mode_set = mode;
    if (mode == WifiMode::Off && call_log != nullptr) {
      call_log->push_back("wifi_off");
    }
    return WifiStatus::Ok;
  }
  WifiMode get_mode() const override { return _mode; }

  WifiStatus connect_sta(const char *ssid, const char *password) override {
    if (call_log != nullptr) {
      call_log->push_back("wifi_connect");
    }
    ++connect_calls;
    last_ssid = ssid != nullptr ? ssid : "";
    last_password = password != nullptr ? password : "";
    return connect_status;
  }
  WifiStatus disconnect_sta() override {
    if (call_log != nullptr) {
      call_log->push_back("wifi_disconnect");
    }
    ++disconnect_calls;
    return WifiStatus::Ok;
  }

  WifiStatus set_static_ip(const WifiStaticIpConfig &cfg) override {
    last_static_ip = cfg;
    ++set_static_ip_calls;
    return WifiStatus::Ok;
  }
  WifiStatus clear_static_ip() override {
    ++clear_static_ip_calls;
    return WifiStatus::Ok;
  }

  WifiStatus start_scan(const WifiScanConfig &) override {
    ++scan_calls;
    return scan_status;
  }
  WifiStatus start_ap(const WifiApConfig &) override { return WifiStatus::Ok; }
  WifiStatus stop_ap() override { return WifiStatus::Ok; }

  WifiStatusSnapshot get_status() const override {
    WifiStatusSnapshot s;
    s.mode = _mode;
    s.rssi = -55;
    return s;
  }
  WifiStatus set_power_save(WifiPowerSave mode) override {
    ++set_power_save_calls;
    last_power_save = mode;
    return set_power_save_status;
  }
  WifiStatus start_mdns(const WifiMdnsConfig &config) override {
    ++start_mdns_calls;
    last_mdns_hostname = config.hostname != nullptr ? config.hostname : "";
    last_mdns_services.clear();
    for (uint8_t i = 0; i < config.service_count; ++i) {
      const WifiMdnsServiceRecord &service = config.services[i];
      CapturedMdnsService captured{};
      captured.service_type = service.service_type != nullptr ? service.service_type : "";
      captured.port = service.port;
      for (uint8_t j = 0; j < service.txt_count; ++j) {
        captured.txt.emplace_back(service.txt_keys[j], service.txt_values[j]);
      }
      last_mdns_services.push_back(captured);
    }
    if (call_log != nullptr) {
      call_log->push_back("mdns_start");
    }
    return start_mdns_status;
  }
  WifiStatus stop_mdns() override {
    ++stop_mdns_calls;
    if (call_log != nullptr) {
      call_log->push_back("mdns_stop");
    }
    return stop_mdns_status;
  }

  WifiStatus arm_dhcp_timeout(uint32_t) override { return WifiStatus::Ok; }
  WifiStatus cancel_dhcp_timeout() override { return WifiStatus::Ok; }
  WifiStatus arm_retry_timer(uint32_t) override { return WifiStatus::Ok; }
  WifiStatus cancel_retry_timer() override { return WifiStatus::Ok; }

  void set_on_sta_connected(WifiConnectedCallback cb) override { sta_connected_cb = std::move(cb); }
  void set_on_sta_disconnected(std::function<void(int)> cb) override {
    sta_disconnected_cb = std::move(cb);
  }
  void set_on_got_ip(WifiGotIpCallback cb) override { got_ip_cb = std::move(cb); }
  void set_on_scan_complete(WifiScanCompleteCallback cb) override { scan_cb = std::move(cb); }
  void set_on_ap_client_joined(WifiApClientJoinedCallback) override {}
  void set_on_ap_client_left(WifiApClientLeftCallback) override {}
  void set_on_dhcp_timeout(std::function<void()>) override {}
  void set_on_retry_due(std::function<void()>) override {}

  // Observables
  int connect_calls = 0;
  int scan_calls = 0;
  WifiStatus scan_status = WifiStatus::Ok;
  WifiStatus connect_status = WifiStatus::Ok;
  int disconnect_calls = 0;
  int set_static_ip_calls = 0;
  int clear_static_ip_calls = 0;
  int set_power_save_calls = 0;
  WifiMode last_mode_set = WifiMode::Off;
  WifiPowerSave last_power_save = WifiPowerSave::MinModem;
  WifiStatus set_power_save_status = WifiStatus::Ok;
  std::string last_ssid;
  std::string last_password;
  WifiStaticIpConfig last_static_ip{};
  struct CapturedMdnsService {
    std::string service_type;
    uint16_t port = 0;
    std::vector<std::pair<std::string, std::string>> txt;
  };
  WifiStatus start_mdns_status = WifiStatus::Ok;
  int start_mdns_calls = 0;
  int stop_mdns_calls = 0;
  std::string last_mdns_hostname;
  std::vector<CapturedMdnsService> last_mdns_services;
  std::vector<std::string> *call_log = nullptr;

  WifiConnectedCallback sta_connected_cb;
  std::function<void(int)> sta_disconnected_cb;
  WifiGotIpCallback got_ip_cb;
  WifiScanCompleteCallback scan_cb;

private:
  WifiMode _mode = WifiMode::Off;
};

// ---------------------------------------------------------------------------
// No-op stubs for the borrowed BLE / HTTP server refs.
// CP2.2 never touches them; CP2.3 wires provisioning.
// ---------------------------------------------------------------------------

class StubBleServer : public AgBleServer {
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

class StubHttpServer : public HttpServer {
public:
  bool start(uint16_t port) override {
    ++start_calls;
    last_port = port;
    if (call_log != nullptr) {
      call_log->push_back("http_start");
    }
    return start_result;
  }
  void stop() override {
    ++stop_calls;
    if (call_log != nullptr) {
      call_log->push_back("http_stop");
    }
  }
  bool register_route(HttpMethod, const char *, HttpHandler) override {
    ++register_calls;
    const bool success =
        register_result && (register_fail_on == 0 || register_calls != register_fail_on);
    if (success) {
      ++active_routes;
    }
    return success;
  }
  bool unregister_route(HttpMethod, const char *) override {
    ++unregister_calls;
    if (active_routes > 0) {
      --active_routes;
    }
    if (call_log != nullptr) {
      call_log->push_back("route_end");
    }
    return true;
  }
  void unregister_all() override {
    ++unregister_all_calls;
    active_routes = 0;
  }

  bool start_result = true;
  bool register_result = true;
  int register_fail_on = 0;
  int start_calls = 0;
  int stop_calls = 0;
  int register_calls = 0;
  int unregister_calls = 0;
  int unregister_all_calls = 0;
  int active_routes = 0;
  uint16_t last_port = 0;
  std::vector<std::string> *call_log = nullptr;
};

class StubLocalProviders : public MeasuresProvider, public ConfigProvider, public ActionHandler {
public:
  Measures get_measures() override { return {}; }
  SystemInfo get_system_info() override { return {}; }
  LocalServerConfig get_config() override { return {}; }
  ConfigSubmitResult submit_config(const LocalServerConfig &) override {
    return {ConfigSubmitStatus::Accepted, ConfigFieldId::None};
  }
  ActionResult trigger(ActionId) override { return {ActionStatus::Dispatched}; }
};

// ---------------------------------------------------------------------------
// FakeRTOS — controls queue admission and time, captures accepted events.
// ---------------------------------------------------------------------------

class FakeRTOS : public FreeRTOS {
public:
  uint64_t get_time_ms_impl() override { return now_ms; }
  bool queue_send_impl(RtosQueueHandle, const void *item, uint32_t timeout_ms) override {
    ++queue_send_calls;
    last_queue_send_timeout_ms = timeout_ms;
    if (item == nullptr || !accept_queue_sends) {
      return false;
    }
    captured.push_back(*static_cast<const Event *>(item));
    return true;
  }

  void task_notify_send_impl(RtosTaskHandle task, uint32_t value) override {
    notified_tasks.push_back(task);
    notifications.push_back(value);
  }
  std::vector<RtosTaskHandle> notified_tasks;
  std::vector<uint32_t> notifications;

  void set_now(uint64_t ms) { now_ms = ms; }
  void advance(uint64_t ms) { now_ms += ms; }
  bool has_event(EventType t) const {
    for (const auto &e : captured) {
      if (e.type == t)
        return true;
    }
    return false;
  }
  const Event *first_event(EventType t) const {
    for (const auto &e : captured) {
      if (e.type == t)
        return &e;
    }
    return nullptr;
  }

  uint64_t now_ms = 0;
  bool accept_queue_sends = true;
  uint32_t queue_send_calls = 0;
  uint32_t last_queue_send_timeout_ms = UINT32_MAX;
  std::vector<Event> captured;
};

} // namespace

// ---------------------------------------------------------------------------
// WifiServiceTestAccess — friend for private state inspection.
// ---------------------------------------------------------------------------

class WifiServiceTestAccess {
public:
  static RtosTaskHandle install_worker(WifiService &s) {
    s._suspend_task = reinterpret_cast<RtosTaskHandle>(1);
    s._suspend_done_sem.create();
    return s._suspend_task;
  }
  static RtosTaskHandle worker(const WifiService &s) { return s._suspend_task; }
  static void finish_suspend(WifiService &s,
                             WifiService::SuspendMode mode = WifiService::SuspendMode::StopWifi) {
    s._run_suspend(mode);
  }
  static ProvisioningManager *provisioning_manager(const WifiService &s) { return s._prov; }
  static uint32_t deadline(const WifiService &s) { return s._initial_connect_deadline_ms; }
  static uint32_t reconnect_at(const WifiService &s) { return s._reconnect_at_ms; }
  static bool clear_pending(const WifiService &s) { return s._clear_deadline_pending.load(); }
  static bool provisioning_connected_event_pending(const WifiService &s) {
    return s._provisioning_connected_event_pending.load();
  }
  static bool provisioning_active(const WifiService &s) { return s._provisioning_active; }
  static bool local_http_active(const WifiService &s) { return s._local_http_active; }
  static void set_provisioning_active(WifiService &s, bool active) {
    s._provisioning_active = active;
  }
  static void set_switching_transport(WifiService &s, bool on) { s._switching_transport = on; }
  static void set_transport(WifiService &s, ProvisioningTransport t) { s._transport = t; }
  static void on_provisioning_event(WifiService &s, const ProvisioningEventInfo &info) {
    s._on_provisioning_event(info);
  }
};

namespace {

uint8_t event_queue_sentinel = 0;

// Common fixture: real WifiManager backed by FakeWifiHal + fake store.
struct Fixture {
  FakeRTOS rtos;
  FakeWifiHal hal;
  FakeConfigStore store;
  WifiManager wifi{hal, store};
  StubBleServer ble;
  StubHttpServer http;
  StubLocalProviders providers;
  LocalServer local_server{http, {providers, &providers, ConfigAccess::ReadWrite, &providers}};
  WifiService svc;

  explicit Fixture(const WifiService::Config &config = {}, AgBleServer *ble_override = nullptr)
      : svc(&event_queue_sentinel,
            WifiService::Deps{wifi, ble_override != nullptr ? *ble_override : ble, http,
                              local_server},
            config) {
    RTOS::set_instance(&rtos);
  }

  ~Fixture() { RTOS::set_instance(nullptr); }

  // Seed one saved network so auto-connect resolves directly (no scan).
  void seed_network() { wifi.add_network("saved", "pw"); }
};

} // namespace

// ---------------------------------------------------------------------------
// Saved-credential connect
// ---------------------------------------------------------------------------

TEST_CASE("has_saved_networks forwards to WifiManager", "[go_wifi][creds]") {
  Fixture f;
  CHECK_FALSE(f.svc.has_saved_networks());
  f.seed_network();
  CHECK(f.svc.has_saved_networks());
}

TEST_CASE("connect_with_saved_credentials sets STA mode, calls connect, arms 30s deadline",
          "[go_wifi][saved]") {
  Fixture f;
  f.seed_network();
  f.rtos.set_now(1000);

  f.svc.connect_with_saved_credentials();

  CHECK(f.hal.last_mode_set == WifiMode::Sta);
  CHECK(f.hal.set_power_save_calls == 1);
  CHECK(f.hal.last_power_save == WifiPowerSave::None);
  CHECK(f.hal.connect_calls == 1);
  CHECK(f.hal.last_ssid == "saved"); // single saved network resolved directly
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 1000 + 30000);
  CHECK(f.svc.is_connecting());
  CHECK_FALSE(f.svc.is_online());
}

TEST_CASE("connect_with_saved_credentials applies static IP when provided",
          "[go_wifi][saved][static_ip]") {
  Fixture f;
  f.seed_network();

  WifiStaticIpConfig ip{};
  ip.ip = 0x0100A8C0;
  ip.netmask = 0x00FFFFFF;
  f.svc.connect_with_saved_credentials(&ip);

  CHECK(f.hal.set_static_ip_calls == 1);
  CHECK(f.hal.last_static_ip.ip == 0x0100A8C0);
}

TEST_CASE("connect_with_saved_credentials clears static IP when nullptr",
          "[go_wifi][saved][static_ip]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials(nullptr);
  CHECK(f.hal.clear_static_ip_calls == 1);
  CHECK(f.hal.set_static_ip_calls == 0);
}

TEST_CASE("connect_with_saved_credentials with no saved networks posts WifiDisconnected, "
          "bounded delivery",
          "[go_wifi][saved][disconnect]") {
  Fixture f; // store empty

  f.svc.connect_with_saved_credentials();

  // WifiManager::connect() returned NotFound — no driver call.
  CHECK(f.hal.connect_calls == 0);
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 30000);

  const Event *evt = f.rtos.first_event(EventType::WifiDisconnected);
  REQUIRE(evt != nullptr);
  CHECK(evt->wifi_disconnect_reason == static_cast<uint8_t>(WifiDisconnectReason::no_ap_found));
}

// ---------------------------------------------------------------------------
// Factory-default fallback
// ---------------------------------------------------------------------------

TEST_CASE("try_default_fallback_credentials connects with airgradient/cleanair transiently, "
          "arms 15s deadline",
          "[go_wifi][fallback]") {
  Fixture f;
  f.rtos.set_now(5000);

  f.svc.try_default_fallback_credentials();

  CHECK(f.hal.last_mode_set == WifiMode::Sta);
  CHECK(f.hal.set_power_save_calls == 1);
  CHECK(f.hal.last_power_save == WifiPowerSave::None);
  REQUIRE(f.hal.connect_calls == 1);
  CHECK(f.hal.last_ssid == "airgradient");
  CHECK(f.hal.last_password == "cleanair");
  // Explicit SSID is transient: nothing written to the saved-networks store.
  CHECK_FALSE(f.svc.has_saved_networks());
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 5000 + 15000);
}

TEST_CASE("Stationary connect continues when disabling power save fails",
          "[go_wifi][saved][power-save]") {
  Fixture f;
  f.seed_network();
  f.hal.set_power_save_status = WifiStatus::Failed;

  f.svc.connect_with_saved_credentials();

  CHECK(f.hal.set_power_save_calls == 1);
  CHECK(f.hal.connect_calls == 1);
}

TEST_CASE("factory startup keeps its deadline after an immediate driver failure",
          "[go_wifi][fallback][tick]") {
  Fixture f;
  f.hal.connect_status = WifiStatus::Failed;
  f.rtos.set_now(1000);
  f.svc.try_default_fallback_credentials();
  REQUIRE(f.svc.is_connecting());
  REQUIRE(f.svc.next_deadline_ms() == 16000);
  REQUIRE(f.rtos.has_event(EventType::WifiDisconnected));
  f.rtos.captured.clear();

  f.svc.tick(15999);
  CHECK(f.rtos.captured.empty());
  f.svc.tick(16000);
  const auto *event = f.rtos.first_event(EventType::WifiConnectionTimeout);
  REQUIRE(event != nullptr);
  CHECK_FALSE(f.svc.is_connecting());
  CHECK(f.hal.connect_calls == 1);
}

TEST_CASE("factory success cancels its startup timeout even if the link drops before tick",
          "[go_wifi][fallback][tick]") {
  Fixture f;
  f.svc.try_default_fallback_credentials();
  f.hal.got_ip_cb(0x0100A8C0);
  f.hal.sta_disconnected_cb(/*WIFI_REASON_AUTH_EXPIRE*/ 2);
  f.rtos.captured.clear();

  f.svc.tick(15000);
  CHECK(f.rtos.captured.empty());
  CHECK(f.svc.next_deadline_ms() == 0);
  CHECK(f.svc.has_been_online());
}

TEST_CASE("fallback path does not request static IP", "[go_wifi][fallback]") {
  Fixture f;
  f.svc.try_default_fallback_credentials();
  CHECK(f.hal.set_static_ip_calls == 0);
  CHECK(f.hal.clear_static_ip_calls == 1);
}

// ---------------------------------------------------------------------------
// Callback adapters
// ---------------------------------------------------------------------------

TEST_CASE("on_got_ip updates online state, latches deadline-clear, posts WifiConnected",
          "[go_wifi][callbacks]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  REQUIRE(WifiServiceTestAccess::deadline(f.svc) != 0);

  REQUIRE(f.hal.got_ip_cb);
  f.hal.got_ip_cb(0x0100A8C0);

  CHECK(f.svc.is_online());
  CHECK(f.svc.has_been_online());
  CHECK(f.svc.ip() == 0x0100A8C0);
  CHECK(WifiServiceTestAccess::clear_pending(f.svc));

  const Event *evt = f.rtos.first_event(EventType::WifiConnected);
  REQUIRE(evt != nullptr);
  CHECK(evt->wifi_ip == 0x0100A8C0);
}

TEST_CASE("on_disconnected clears online and posts WifiDisconnected with reason",
          "[go_wifi][callbacks]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x0100A8C0);
  f.rtos.captured.clear();

  // Drive WifiManager's disconnect path through raw ESP-IDF code 2
  // (WIFI_REASON_AUTH_EXPIRE) — maps to auth_failed.
  REQUIRE(f.hal.sta_disconnected_cb);
  f.hal.sta_disconnected_cb(/*WIFI_REASON_AUTH_EXPIRE*/ 2);

  CHECK_FALSE(f.svc.is_online());

  const Event *evt = f.rtos.first_event(EventType::WifiDisconnected);
  REQUIRE(evt != nullptr);
  CHECK(evt->wifi_disconnect_reason == static_cast<uint8_t>(WifiDisconnectReason::auth_failed));
}

TEST_CASE("on_disconnected suppresses requested_by_user (no event)", "[go_wifi][callbacks]") {
  Fixture f;
  // disconnect() before any connect emits requested_by_user synthetically;
  // service must swallow it because the service's own teardown drives it.
  f.svc.connect_with_saved_credentials(); // arms internal state
  f.rtos.captured.clear();
  f.wifi.disconnect();
  CHECK_FALSE(f.rtos.has_event(EventType::WifiDisconnected));
}

// ---------------------------------------------------------------------------
// tick() — deadline lifecycle
// ---------------------------------------------------------------------------

TEST_CASE("tick clears deadline after on_got_ip latches the pending flag", "[go_wifi][tick]") {
  Fixture f;
  f.seed_network();
  f.rtos.set_now(1000);
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01010101);
  REQUIRE(WifiServiceTestAccess::clear_pending(f.svc));

  f.svc.tick(2000);

  CHECK(WifiServiceTestAccess::deadline(f.svc) == 0);
  CHECK_FALSE(WifiServiceTestAccess::clear_pending(f.svc));
}

TEST_CASE("tick fires WifiConnectionTimeout on deadline expiry", "[go_wifi][tick]") {
  Fixture f;
  f.rtos.set_now(0);
  f.svc.try_default_fallback_credentials(); // arms 15s deadline at t=0
  REQUIRE(WifiServiceTestAccess::deadline(f.svc) == 15000);
  f.rtos.captured.clear();

  f.svc.tick(14999);
  CHECK_FALSE(f.rtos.has_event(EventType::WifiConnectionTimeout));

  f.svc.tick(15000);
  const Event *evt = f.rtos.first_event(EventType::WifiConnectionTimeout);
  REQUIRE(evt != nullptr);
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 0);
}

TEST_CASE("tick is a no-op when no deadline armed", "[go_wifi][tick]") {
  Fixture f;
  f.svc.tick(60000);
  CHECK(f.rtos.captured.empty());
}

TEST_CASE("connect timeout retries event delivery when the central queue is full",
          "[go_wifi][fallback][tick][queue_retry]") {
  Fixture f;
  f.svc.try_default_fallback_credentials();
  f.rtos.captured.clear();
  f.rtos.accept_queue_sends = false;
  f.svc.tick(15000);
  REQUIRE(f.svc.next_deadline_ms() == 15000);
  REQUIRE(f.rtos.captured.empty());

  f.rtos.accept_queue_sends = true;
  f.svc.tick(15001);
  REQUIRE(f.rtos.captured.size() == 1);
  CHECK(f.rtos.captured.front().type == EventType::WifiConnectionTimeout);
  CHECK(f.svc.next_deadline_ms() == 0);
  f.svc.tick(15002);
  CHECK(f.rtos.captured.size() == 1);
}

// ---------------------------------------------------------------------------
// Runtime reconnect
// ---------------------------------------------------------------------------

TEST_CASE("schedule_reconnect arms the reconnect timer reconnect_delay_ms out",
          "[go_wifi][reconnect]") {
  Fixture f;
  f.seed_network();
  f.rtos.set_now(1000);

  f.svc.schedule_reconnect();

  // Default reconnect_delay_ms == 5000.
  CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 1000 + 5000);
  // No connect issued yet — that happens from tick().
  CHECK(f.hal.connect_calls == 0);
}

TEST_CASE("schedule_reconnect without saved networks never selects factory credentials",
          "[go_wifi][reconnect][saved]") {
  Fixture f; // store empty
  f.rtos.set_now(1000);

  f.svc.schedule_reconnect();

  CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 1000 + 5000);
  f.svc.tick(6000);
  CHECK(f.hal.connect_calls == 0);
  CHECK(f.rtos.has_event(EventType::WifiDisconnected));
}

TEST_CASE("tick fires the reconnect without resetting has_been_online", "[go_wifi][reconnect]") {
  Fixture f;
  f.seed_network();
  // First online, then a runtime drop -> schedule reconnect.
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01010101);
  REQUIRE(f.svc.has_been_online());

  f.rtos.set_now(1000);
  f.svc.schedule_reconnect();
  REQUIRE(WifiServiceTestAccess::reconnect_at(f.svc) == 1000 + 5000);
  const int connects_before = f.hal.connect_calls;

  // Not yet due (reconnect_at == 6000).
  f.svc.tick(5999);
  CHECK(f.hal.connect_calls == connects_before);

  // Due: re-issues the saved connect, original deadline and latch preserved.
  f.svc.tick(6000);
  CHECK(f.hal.connect_calls == connects_before + 1);
  CHECK(f.hal.last_ssid == "saved");
  CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 0);
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 31000); // original window is not renewed
  CHECK(f.svc.has_been_online());                         // not reset
}

TEST_CASE("tick reconnects a fallback-only session without saving credentials",
          "[go_wifi][reconnect][fallback]") {
  Fixture f;
  f.rtos.set_now(1000);

  f.svc.try_default_fallback_credentials();
  f.hal.got_ip_cb(0x01010101);
  f.svc.tick(1000); // consume the deferred initial-deadline clear
  REQUIRE(f.svc.has_been_online());
  REQUIRE(WifiServiceTestAccess::deadline(f.svc) == 0);
  REQUIRE_FALSE(f.svc.has_saved_networks());

  f.rtos.captured.clear();
  REQUIRE(f.hal.sta_disconnected_cb);
  f.hal.sta_disconnected_cb(/*WIFI_REASON_AUTH_EXPIRE*/ 2);
  REQUIRE_FALSE(f.svc.is_online());
  REQUIRE(f.rtos.has_event(EventType::WifiDisconnected));

  WifiStaticIpConfig static_ip{};
  static_ip.ip = 0x0200A8C0;
  f.svc.schedule_reconnect(&static_ip);
  REQUIRE(WifiServiceTestAccess::reconnect_at(f.svc) == 1000 + 5000);
  const int connects_before = f.hal.connect_calls;

  f.svc.tick(5999);
  CHECK(f.hal.connect_calls == connects_before);

  f.svc.tick(6000);
  CHECK(f.hal.connect_calls == connects_before + 1);
  CHECK(f.hal.last_ssid == "airgradient");
  CHECK(f.hal.last_password == "cleanair");
  CHECK(f.hal.set_static_ip_calls == 0);
  CHECK(f.hal.clear_static_ip_calls == 2);
  CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 0);
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 0);
  CHECK(f.svc.has_been_online());
  CHECK_FALSE(f.svc.has_saved_networks());

  // A terminal failure of the runtime attempt can drive another identical
  // orchestrator-scheduled cycle without falling back to bring-up policy.
  f.hal.sta_disconnected_cb(/*WIFI_REASON_AUTH_EXPIRE*/ 2);
  f.rtos.set_now(6000);
  f.svc.schedule_reconnect(&static_ip);
  f.svc.tick(11000);
  CHECK(f.hal.connect_calls == connects_before + 2);
  CHECK(f.hal.last_ssid == "airgradient");
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 0);
  CHECK(f.svc.has_been_online());
}

TEST_CASE("normal runtime reconnect never uses factory Wi-Fi when saved networks disappear",
          "[go_wifi][reconnect][saved]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x0100A8C0);
  f.hal.sta_disconnected_cb(/*WIFI_REASON_AUTH_EXPIRE*/ 2);
  f.wifi.clear_networks();
  f.rtos.captured.clear();

  f.svc.schedule_reconnect();
  f.svc.tick(5000);

  CHECK(f.hal.connect_calls == 1); // only the original saved-network attempt
  CHECK(f.hal.last_ssid == "saved");
  CHECK(f.svc.has_been_online());
  const auto *event = f.rtos.first_event(EventType::WifiDisconnected);
  REQUIRE(event != nullptr);
  CHECK(event->wifi_disconnect_reason == static_cast<uint8_t>(WifiDisconnectReason::no_ap_found));
}

TEST_CASE("manufacturing runtime reconnect retains factory credentials with saved networks present",
          "[go_wifi][reconnect][fallback]") {
  Fixture f;
  f.seed_network();
  f.svc.try_default_fallback_credentials();
  f.hal.got_ip_cb(0x0100A8C0);
  f.hal.sta_disconnected_cb(/*WIFI_REASON_AUTH_EXPIRE*/ 2);

  f.svc.schedule_reconnect();
  f.svc.tick(5000);

  CHECK(f.hal.connect_calls == 2);
  CHECK(f.hal.last_ssid == "airgradient");
  CHECK(f.svc.has_been_online());
  CHECK(f.svc.next_deadline_ms() == 0);
}

TEST_CASE("factory credential source does not leak across lifecycle boundaries",
          "[go_wifi][reconnect][fallback][lifecycle]") {
  Fixture f;
  f.svc.try_default_fallback_credentials();
  f.hal.got_ip_cb(0x0100A8C0);

  SECTION("fresh saved-network attempt") { f.svc.connect_with_saved_credentials(); }
  SECTION("provisioning") { f.svc.start_provisioning(); }
  SECTION("shutdown") { f.svc.shutdown(); }
  SECTION("credential reset") { f.svc.clear_credentials(); }

  const int connects_before = f.hal.connect_calls;
  f.svc.schedule_reconnect();
  f.svc.tick(5000);
  CHECK(f.hal.connect_calls == connects_before);
}

TEST_CASE("next_deadline_ms returns the nearer of connect window and reconnect timer",
          "[go_wifi][reconnect]") {
  Fixture f;
  f.seed_network();
  f.rtos.set_now(0);

  // Only the connect window armed.
  f.svc.connect_with_saved_credentials();
  CHECK(f.svc.next_deadline_ms() == 30000);

  // Arm a nearer reconnect timer; it should win.
  f.svc.schedule_reconnect();
  CHECK(f.svc.next_deadline_ms() == 5000);
}

TEST_CASE("shutdown clears a pending reconnect timer", "[go_wifi][reconnect][shutdown]") {
  Fixture f;
  f.seed_network();
  f.svc.schedule_reconnect();
  REQUIRE(WifiServiceTestAccess::reconnect_at(f.svc) != 0);

  f.svc.shutdown();

  CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 0);
}

// ---------------------------------------------------------------------------
// shutdown / clear_credentials
// ---------------------------------------------------------------------------

TEST_CASE("shutdown zeros the deadline and resets online state", "[go_wifi][shutdown]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01010101);
  REQUIRE(f.svc.is_online());
  REQUIRE(f.svc.has_been_online());

  f.svc.shutdown();

  CHECK(WifiServiceTestAccess::deadline(f.svc) == 0);
  CHECK_FALSE(f.svc.is_online());
  CHECK_FALSE(f.svc.has_been_online());
  CHECK(f.hal.last_mode_set == WifiMode::Off);
}

TEST_CASE("connect after shutdown restores WifiService callbacks", "[go_wifi][shutdown][saved]") {
  Fixture f;
  f.seed_network();

  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01010101);
  REQUIRE(f.svc.is_online());

  f.svc.shutdown();
  REQUIRE_FALSE(f.svc.is_online());
  f.rtos.captured.clear();

  f.svc.connect_with_saved_credentials();
  REQUIRE(f.hal.got_ip_cb);
  f.hal.got_ip_cb(0x0200A8C0);

  CHECK(f.svc.is_online());
  CHECK(f.svc.has_been_online());
  CHECK(f.svc.ip() == 0x0200A8C0);

  const Event *evt = f.rtos.first_event(EventType::WifiConnected);
  REQUIRE(evt != nullptr);
  CHECK(evt->wifi_ip == 0x0200A8C0);
}

TEST_CASE("clear_credentials erases saved networks and resets has_been_online",
          "[go_wifi][clear_credentials]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01010101);
  REQUIRE(f.svc.has_been_online());

  f.svc.clear_credentials();

  CHECK_FALSE(f.svc.has_saved_networks());
  CHECK_FALSE(f.svc.has_been_online());
}

// ---------------------------------------------------------------------------
// Provisioning event mapping + transport-switch latch
// ---------------------------------------------------------------------------

TEST_CASE("WifiService releases provisioning manager on stop and recreates it on demand",
          "[go_wifi][provisioning][lifecycle]") {
  WifiService::Config config{};
  config.ap_ssid = "airgradient-ABCDEF123456";
  Fixture f(config);
  f.seed_network();

  CHECK(WifiServiceTestAccess::provisioning_manager(f.svc) == nullptr);

  f.svc.connect_with_saved_credentials();
  CHECK(WifiServiceTestAccess::provisioning_manager(f.svc) == nullptr);

  f.svc.try_default_fallback_credentials();
  CHECK(WifiServiceTestAccess::provisioning_manager(f.svc) == nullptr);

  f.svc.start_provisioning(ProvisioningTransport::WifiOnly);
  REQUIRE(f.svc.is_provisioning());
  REQUIRE(WifiServiceTestAccess::provisioning_manager(f.svc) != nullptr);

  f.svc.stop_provisioning();
  CHECK_FALSE(f.svc.is_provisioning());
  CHECK(WifiServiceTestAccess::provisioning_manager(f.svc) == nullptr);

  const int stop_calls = f.http.stop_calls;
  f.svc.stop_provisioning();
  CHECK(f.http.stop_calls == stop_calls);

  f.svc.start_provisioning(ProvisioningTransport::WifiOnly);
  REQUIRE(f.svc.is_provisioning());
  REQUIRE(WifiServiceTestAccess::provisioning_manager(f.svc) != nullptr);
  CHECK(f.http.active_routes > 0);
  f.svc.stop_provisioning();
  CHECK(WifiServiceTestAccess::provisioning_manager(f.svc) == nullptr);
}

TEST_CASE("on_provisioning_event Connected maps disable_cloud and static_ip into payload",
          "[go_wifi][provisioning]") {
  Fixture f;
  WifiServiceTestAccess::set_provisioning_active(f.svc, true);
  WifiServiceTestAccess::set_transport(f.svc, ProvisioningTransport::WifiOnly);

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Connected;
  info.ip = 0xC0A80164; // 100.168.192.192 (any LE value)
  info.data.disable_cloud = true;
  info.data.static_ip.ip = 0x0100A8C0;
  info.data.static_ip.netmask = 0x00FFFFFF;

  WifiServiceTestAccess::on_provisioning_event(f.svc, info);

  const Event *evt = f.rtos.first_event(EventType::ProvisioningStateChanged);
  REQUIRE(evt != nullptr);
  CHECK(evt->prov.event == static_cast<uint8_t>(ProvisioningEvent::Connected));
  CHECK(evt->prov.transport == static_cast<uint8_t>(ProvisioningTransport::WifiOnly));
  CHECK(evt->prov.ip == 0xC0A80164);
  CHECK(evt->prov.disable_cloud == true);
  CHECK(evt->prov.static_ip.ip == 0x0100A8C0);
  CHECK(evt->prov.static_ip.netmask == 0x00FFFFFF);
}

TEST_CASE("provisioning success retains portal use across switches and resets for a new session",
          "[go_wifi][provisioning][switch]") {
  MockBleServer ble;
  WifiService::Config config{};
  config.ap_ssid = "airgradient-ABCDEF123456";
  Fixture f(config, &ble);
  bool portal_used = false;

  f.svc.start_provisioning(ProvisioningTransport::BleOnly);
  REQUIRE(f.svc.is_provisioning());
  SECTION("BLE only") {}
  SECTION("switch to portal") {
    f.svc.switch_provisioning_transport();
    portal_used = true;
  }
  SECTION("switch to portal then back to BLE") {
    f.svc.switch_provisioning_transport();
    f.svc.switch_provisioning_transport();
    portal_used = true;
  }
  SECTION("new BLE session after portal") {
    f.svc.switch_provisioning_transport();
    f.svc.stop_provisioning();
    f.svc.start_provisioning(ProvisioningTransport::BleOnly);
  }
  REQUIRE(f.svc.is_provisioning());
  auto *manager = WifiServiceTestAccess::provisioning_manager(f.svc);
  REQUIRE(manager != nullptr);
  ProvisioningData data{};
  std::strcpy(data.ssid, "test-network");
  std::strcpy(data.password, "secret12");
  REQUIRE(manager->submit_credentials(data));
  f.rtos.captured.clear();
  REQUIRE(f.hal.got_ip_cb);
  f.hal.got_ip_cb(0x0100A8C0);

  const Event *event = f.rtos.first_event(EventType::ProvisioningStateChanged);
  REQUIRE(event != nullptr);
  REQUIRE(event->prov.event == static_cast<uint8_t>(ProvisioningEvent::Connected));
  CHECK(event->prov.portal_used == portal_used);
  CHECK(f.svc.has_saved_networks());
  f.svc.stop_provisioning();
}

TEST_CASE("on_provisioning_event swallows Stopped during transport switch",
          "[go_wifi][provisioning][switch]") {
  Fixture f;
  WifiServiceTestAccess::set_provisioning_active(f.svc, true);
  WifiServiceTestAccess::set_switching_transport(f.svc, true);

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Stopped;
  info.stop_reason = ProvisioningStopReason::ProductRequested;

  WifiServiceTestAccess::on_provisioning_event(f.svc, info);

  CHECK_FALSE(f.rtos.has_event(EventType::ProvisioningStateChanged));
}

TEST_CASE("on_provisioning_event forwards Started during transport switch",
          "[go_wifi][provisioning][switch]") {
  // Started on the new transport must reach the orchestrator so it can
  // update the UI even though the latch is held.
  Fixture f;
  WifiServiceTestAccess::set_provisioning_active(f.svc, true);
  WifiServiceTestAccess::set_switching_transport(f.svc, true);

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Started;
  WifiServiceTestAccess::on_provisioning_event(f.svc, info);

  CHECK(f.rtos.has_event(EventType::ProvisioningStateChanged));
}

TEST_CASE("on_provisioning_event Stopped outside switch forwards normally",
          "[go_wifi][provisioning]") {
  Fixture f;
  WifiServiceTestAccess::set_provisioning_active(f.svc, true);

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Stopped;
  info.stop_reason = ProvisioningStopReason::ProductRequested;
  WifiServiceTestAccess::on_provisioning_event(f.svc, info);

  const Event *evt = f.rtos.first_event(EventType::ProvisioningStateChanged);
  REQUIRE(evt != nullptr);
  CHECK(evt->prov.event == static_cast<uint8_t>(ProvisioningEvent::Stopped));
}

TEST_CASE("failed provisioning Connected event retries from tick until delivered once",
          "[go_wifi][provisioning][queue_retry]") {
  Fixture f;
  WifiServiceTestAccess::set_provisioning_active(f.svc, true);
  WifiServiceTestAccess::set_transport(f.svc, ProvisioningTransport::WifiOnly);
  f.rtos.accept_queue_sends = false;

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Connected;
  info.ip = 0xC0A80164;
  info.stop_reason = ProvisioningStopReason::TimedOut;
  info.data.disable_cloud = true;
  info.data.static_ip.ip = 0x0100A8C0;
  info.data.static_ip.netmask = 0x00FFFFFF;
  info.data.static_ip.gateway = 0x0100A8C0;
  info.data.static_ip.dns_primary = 0x08080808;
  info.data.static_ip.dns_secondary = 0x04040808;
  WifiServiceTestAccess::on_provisioning_event(f.svc, info);

  CHECK(f.rtos.queue_send_calls == 1);
  CHECK(f.rtos.captured.empty());
  CHECK(WifiServiceTestAccess::provisioning_connected_event_pending(f.svc));
  CHECK(f.svc.next_deadline_ms() == 0);

  f.svc.tick(1);
  f.svc.tick(2);
  CHECK(f.rtos.queue_send_calls == 3);
  CHECK(f.rtos.captured.empty());
  CHECK(WifiServiceTestAccess::provisioning_connected_event_pending(f.svc));

  f.rtos.accept_queue_sends = true;
  f.svc.tick(3);

  REQUIRE(f.rtos.captured.size() == 1);
  const Event &evt = f.rtos.captured.front();
  CHECK(evt.type == EventType::ProvisioningStateChanged);
  CHECK(evt.prov.event == static_cast<uint8_t>(ProvisioningEvent::Connected));
  CHECK(evt.prov.transport == static_cast<uint8_t>(ProvisioningTransport::WifiOnly));
  CHECK(evt.prov.stop_reason == static_cast<uint8_t>(ProvisioningStopReason::TimedOut));
  CHECK(evt.prov.ip == info.ip);
  CHECK(evt.prov.disable_cloud == info.data.disable_cloud);
  CHECK(evt.prov.static_ip.ip == info.data.static_ip.ip);
  CHECK(evt.prov.static_ip.netmask == info.data.static_ip.netmask);
  CHECK(evt.prov.static_ip.gateway == info.data.static_ip.gateway);
  CHECK(evt.prov.static_ip.dns_primary == info.data.static_ip.dns_primary);
  CHECK(evt.prov.static_ip.dns_secondary == info.data.static_ip.dns_secondary);
  CHECK(f.rtos.last_queue_send_timeout_ms == 0);
  CHECK_FALSE(WifiServiceTestAccess::provisioning_connected_event_pending(f.svc));

  const uint32_t sends_after_delivery = f.rtos.queue_send_calls;
  f.svc.tick(4);
  CHECK(f.rtos.queue_send_calls == sends_after_delivery);
  CHECK(f.rtos.captured.size() == 1);
}

TEST_CASE("failed non-Connected provisioning event is not retried",
          "[go_wifi][provisioning][queue_retry]") {
  Fixture f;
  f.rtos.accept_queue_sends = false;

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Started;
  WifiServiceTestAccess::on_provisioning_event(f.svc, info);

  CHECK(f.rtos.queue_send_calls == 1);
  CHECK_FALSE(WifiServiceTestAccess::provisioning_connected_event_pending(f.svc));

  f.rtos.accept_queue_sends = true;
  f.svc.tick(1);
  CHECK(f.rtos.queue_send_calls == 1);
  CHECK(f.rtos.captured.empty());
}

TEST_CASE("fresh provisioning start clears a retained Connected event",
          "[go_wifi][provisioning][queue_retry][lifecycle]") {
  Fixture f;
  f.rtos.accept_queue_sends = false;

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Connected;
  WifiServiceTestAccess::on_provisioning_event(f.svc, info);
  REQUIRE(WifiServiceTestAccess::provisioning_connected_event_pending(f.svc));

  f.svc.start_provisioning(ProvisioningTransport::BleOnly);
  CHECK_FALSE(WifiServiceTestAccess::provisioning_connected_event_pending(f.svc));

  f.rtos.accept_queue_sends = true;
  f.svc.tick(1);
  CHECK(f.rtos.captured.empty());
}

TEST_CASE("shutdown clears a retained provisioning Connected event",
          "[go_wifi][provisioning][queue_retry][shutdown]") {
  Fixture f;
  f.rtos.accept_queue_sends = false;

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Connected;
  WifiServiceTestAccess::on_provisioning_event(f.svc, info);
  REQUIRE(WifiServiceTestAccess::provisioning_connected_event_pending(f.svc));

  f.svc.shutdown();
  CHECK_FALSE(WifiServiceTestAccess::provisioning_connected_event_pending(f.svc));

  f.rtos.accept_queue_sends = true;
  f.svc.tick(1);
  CHECK(f.rtos.captured.empty());
}

TEST_CASE("start_provisioning calls _wifi.disconnect and zeros the deadline",
          "[go_wifi][provisioning]") {
  Fixture f;
  // Arm a deadline via a saved-creds connect.
  f.seed_network();
  f.rtos.set_now(1000);
  f.svc.connect_with_saved_credentials();
  REQUIRE(WifiServiceTestAccess::deadline(f.svc) != 0);
  const int hal_disconnects_before = f.hal.disconnect_calls;

  f.svc.start_provisioning(ProvisioningTransport::BleOnly);

  CHECK(f.hal.disconnect_calls > hal_disconnects_before);
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 0);
}

// ---------------------------------------------------------------------------
// Local HTTP and mDNS endpoint
// ---------------------------------------------------------------------------

TEST_CASE("local endpoint starts routes before listener and advertises exact identity",
          "[go_wifi][local_endpoint]") {
  WifiService::Config config{};
  config.serial_number = "ABCDEF123456";
  config.firmware_version = "4.2.0";
  config.model = "P-1PSG";
  config.hostname = "airgradient-ABCDEF123456";
  config.http_port = 8080;
  Fixture f(config);
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  REQUIRE(f.hal.got_ip_cb);
  f.hal.got_ip_cb(0x0100A8C0);

  REQUIRE(f.svc.ensure_local_http());
  CHECK(f.http.register_calls == LOCAL_API_ROUTE_COUNT);
  CHECK(f.http.start_calls == 1);
  CHECK(f.http.last_port == 8080);
  CHECK(WifiServiceTestAccess::local_http_active(f.svc));
  CHECK(f.svc.ensure_local_http());
  CHECK(f.http.register_calls == LOCAL_API_ROUTE_COUNT);
  CHECK(f.http.start_calls == 1);

  REQUIRE(f.svc.ensure_local_mdns());
  CHECK(f.hal.last_mdns_hostname == "airgradient-ABCDEF123456");
  REQUIRE(f.hal.last_mdns_services.size() == 1);
  const auto &service = f.hal.last_mdns_services[0];
  CHECK(service.service_type == "_airgradient._tcp");
  CHECK(service.port == 8080);
  REQUIRE(service.txt.size() == 5);
  CHECK(service.txt[0] == std::make_pair(std::string("vendor"), std::string("AirGradient")));
  CHECK(service.txt[1] == std::make_pair(std::string("model"), std::string("P-1PSG")));
  CHECK(service.txt[2] == std::make_pair(std::string("serialno"), std::string("ABCDEF123456")));
  CHECK(service.txt[3] == std::make_pair(std::string("fw_ver"), std::string("4.2.0")));
  CHECK(service.txt[4] == std::make_pair(std::string("api"), std::string("1")));
  const int mdns_starts = f.hal.start_mdns_calls;
  CHECK(f.svc.ensure_local_mdns());
  CHECK(f.hal.start_mdns_calls == mdns_starts);
}

TEST_CASE("partial local route failure rolls back and suppresses listener",
          "[go_wifi][local_endpoint][rollback]") {
  Fixture f;
  f.http.register_fail_on = 3;

  CHECK_FALSE(f.svc.ensure_local_http());
  CHECK(f.http.register_calls == 3);
  CHECK(f.http.unregister_calls == 2);
  CHECK(f.http.start_calls == 0);
  CHECK_FALSE(WifiServiceTestAccess::local_http_active(f.svc));
}

TEST_CASE("listener start failure rolls back local routes", "[go_wifi][local_endpoint][rollback]") {
  Fixture f;
  f.http.start_result = false;

  CHECK_FALSE(f.svc.ensure_local_http());
  CHECK_FALSE(WifiServiceTestAccess::local_http_active(f.svc));
  CHECK(f.http.register_calls == LOCAL_API_ROUTE_COUNT);
  CHECK(f.http.unregister_calls == LOCAL_API_ROUTE_COUNT);
  CHECK(f.hal.start_mdns_calls == 0);
}

TEST_CASE("mDNS failure retains active HTTP and can be retried independently",
          "[go_wifi][local_endpoint][mdns][retry]") {
  WifiService::Config config{};
  config.serial_number = "ABCDEF123456";
  config.firmware_version = "4.2.0";
  config.model = "P-1PSG";
  config.hostname = "airgradient-ABCDEF123456";
  Fixture f(config);
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x0100A8C0);
  REQUIRE(f.svc.ensure_local_http());
  f.hal.start_mdns_status = WifiStatus::Failed;

  CHECK_FALSE(f.svc.ensure_local_mdns());
  CHECK(WifiServiceTestAccess::local_http_active(f.svc));
  const int starts_after_failure = f.hal.start_mdns_calls;

  f.hal.start_mdns_status = WifiStatus::Ok;
  CHECK(f.svc.ensure_local_mdns());
  CHECK(f.hal.start_mdns_calls == starts_after_failure + 1);
  CHECK(WifiServiceTestAccess::local_http_active(f.svc));
}

TEST_CASE("local endpoint teardown orders mDNS, listener, then routes",
          "[go_wifi][local_endpoint][teardown]") {
  WifiService::Config config{};
  config.serial_number = "ABCDEF123456";
  config.firmware_version = "4.2.0";
  config.model = "P-1PSG";
  config.hostname = "airgradient-ABCDEF123456";
  Fixture f(config);
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x0100A8C0);
  REQUIRE(f.svc.ensure_local_http());
  REQUIRE(f.svc.ensure_local_mdns());
  std::vector<std::string> calls;
  f.hal.call_log = &calls;
  f.http.call_log = &calls;

  f.svc.shutdown();

  REQUIRE(calls.size() >= 4);
  CHECK(calls[0] == "mdns_stop");
  CHECK(calls[1] == "http_stop");
  CHECK(calls[2] == "route_end");
  CHECK(calls.back() == "wifi_off");
  CHECK_FALSE(WifiServiceTestAccess::local_http_active(f.svc));
}

TEST_CASE("provisioning success handoff retains listener for local routes",
          "[go_wifi][provisioning][local_endpoint][handoff]") {
  WifiService::Config config{};
  config.ap_ssid = "airgradient-ABCDEF123456";
  config.hostname = "airgradient-ABCDEF123456";
  config.http_port = 80;
  Fixture f(config);

  f.svc.start_provisioning(ProvisioningTransport::WifiOnly);
  REQUIRE(WifiServiceTestAccess::provisioning_active(f.svc));
  REQUIRE(f.http.start_calls == 1);
  REQUIRE(f.http.active_routes > 0);
  CHECK(f.http.last_port == 80);
  CHECK(f.hal.last_mdns_hostname == "airgradient-ABCDEF123456");
  const int stop_calls_before_handoff = f.http.stop_calls;

  f.svc.stop_provisioning(/*stop_http_server=*/false);
  CHECK(WifiServiceTestAccess::provisioning_manager(f.svc) == nullptr);
  CHECK(f.http.stop_calls == stop_calls_before_handoff);
  CHECK(f.http.unregister_all_calls == 1);
  CHECK(f.http.active_routes == 0);
  CHECK(f.svc.ensure_local_http());
  CHECK(f.http.start_calls == 2);
  CHECK(f.http.active_routes == LOCAL_API_ROUTE_COUNT);
  CHECK(WifiServiceTestAccess::local_http_active(f.svc));
}

TEST_CASE("local endpoint survives STA reconnect without route or listener churn",
          "[go_wifi][local_endpoint][reconnect]") {
  WifiService::Config config{};
  config.serial_number = "ABCDEF123456";
  config.firmware_version = "4.2.0";
  config.model = "P-1PSG";
  config.hostname = "airgradient-ABCDEF123456";
  Fixture f(config);
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  REQUIRE(f.hal.sta_connected_cb);
  REQUIRE(f.hal.got_ip_cb);
  f.hal.sta_connected_cb();
  f.hal.got_ip_cb(0x0100A8C0);
  REQUIRE(f.svc.ensure_local_http());
  REQUIRE(f.svc.ensure_local_mdns());
  REQUIRE(f.http.active_routes == LOCAL_API_ROUTE_COUNT);
  REQUIRE(f.hal.start_mdns_calls == 1);

  REQUIRE(f.hal.sta_disconnected_cb);
  f.hal.sta_disconnected_cb(200);
  CHECK(f.hal.stop_mdns_calls == 1);
  CHECK(f.http.stop_calls == 0);
  CHECK(f.http.unregister_calls == 0);
  CHECK(f.http.active_routes == LOCAL_API_ROUTE_COUNT);

  f.hal.sta_connected_cb();
  f.hal.got_ip_cb(0x0200A8C0);
  CHECK(f.hal.start_mdns_calls == 2);
  CHECK(f.svc.ensure_local_http());
  CHECK(f.svc.ensure_local_mdns());
  CHECK(f.http.start_calls == 1);
  CHECK(f.http.register_calls == LOCAL_API_ROUTE_COUNT);
  CHECK(f.http.active_routes == LOCAL_API_ROUTE_COUNT);
}

TEST_CASE("shutdown stops a listener retained by Wi-Fi to BLE provisioning switch",
          "[go_wifi][provisioning][switch][teardown]") {
  WifiService::Config config{};
  config.ap_ssid = "airgradient-ABCDEF123456";
  config.hostname = "airgradient-ABCDEF123456";
  Fixture f(config);

  f.svc.start_provisioning(ProvisioningTransport::WifiOnly);
  REQUIRE(WifiServiceTestAccess::provisioning_active(f.svc));
  REQUIRE(f.http.start_calls == 1);
  const int stop_calls_before_handoff = f.http.stop_calls;

  f.svc.stop_provisioning(/*stop_http_server=*/false);
  CHECK(f.http.stop_calls == stop_calls_before_handoff);
  WifiServiceTestAccess::set_provisioning_active(f.svc, true);
  WifiServiceTestAccess::set_transport(f.svc, ProvisioningTransport::BleOnly);

  f.svc.shutdown();
  CHECK(f.http.stop_calls == stop_calls_before_handoff + 1);
}

// ---------------------------------------------------------------------------
// Bug fixes from on-device CP2.4 trace
// ---------------------------------------------------------------------------

TEST_CASE("on_provisioning_event Connected latches online and has_been_online",
          "[go_wifi][provisioning][bugfix]") {
  // Provisioning owns the WifiManager callback slot during a session, so
  // on_got_ip never fires on WifiService. The Connected event must mirror
  // those state updates itself, otherwise has_been_online() stays false
  // and the orchestrator falls back to Portable on the subsequent Stopped.
  Fixture f;
  WifiServiceTestAccess::set_provisioning_active(f.svc, true);
  REQUIRE_FALSE(f.svc.is_online());
  REQUIRE_FALSE(f.svc.has_been_online());

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Connected;
  info.ip = 0x0100A8C0;
  WifiServiceTestAccess::on_provisioning_event(f.svc, info);

  CHECK(f.svc.is_online());
  CHECK(f.svc.has_been_online());
  CHECK(f.svc.ip() == 0x0100A8C0);
}

TEST_CASE("on_provisioning_event Started during a transport switch reports the destination",
          "[go_wifi][provisioning][bugfix]") {
  // Regression for the on-device trace: while switching BLE -> Wi-Fi, the
  // Started event fired by the inner _prov->start() must reflect the
  // destination transport. Previously _transport was updated only after
  // start() returned, so Started carried the stale source transport.
  Fixture f;
  WifiServiceTestAccess::set_provisioning_active(f.svc, true);
  WifiServiceTestAccess::set_transport(f.svc, ProvisioningTransport::WifiOnly);
  WifiServiceTestAccess::set_switching_transport(f.svc, true);

  ProvisioningEventInfo info{};
  info.event = ProvisioningEvent::Started;
  WifiServiceTestAccess::on_provisioning_event(f.svc, info);

  const Event *evt = f.rtos.first_event(EventType::ProvisioningStateChanged);
  REQUIRE(evt != nullptr);
  CHECK(evt->prov.event == static_cast<uint8_t>(ProvisioningEvent::Started));
  CHECK(evt->prov.transport == static_cast<uint8_t>(ProvisioningTransport::WifiOnly));
}

TEST_CASE("WifiService handoff stops endpoints and retains driver and online history",
          "[WifiService][handoff]") {
  WifiService::Config config{};
  config.serial_number = "TEST00";
  config.firmware_version = "test";
  config.model = "P-1PSG";
  config.hostname = "airgradient-TEST00";
  Fixture f(config);
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01020304);
  REQUIRE(f.svc.has_been_online());
  REQUIRE(f.svc.ensure_local_http());
  REQUIRE(f.svc.ensure_local_mdns());
  f.svc.schedule_reconnect();
  const auto worker = WifiServiceTestAccess::install_worker(f.svc);
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::StopWifi));
  CHECK(f.rtos.notified_tasks.back() == worker);
  CHECK(f.svc.is_suspended());
  CHECK(f.svc.suspension_pending());
  CHECK_FALSE(f.svc.resume_station());
  CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 0);
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 0);
  f.hal.got_ip_cb(0x05060708);
  CHECK_FALSE(f.svc.is_online());
  WifiServiceTestAccess::finish_suspend(f.svc);
  REQUIRE(f.rtos.captured.back().type == EventType::WifiSuspendComplete);
  CHECK(f.rtos.captured.back().wifi_suspend_ok);
  CHECK(f.rtos.last_queue_send_timeout_ms == UINT32_MAX);
  CHECK(f.svc.suspension_pending());
  f.svc.complete_suspend(f.rtos.captured.back().wifi_suspend_ok);
  CHECK_FALSE(f.svc.suspension_pending());
  CHECK(WifiServiceTestAccess::worker(f.svc) == worker);
  CHECK_FALSE(WifiServiceTestAccess::local_http_active(f.svc));
  CHECK(f.http.active_routes == 0);
  CHECK(f.hal.get_mode() == WifiMode::Off);
  CHECK(f.hal.deinit_calls == 0);
  CHECK(f.svc.has_saved_networks());
  CHECK(f.svc.has_been_online());
  REQUIRE(f.svc.resume_station());
  CHECK_FALSE(f.svc.is_suspended());
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 30000); // Every resumed attempt is bounded.
  CHECK(f.hal.init_calls == 1);
  CHECK(f.hal.get_mode() == WifiMode::Sta);
}

TEST_CASE("WifiService tracking upgrades suspension and reinitializes on return",
          "[WifiService][handoff]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  const auto worker = WifiServiceTestAccess::install_worker(f.svc);
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::Services));
  const auto suspend_notification = f.rtos.notifications.back();
  REQUIRE(f.svc.request_suspend(
      WifiService::SuspendMode::ReleaseDriver)); // Leave the pending request untouched.
  CHECK(f.rtos.notifications.size() == 1);
  WifiServiceTestAccess::finish_suspend(f.svc, WifiService::SuspendMode::Services);
  REQUIRE(f.rtos.captured.back().wifi_suspend_ok);
  f.svc.complete_suspend(f.rtos.captured.back().wifi_suspend_ok);
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::ReleaseDriver));
  CHECK(f.rtos.notifications.back() != suspend_notification);
  CHECK(f.rtos.notified_tasks.back() == worker);
  WifiServiceTestAccess::finish_suspend(f.svc, WifiService::SuspendMode::ReleaseDriver);
  REQUIRE(f.rtos.captured.back().wifi_suspend_ok);
  CHECK(f.svc.suspension_pending());
  CHECK_FALSE(f.svc.driver_released()); // Publish the final state only when the event is handled.
  SECTION("completion after shutdown") {
    f.svc.shutdown();
    CHECK(f.svc.suspension_pending());
    CHECK(WifiServiceTestAccess::worker(f.svc) == worker);
  }
  SECTION("ordinary completion") {}
  f.svc.complete_suspend(f.rtos.captured.back().wifi_suspend_ok);
  CHECK(f.svc.driver_released());
  CHECK(f.hal.deinit_calls == 1);
  CHECK(f.svc.has_saved_networks());
  f.hal.init_status = WifiStatus::Failed;
  CHECK_FALSE(f.svc.resume_station());
  CHECK(f.svc.is_suspended());
  CHECK(f.svc.driver_released());
  f.hal.init_status = WifiStatus::Ok;
  REQUIRE(f.svc.resume_station());
  CHECK_FALSE(f.svc.driver_released());
  // Never previously online: preserve the initial-failure provisioning policy.
  CHECK(WifiServiceTestAccess::deadline(f.svc) != 0);
}

TEST_CASE("WifiService service suspension retains STA and resumes without reconnecting",
          "[WifiService][handoff]") {
  WifiService::Config config{};
  config.serial_number = "TEST00";
  config.firmware_version = "test";
  config.model = "P-1PSG";
  config.hostname = "airgradient-TEST00";
  Fixture f(config);
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01020304);
  f.svc.tick(0);
  REQUIRE(f.svc.ensure_local_http());
  REQUIRE(f.svc.ensure_local_mdns());
  WifiServiceTestAccess::install_worker(f.svc);
  const auto connects = f.hal.connect_calls;
  const auto disconnects = f.hal.disconnect_calls;
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::Services));
  CHECK(f.svc.is_online());
  CHECK(f.svc.ip() == 0x01020304);
  CHECK(f.svc.rssi() == -55);
  CHECK_FALSE(f.svc.resume_station()); // Cleanup still owns the endpoints.
  WifiServiceTestAccess::finish_suspend(f.svc, WifiService::SuspendMode::Services);
  REQUIRE(f.rtos.captured.back().wifi_suspend_ok);
  f.svc.complete_suspend(true);
  CHECK(f.svc.station_retained());
  CHECK(f.hal.get_mode() == WifiMode::Sta);
  CHECK(f.hal.deinit_calls == 0);
  CHECK_FALSE(WifiServiceTestAccess::local_http_active(f.svc));
  CHECK(f.http.active_routes == 0);
  CHECK(f.hal.stop_mdns_calls > 0);
  REQUIRE(f.svc.resume_station());
  CHECK_FALSE(f.svc.station_retained());
  CHECK(f.svc.is_online());
  CHECK(f.hal.connect_calls == connects);
  CHECK(f.hal.disconnect_calls == disconnects);
  CHECK(f.hal.init_calls == 0);
  CHECK(f.svc.next_deadline_ms() == 0);
}

TEST_CASE("WifiService retained STA processes connection events and bounded retries",
          "[WifiService][handoff][fallback]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01020304);
  f.svc.tick(0);
  WifiServiceTestAccess::install_worker(f.svc);
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::Services));
  // A disconnect during endpoint cleanup must not be discarded.
  f.rtos.set_now(1000);
  f.hal.sta_disconnected_cb(200);
  REQUIRE_FALSE(f.svc.is_online());
  REQUIRE(f.rtos.has_event(EventType::WifiDisconnected));
  f.svc.schedule_reconnect();
  REQUIRE(WifiServiceTestAccess::deadline(f.svc) == 31000);
  WifiServiceTestAccess::finish_suspend(f.svc, WifiService::SuspendMode::Services);
  f.svc.complete_suspend(true);
  f.rtos.set_now(6000);
  f.svc.tick(6000);
  CHECK(f.svc.station_retained());
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 31000);
  SECTION("recovery keeps endpoints suspended") {
    f.hal.got_ip_cb(0x05060708);
    f.svc.tick(6000);
    CHECK(f.svc.is_online());
    CHECK(f.svc.ip() == 0x05060708);
    CHECK(f.svc.next_deadline_ms() == 0);
    CHECK(f.svc.station_retained());
    CHECK_FALSE(WifiServiceTestAccess::local_http_active(f.svc));
  }
  SECTION("failed retries expire at the original deadline") {
    f.svc.schedule_reconnect();
    f.svc.tick(31000);
    CHECK(f.rtos.has_event(EventType::WifiConnectionTimeout));
    CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 0);
  }
}

TEST_CASE("WifiService service cleanup failure retains STA for retry or shutdown",
          "[WifiService][handoff]") {
  WifiService::Config config{};
  config.serial_number = "TEST00";
  config.firmware_version = "test";
  config.model = "P-1PSG";
  config.hostname = "airgradient-TEST00";
  Fixture f(config);
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01020304);
  REQUIRE(f.svc.ensure_local_http());
  REQUIRE(f.svc.ensure_local_mdns());
  WifiServiceTestAccess::install_worker(f.svc);
  f.hal.stop_mdns_status = WifiStatus::Failed;
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::Services));
  WifiServiceTestAccess::finish_suspend(f.svc, WifiService::SuspendMode::Services);
  REQUIRE_FALSE(f.rtos.captured.back().wifi_suspend_ok);
  f.svc.complete_suspend(false);
  CHECK(f.svc.station_retained());
  CHECK(f.svc.is_online());
  f.hal.stop_mdns_status = WifiStatus::Ok;
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::Services));
  WifiServiceTestAccess::finish_suspend(f.svc, WifiService::SuspendMode::Services);
  REQUIRE(f.rtos.captured.back().wifi_suspend_ok);
  SECTION("completion retains STA") {
    f.svc.complete_suspend(true);
    CHECK(f.svc.station_retained());
    CHECK(f.svc.is_online());
  }
  SECTION("shutdown before completion acknowledgement stops STA") {
    f.svc.shutdown();
    f.svc.complete_suspend(true);
    CHECK_FALSE(f.svc.station_retained());
    CHECK_FALSE(f.svc.is_online());
    CHECK(f.hal.get_mode() == WifiMode::Off);
  }
}

TEST_CASE("WifiService cleanup failure cannot release ownership before retry succeeds",
          "[WifiService][handoff]") {
  WifiService::Config config{};
  config.serial_number = "TEST00";
  config.firmware_version = "test";
  config.model = "P-1PSG";
  config.hostname = "airgradient-TEST00";
  Fixture f(config);
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x01020304);
  REQUIRE(f.svc.ensure_local_http());
  REQUIRE(f.svc.ensure_local_mdns());
  f.hal.stop_mdns_status = WifiStatus::Failed;
  const auto worker = WifiServiceTestAccess::install_worker(f.svc);
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::ReleaseDriver));
  WifiServiceTestAccess::finish_suspend(f.svc, WifiService::SuspendMode::ReleaseDriver);
  REQUIRE(f.rtos.captured.back().type == EventType::WifiSuspendComplete);
  CHECK_FALSE(f.rtos.captured.back().wifi_suspend_ok);
  f.svc.complete_suspend(f.rtos.captured.back().wifi_suspend_ok);
  CHECK_FALSE(f.svc.suspension_pending());
  CHECK(f.svc.is_suspended());
  const auto events_after_failure = f.rtos.captured.size();
  f.hal.got_ip_cb(0x05060708);
  f.svc.schedule_reconnect();
  CHECK_FALSE(f.svc.is_online());
  CHECK(f.rtos.captured.size() == events_after_failure);
  CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 0);
  CHECK_FALSE(f.svc.driver_released());
  CHECK(f.hal.deinit_calls == 0);
  f.hal.stop_mdns_status = WifiStatus::Ok;
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::ReleaseDriver));
  CHECK(f.rtos.notified_tasks.back() == worker);
  WifiServiceTestAccess::finish_suspend(f.svc, WifiService::SuspendMode::ReleaseDriver);
  CHECK(f.rtos.captured.back().wifi_suspend_ok);
  f.svc.complete_suspend(f.rtos.captured.back().wifi_suspend_ok);
  CHECK(f.svc.driver_released());
  CHECK(f.hal.deinit_calls == 1);
}

TEST_CASE("WifiService cleanup worker allocation failure leaves Wi-Fi gated",
          "[WifiService][handoff]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  // Native RTOS task creation fails; no completion is promised for a rejected request.
  CHECK_FALSE(f.svc.request_suspend(WifiService::SuspendMode::StopWifi));
  CHECK(f.svc.is_suspended());
  CHECK_FALSE(f.svc.suspension_pending());
  CHECK_FALSE(f.rtos.has_event(EventType::WifiSuspendComplete));
}

TEST_CASE("WifiService reuses cleanup worker across reconnect and shutdown",
          "[WifiService][handoff]") {
  Fixture f;
  f.seed_network();
  const auto worker = WifiServiceTestAccess::install_worker(f.svc);
  for (int i = 0; i < 3; ++i) {
    REQUIRE(f.svc.resume_station());
    REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::StopWifi));
    CHECK(f.rtos.notified_tasks.back() == worker);
    WifiServiceTestAccess::finish_suspend(f.svc);
    REQUIRE(f.rtos.captured.back().wifi_suspend_ok);
    f.svc.complete_suspend(f.rtos.captured.back().wifi_suspend_ok);
    f.svc.shutdown();
    CHECK(WifiServiceTestAccess::worker(f.svc) == worker);
  }
  CHECK(f.rtos.notifications.size() == 3);
}

TEST_CASE("Initial saved-network retries preserve the original deadline", "[go_wifi][retry]") {
  const bool wake_selected = GENERATE(false, true);
  CAPTURE(wake_selected);
  Fixture f;
  f.seed_network();
  f.rtos.set_now(1000);
  REQUIRE(f.svc.resume_station(nullptr, wake_selected ? "saved" : nullptr));
  REQUIRE(WifiServiceTestAccess::deadline(f.svc) == 31000);

  for (uint32_t now : {2000u, 8000u, 14000u, 20000u}) {
    f.rtos.set_now(now);
    f.hal.sta_disconnected_cb(/*WIFI_REASON_AUTH_FAIL*/ 202);
    REQUIRE(f.rtos.has_event(EventType::WifiDisconnected));
    CHECK_FALSE(f.svc.has_been_online());
    CHECK(f.svc.is_connecting());
    f.svc.schedule_reconnect();
    CHECK(WifiServiceTestAccess::deadline(f.svc) == 31000);
    const auto attempts = f.hal.connect_calls;
    f.svc.tick(now + 4999);
    CHECK(f.hal.connect_calls == attempts);
    f.rtos.set_now(now + 5000);
    f.svc.tick(now + 5000);
    CHECK(f.hal.connect_calls == attempts + 1);
    CHECK(WifiServiceTestAccess::deadline(f.svc) == 31000);
    f.rtos.captured.clear();
  }

  SECTION("expiry wins over a retry due at the same time") {
    f.rtos.set_now(26000);
    f.hal.sta_disconnected_cb(202);
    f.svc.schedule_reconnect();
    const auto attempts = f.hal.connect_calls;
    f.rtos.set_now(31000);
    f.svc.tick(31000);
    CHECK(f.rtos.has_event(EventType::WifiConnectionTimeout));
    CHECK_FALSE(f.svc.is_connecting());
    CHECK(f.hal.connect_calls == attempts);
    CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 0);
  }
  SECTION("successful retry clears the deadline") {
    f.rtos.set_now(26000);
    f.hal.got_ip_cb(0x0100A8C0);
    f.svc.tick(26000);
    CHECK(f.svc.is_online());
    CHECK(f.svc.has_been_online());
    CHECK_FALSE(f.svc.is_connecting());
    CHECK(f.svc.next_deadline_ms() == 0);
    f.svc.tick(31000);
    CHECK_FALSE(f.rtos.has_event(EventType::WifiConnectionTimeout));
  }
}

TEST_CASE("Runtime retries share one total connection deadline", "[go_wifi][fallback]") {
  Fixture f;
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0x0100A8C0);
  f.rtos.captured.clear();
  f.rtos.set_now(1000);
  f.hal.sta_disconnected_cb(/*WIFI_REASON_BEACON_TIMEOUT*/ 200);
  REQUIRE(f.rtos.has_event(EventType::WifiDisconnected));
  CHECK_FALSE(f.svc.is_online());
  f.svc.schedule_reconnect();
  REQUIRE(WifiServiceTestAccess::deadline(f.svc) == 31000);
  for (uint32_t now : {6000u, 11000u, 16000u, 21000u, 26000u}) {
    f.rtos.set_now(now);
    f.svc.tick(now);
    f.svc.schedule_reconnect();
    CHECK(WifiServiceTestAccess::deadline(f.svc) == 31000);
  }
  const auto attempts = f.hal.connect_calls;
  f.rtos.set_now(31000);
  f.svc.tick(31000);
  REQUIRE(f.rtos.has_event(EventType::WifiConnectionTimeout));
  CHECK(f.hal.connect_calls == attempts);
  CHECK(WifiServiceTestAccess::reconnect_at(f.svc) == 0);
  f.rtos.captured.clear();
  f.svc.tick(32000);
  CHECK_FALSE(f.rtos.has_event(EventType::WifiConnectionTimeout));
}

TEST_CASE("Connection timers keep their ordering across clock wrap", "[go_wifi][fallback]") {
  Fixture f;
  f.seed_network();
  const uint32_t start = UINT32_MAX - 9999;
  f.rtos.set_now(start);
  f.svc.schedule_reconnect();
  CHECK(f.svc.next_deadline_ms() == start + 5000);
  f.rtos.advance(5000);
  f.svc.tick(static_cast<uint32_t>(f.rtos.now_ms));
  CHECK(f.hal.connect_calls == 1);
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 20000);
  f.svc.tick(19999);
  CHECK_FALSE(f.rtos.has_event(EventType::WifiConnectionTimeout));
  f.svc.tick(20000);
  CHECK(f.rtos.has_event(EventType::WifiConnectionTimeout));
}

TEST_CASE("A wake-selected SSID connects directly with a fresh deadline", "[go_wifi][fallback]") {
  Fixture f;
  f.seed_network();
  f.wifi.add_network("other", "otherpw");
  f.rtos.set_now(45000); // Scan and boot work have already elapsed.
  REQUIRE(f.svc.resume_station(nullptr, "saved"));
  CHECK(f.hal.last_ssid == "saved");
  CHECK(f.hal.last_password == "pw");
  CHECK(f.hal.scan_calls == 0);
  CHECK(f.hal.connect_calls == 1);
  CHECK(WifiServiceTestAccess::deadline(f.svc) == 75000);
  f.svc.tick(74999);
  CHECK_FALSE(f.rtos.has_event(EventType::WifiConnectionTimeout));
  f.svc.tick(75000);
  CHECK(f.rtos.has_event(EventType::WifiConnectionTimeout));
}

namespace {
constexpr const char *PROVISIONING_UUID = "acbcfea8-e541-4c40-9bfd-17820f16c95c";
}

TEST_CASE("attached provisioning registration preserves the station and normal callbacks",
          "[go_wifi][attached]") {
  MockBleServer ble;
  Fixture f({}, &ble);
  REQUIRE(ble.init("Go"));
  SECTION("Wi-Fi off") {
    REQUIRE(f.svc.attach_ble_provisioning());
    CHECK(f.hal.init_calls == 0);
    CHECK(f.hal.connect_calls == 0);
    CHECK(f.hal.scan_calls == 0);
    CHECK(f.wifi.get_mode() == WifiMode::Off);
  }
  SECTION("normal station already connected") {
    f.seed_network();
    f.svc.connect_with_saved_credentials();
    f.hal.got_ip_cb(0xC0A80164);
    const int connects = f.hal.connect_calls;
    const int disconnects = f.hal.disconnect_calls;
    REQUIRE(f.svc.attach_ble_provisioning());
    CHECK(f.svc.is_online());
    CHECK(f.hal.connect_calls == connects);
    CHECK(f.hal.disconnect_calls == disconnects);
    f.svc.detach_ble_provisioning();
    f.rtos.captured.clear();
    f.hal.sta_disconnected_cb(200);
    CHECK(f.rtos.first_event(EventType::WifiDisconnected) != nullptr);
  }
  CHECK(ble.init_count == 1);
  CHECK(ble.deinit_count == 0);
  CHECK(ble.find_service("180A") == nullptr);
}

TEST_CASE("attached scan is admitted by policy and finishes without dropping the station",
          "[go_wifi][attached]") {
  MockBleServer ble;
  Fixture f({}, &ble);
  REQUIRE(ble.init("Go"));
  REQUIRE(f.svc.attach_ble_provisioning());
  auto *scan = ble.find_char(PROVISIONING_UUID, "467a080f-e50f-42c9-b9b2-a2ab14d82725");
  REQUIRE(scan != nullptr);
  scan->simulate_write("1");
  CHECK(f.hal.init_calls == 0); // NimBLE only queues the request.
  REQUIRE(f.rtos.first_event(EventType::BleProvisioningRequest) != nullptr);
  CHECK(f.svc.has_pending_ble_provisioning_request());
  SECTION("rejected while disabled or busy") {
    CHECK_FALSE(f.svc.handle_ble_provisioning_request(false));
    CHECK(f.hal.scan_calls == 0);
    CHECK(f.hal.init_calls == 0);
    CHECK_FALSE(f.svc.is_provisioning());
  }
  SECTION("scan completes") {
    CHECK(f.svc.handle_ble_provisioning_request(true));
    REQUIRE(f.hal.scan_calls == 1);
    REQUIRE(f.svc.is_provisioning());
    REQUIRE(f.hal.scan_cb);
    f.hal.scan_cb(nullptr, 0);
    REQUIRE(f.rtos.first_event(EventType::BleProvisioningScanComplete) != nullptr);
    f.svc.finish_ble_provisioning();
    CHECK_FALSE(f.svc.is_provisioning());
    CHECK(f.wifi.get_mode() == WifiMode::Sta);
    CHECK(f.hal.disconnect_calls == 0);
  }
  SECTION("driver rejects scan") {
    f.hal.scan_status = WifiStatus::Failed;
    CHECK(f.svc.handle_ble_provisioning_request(true));
    CHECK_FALSE(f.svc.is_provisioning());
  }
  CHECK(f.svc.ble_provisioning_attached());
  CHECK_FALSE(f.svc.has_pending_ble_provisioning_request());
  CHECK_FALSE(f.svc.handle_ble_provisioning_request(true));
  CHECK(ble.deinit_count == 0);
}

TEST_CASE("attached BLE scan returns results while the station is retained",
          "[go_wifi][attached]") {
  MockBleServer ble;
  Fixture f({}, &ble);
  f.seed_network();
  f.svc.connect_with_saved_credentials();
  f.hal.got_ip_cb(0xC0A80164);
  WifiServiceTestAccess::install_worker(f.svc);
  REQUIRE(f.svc.request_suspend(WifiService::SuspendMode::Services));
  WifiServiceTestAccess::finish_suspend(f.svc, WifiService::SuspendMode::Services);
  f.svc.complete_suspend(true);
  REQUIRE(f.svc.station_retained());
  REQUIRE(ble.init("Go"));
  REQUIRE(f.svc.attach_ble_provisioning());
  auto *scan = ble.find_char(PROVISIONING_UUID, "467a080f-e50f-42c9-b9b2-a2ab14d82725");
  REQUIRE(scan != nullptr);
  scan->simulate_write("1");
  f.svc.handle_ble_provisioning_request(true);
  REQUIRE(f.hal.scan_calls == 1);
  REQUIRE(f.svc.is_provisioning());
  f.hal.scan_cb(nullptr, 0);
  REQUIRE(f.rtos.first_event(EventType::BleProvisioningScanComplete) != nullptr);
  CHECK(scan->notify_count == 1);
  CHECK(scan->last_notified_value_str() == R"({"found":0})");
  f.svc.finish_ble_provisioning();
  CHECK_FALSE(f.svc.is_provisioning());
  CHECK(f.svc.is_online());
  CHECK(f.svc.ip() == 0xC0A80164);
  CHECK(f.hal.disconnect_calls == 0);
  CHECK(f.hal.connect_calls == 1);
  CHECK(ble.deinit_count == 0);
}

TEST_CASE("attached credentials save only after success and keep GATT available",
          "[go_wifi][attached]") {
  MockBleServer ble;
  Fixture f({}, &ble);
  REQUIRE(ble.init("Go"));
  REQUIRE(f.svc.attach_ble_provisioning());
  auto *credentials = ble.find_char(PROVISIONING_UUID, "703fa252-3d2a-4da9-a05c-83b0d9cacb8e");
  REQUIRE(credentials != nullptr);
  credentials->simulate_write(R"({"ssid":"NewWiFi","password":"secret12"})");
  CHECK(f.hal.connect_calls == 0);
  f.svc.handle_ble_provisioning_request(true);
  REQUIRE(f.svc.is_provisioning());
  REQUIRE(f.hal.connect_calls == 1);
  CHECK(f.hal.last_ssid == "NewWiFi");
  CHECK_FALSE(f.svc.has_saved_networks());
  f.rtos.captured.clear();
  SECTION("success retains the link and saves credentials") {
    f.hal.got_ip_cb(0xC0A80164);
    auto *event = f.rtos.first_event(EventType::ProvisioningStateChanged);
    REQUIRE(event != nullptr);
    CHECK(event->prov.event == static_cast<uint8_t>(ProvisioningEvent::Connected));
    CHECK(f.svc.has_saved_networks());
    f.svc.finish_ble_provisioning();
    CHECK(f.svc.is_online());
    CHECK(f.hal.disconnect_calls == 0);
    CHECK(f.svc.next_deadline_ms() == 0);
    // A subsequent network failure still reaches the normal retry policy.
    f.rtos.captured.clear();
    f.hal.sta_disconnected_cb(200);
    CHECK(f.rtos.first_event(EventType::WifiDisconnected) != nullptr);
  }
  SECTION("failed credentials remain unsaved and allow another attempt") {
    f.hal.sta_disconnected_cb(202);
    auto *event = f.rtos.first_event(EventType::ProvisioningStateChanged);
    REQUIRE(event != nullptr);
    CHECK(event->prov.event == static_cast<uint8_t>(ProvisioningEvent::ConnectFailed));
    CHECK_FALSE(f.svc.has_saved_networks());
    f.svc.finish_ble_provisioning();
    credentials->simulate_write(R"({"ssid":"OtherWiFi","password":"secret12"})");
    f.svc.handle_ble_provisioning_request(true);
    CHECK(f.hal.last_ssid == "OtherWiFi");
    CHECK(f.svc.is_provisioning());
  }
  SECTION("missing driver result times out") {
    f.svc.tick(WifiServiceTestAccess::deadline(f.svc));
    auto *event = f.rtos.first_event(EventType::ProvisioningStateChanged);
    REQUIRE(event != nullptr);
    CHECK(event->prov.event == static_cast<uint8_t>(ProvisioningEvent::ConnectFailed));
    CHECK_FALSE(f.svc.has_saved_networks());
    f.svc.finish_ble_provisioning();
    CHECK_FALSE(f.svc.is_provisioning());
  }
  SECTION("cancel retains the BLE service") {
    f.svc.stop_provisioning();
    CHECK_FALSE(f.svc.is_provisioning());
    CHECK_FALSE(f.svc.has_saved_networks());
    CHECK(f.svc.next_deadline_ms() == 0);
  }
  CHECK(f.svc.ble_provisioning_attached());
  CHECK(ble.deinit_count == 0);
}

TEST_CASE("attached credentials replace a retained station without disconnecting BLE",
          "[go_wifi][attached]") {
  MockBleServer ble;
  std::vector<std::string> calls;
  Fixture f({}, &ble);
  f.seed_network();
  f.svc.connect_with_saved_credentials(nullptr, true);
  f.hal.got_ip_cb(0xC0A80164);
  REQUIRE(f.svc.is_online());
  REQUIRE(ble.init("Go"));
  REQUIRE(f.svc.attach_ble_provisioning());
  auto *credentials = ble.find_char(PROVISIONING_UUID, "703fa252-3d2a-4da9-a05c-83b0d9cacb8e");
  REQUIRE(credentials != nullptr);
  f.hal.call_log = &calls;
  credentials->simulate_write(R"({"ssid":"NewWiFi","password":"secret12"})");
  f.svc.handle_ble_provisioning_request(true);
  REQUIRE(calls == std::vector<std::string>{"wifi_disconnect", "wifi_connect"});
  CHECK(f.hal.last_ssid == "NewWiFi");
  CHECK_FALSE(f.svc.is_online());
  auto *manager = WifiServiceTestAccess::provisioning_manager(f.svc);
  REQUIRE(manager->state() == ProvisioningState::Connecting);
  f.rtos.captured.clear();

  // The previous AP's disconnect arrives after the replacement attempt started.
  f.hal.sta_disconnected_cb(8);
  CHECK(manager->state() == ProvisioningState::Connecting);
  CHECK(f.rtos.captured.empty());
  CHECK(credentials->notify_count == 0);

  SECTION("new network connects and is saved") {
    f.hal.got_ip_cb(0xC0A80165);
    CHECK(manager->state() == ProvisioningState::Connected);
    CHECK(credentials->last_notified_value_str() == R"({"status":0})");
    f.svc.finish_ble_provisioning();
    CHECK(f.svc.is_online());
    CHECK(f.svc.ip() == 0xC0A80165);
    char ssids[WIFI_MAX_SAVED_NETWORKS][33]{};
    REQUIRE(f.wifi.list_networks(ssids, WIFI_MAX_SAVED_NETWORKS) == 2);
    CHECK(std::strcmp(ssids[0], "NewWiFi") == 0);
  }
  SECTION("new network authentication failure is reported") {
    f.hal.sta_disconnected_cb(202);
    CHECK(manager->state() == ProvisioningState::WaitingForCredentials);
    CHECK(credentials->last_notified_value_str() == R"({"status":10})");
    char ssids[WIFI_MAX_SAVED_NETWORKS][33]{};
    REQUIRE(f.wifi.list_networks(ssids, WIFI_MAX_SAVED_NETWORKS) == 1);
    CHECK(std::strcmp(ssids[0], "saved") == 0);
    f.svc.finish_ble_provisioning();
  }
  CHECK(f.hal.connect_calls == 2);
  CHECK(f.hal.disconnect_calls == 1);
  CHECK(f.svc.ble_provisioning_attached());
  CHECK(ble.deinit_count == 0);
}

TEST_CASE("opening attached setup cancels an old saved-network deadline", "[go_wifi][attached]") {
  MockBleServer ble;
  Fixture f({}, &ble);
  REQUIRE(ble.init("Go"));
  REQUIRE(f.svc.attach_ble_provisioning());
  f.seed_network();
  f.svc.connect_with_saved_credentials(nullptr, true);
  REQUIRE(f.svc.next_deadline_ms() != 0);
  f.svc.start_provisioning(ProvisioningTransport::BleAttached);
  CHECK(f.svc.next_deadline_ms() == 0);
  CHECK_FALSE(f.svc.is_connecting());
  CHECK_FALSE(f.svc.is_provisioning());
  CHECK(f.svc.station_retained());
  f.rtos.captured.clear();
  f.svc.tick(60'000);
  CHECK(f.rtos.first_event(EventType::WifiConnectionTimeout) == nullptr);
  CHECK(ble.deinit_count == 0);
}

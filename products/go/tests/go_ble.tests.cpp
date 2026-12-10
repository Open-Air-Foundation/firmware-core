/**
 * AirGradient Go — BLE Service tests
 *
 * Tests CBOR encoding, wire format conversion, pending write buffers,
 * notification flow, connection lifecycle, history download, and string
 * mapping through the BleServiceTestAccess friend class.
 */

#include "go_ble.h"
#include "go_ble_protocol.h"
#include "go_storage.h"
#include "rtos.h"
#include "hal/ble_server.h"

#include <cbor.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstring>
#include <functional>
#include <vector>

static constexpr uint64_t EXPECTED_ROUTE_POINT_WIRE_SIZE = 56;

// ===========================================================================
// Mock BLE types
// ===========================================================================

/// Captures set_value() data and notify() calls for test assertions.
class MockBleCharacteristic : public AgBleCharacteristic {
public:
  bool set_value(const uint8_t *data, size_t len) override {
    last_value.assign(data, data + len);
    all_values.push_back(last_value);
    set_value_count++;
    return true;
  }

  bool notify() override {
    // No-arg notify records the current stored value as the notified payload.
    last_notified_value = last_value;
    notify_count++;
    if (on_notify) {
      on_notify();
    }
    return notify_returns;
  }

  bool notify(const uint8_t *data, size_t len) override {
    // Records the supplied buffer; the stored (READ) value is left unchanged.
    last_notified_value.assign(data, data + len);
    notify_count++;
    if (on_notify) {
      on_notify();
    }
    return notify_returns;
  }

  void set_write_callback(AgBleWriteCallback callback) override { write_cb = callback; }

  // --- Test inspection ---
  std::vector<uint8_t> last_value;
  std::vector<std::vector<uint8_t>> all_values;
  std::vector<uint8_t> last_notified_value;
  int set_value_count = 0;
  int notify_count = 0;
  bool notify_returns = true;
  std::function<void()> on_notify;
  AgBleWriteCallback write_cb;

  void reset() {
    last_value.clear();
    all_values.clear();
    last_notified_value.clear();
    set_value_count = 0;
    notify_count = 0;
    notify_returns = true;
    on_notify = nullptr;
  }
};

/// Captures advertising calls for connection lifecycle tests.
class MockBleServer : public AgBleServer {
public:
  bool init(const char * /*device_name*/) override { return true; }
  void deinit() override {
    deinit_count++;
    advertising_interval_us = 0;
  }
  bool set_security(AgBleIoCapability /*io_cap*/, uint8_t /*auth_flags*/) override { return true; }
  bool delete_all_bonds() override {
    delete_all_bonds_count++;
    return delete_all_bonds_result;
  }
  AgBleGattService *add_service(const char * /*uuid*/) override { return nullptr; }
  bool set_advertising_name(const char * /*name*/) override { return true; }
  bool add_advertised_service_uuid(const char * /*uuid*/) override { return true; }
  bool set_manufacturer_data(const uint8_t * /*data*/, size_t /*len*/) override { return true; }

  bool set_advertising_interval(uint32_t interval_us) override {
    set_advertising_interval_count++;
    if (!set_advertising_interval_result) {
      return false;
    }
    advertising_interval_us = interval_us;
    return true;
  }

  bool start_advertising() override {
    start_advertising_count++;
    started_intervals_us.push_back(advertising_interval_us);
    return start_advertising_result;
  }

  bool stop_advertising() override {
    stop_advertising_count++;
    return true;
  }

  void set_connect_callback(AgBleConnectCallback /*cb*/) override {}
  void set_disconnect_callback(AgBleDisconnectCallback /*cb*/) override {}
  void set_passkey_display_callback(AgBlePasskeyDisplayCallback /*cb*/) override {}
  void set_auth_complete_callback(AgBleAuthCompleteCallback /*cb*/) override {}
  bool is_peer_authenticated() const override { return peer_authenticated; }

  // --- Test inspection ---
  uint32_t advertising_interval_us = 0;
  std::vector<uint32_t> started_intervals_us;
  int set_advertising_interval_count = 0;
  int deinit_count = 0;
  bool set_advertising_interval_result = true;
  bool start_advertising_result = true;
  int start_advertising_count = 0;
  int stop_advertising_count = 0;
  int delete_all_bonds_count = 0;
  bool delete_all_bonds_result = true;
  bool peer_authenticated = false;

  void reset() {
    advertising_interval_us = 0;
    started_intervals_us.clear();
    set_advertising_interval_count = 0;
    deinit_count = 0;
    set_advertising_interval_result = true;
    start_advertising_result = true;
    start_advertising_count = 0;
    stop_advertising_count = 0;
    delete_all_bonds_count = 0;
    delete_all_bonds_result = true;
    peer_authenticated = false;
  }
};

// ===========================================================================
// Storage spy — controllable stub data for history tests
// ===========================================================================

namespace storage_spy {

struct SessionEntry {
  uint32_t id;
  uint32_t point_count;
  time_t start_time;
  std::string name{};
};

static std::vector<SessionEntry> sessions;
static std::vector<RoutePoint> points;
static std::vector<MeasurementLogRecord> measurements;
static bool snapshot_ok = true;
static bool measurement_exists = true;
static uint32_t measurement_writer = 0;
static uint32_t deleted_measurement = 0;
static uint32_t total_capacity_kb = 0;
static uint32_t used_kb = 0;
static bool metadata_write_ok = true;
static bool delete_route_returns = true;
static uint32_t last_deleted_session_id = 0;

static void reset() {
  measurements.clear();
  snapshot_ok = measurement_exists = true;
  measurement_writer = deleted_measurement = 0;
  sessions.clear();
  points.clear();
  total_capacity_kb = 0;
  used_kb = 0;
  metadata_write_ok = true;
  delete_route_returns = true;
  last_deleted_session_id = 0;
}

} // namespace storage_spy

// ===========================================================================
// StorageService stubs (link-time replacements)
// ===========================================================================

// Stubs for methods that go_ble.cpp doesn't call but must link
StorageService::StorageService(PayloadCache &cache, NandStorage &nand)
    : _cache(cache), _nand(nand) {}
bool StorageService::init() { return true; }
void StorageService::cache_measurement(const MeasuresAGo & /*m*/) {}
void StorageService::clear_cache() {}
uint16_t StorageService::read_cached_field(CacheField /*f*/, float * /*out*/,
                                           uint16_t /*max*/) const {
  return 0;
}
uint16_t StorageService::read_cache(MeasuresAGo * /*out*/, uint16_t /*max*/) const { return 0; }
uint16_t StorageService::cached_count() const { return 0; }
void StorageService::backup_cache() const {}
void StorageService::restore_cache() {}
bool StorageService::create_route(uint32_t /*session_id*/) { return true; }
bool StorageService::resume_route(uint32_t /*session_id*/) { return true; }
bool StorageService::route_file_exists(uint32_t session_id) const {
  return std::any_of(storage_spy::sessions.begin(), storage_spy::sessions.end(),
                     [session_id](const auto &session) { return session.id == session_id; });
}
bool StorageService::set_route_name(uint32_t session, std::string_view name) {
  for (auto &entry : storage_spy::sessions) {
    if (entry.id == session && storage_spy::metadata_write_ok) {
      entry.name = name;
      return true;
    }
  }
  return false;
}
bool StorageService::read_route_name(uint32_t session, char *out, size_t capacity) const {
  for (const auto &entry : storage_spy::sessions) {
    if (entry.id == session && entry.name.size() < capacity) {
      memcpy(out, entry.name.c_str(), entry.name.size() + 1);
      return true;
    }
  }
  return false;
}
bool StorageService::append_route_point(const RoutePoint & /*point*/) { return true; }
bool StorageService::end_route() { return true; }
bool StorageService::is_route_active() const { return false; }
uint32_t StorageService::current_route_point_count() const { return 0; }
bool StorageService::delete_route(uint32_t session_id) {
  storage_spy::last_deleted_session_id = session_id;
  return storage_spy::delete_route_returns;
}
uint32_t StorageService::current_route_session_id() const { return 0; }
bool StorageService::clear_routes() { return true; }
bool StorageService::ensure_route_dir() const { return true; }

// History read stubs — controlled by storage_spy
uint16_t StorageService::session_count() const {
  return static_cast<uint16_t>(storage_spy::sessions.size());
}

uint16_t StorageService::list_sessions(uint32_t *out, uint16_t max_count) const {
  uint16_t count = 0;
  for (size_t i = 0; i < storage_spy::sessions.size() && count < max_count; i++) {
    out[count++] = storage_spy::sessions[i].id;
  }
  return count;
}

uint32_t StorageService::get_session_point_count(uint32_t session_id) const {
  for (const auto &s : storage_spy::sessions) {
    if (s.id == session_id) {
      return s.point_count;
    }
  }
  return 0;
}

uint16_t StorageService::read_route_points(uint32_t /*session_id*/, uint32_t offset,
                                           RoutePoint *out, uint16_t count) const {
  uint16_t read = 0;
  for (uint16_t i = 0; i < count && (offset + i) < storage_spy::points.size(); i++) {
    out[i] = storage_spy::points[offset + i];
    read++;
  }
  return read;
}

time_t StorageService::get_session_start_time(uint32_t session_id) const {
  for (const auto &s : storage_spy::sessions) {
    if (s.id == session_id) {
      return s.start_time;
    }
  }
  return 0;
}

uint32_t StorageService::total_capacity_kb() const { return storage_spy::total_capacity_kb; }

uint32_t StorageService::used_kb() const { return storage_spy::used_kb; }

bool StorageService::read_measurement(uint32_t sequence, uint32_t index,
                                      MeasurementLogRecord &out) const {
  if (sequence != 1 || !storage_spy::measurement_exists ||
      index >= storage_spy::measurements.size())
    return false;
  out = storage_spy::measurements[index];
  return true;
}
bool StorageService::next_measurement_log(uint32_t after, MeasurementLogInfo &out) const {
  if (after >= 1 || !storage_spy::measurement_exists)
    return false;
  out = {};
  out.sequence = 1;
  out.count = storage_spy::measurements.size();
  return true;
}
bool StorageService::protect_measurement_log(uint32_t sequence, MeasurementLogInfo &out) {
  if (sequence != 1 || !storage_spy::snapshot_ok || _protected_log != 0 ||
      !next_measurement_log(0, out))
    return false;
  _protected_log = sequence;
  return true;
}
bool StorageService::delete_measurement_log(uint32_t sequence) {
  if (!storage_spy::measurement_exists || sequence != 1 || sequence == _protected_log ||
      sequence == storage_spy::measurement_writer)
    return false;
  storage_spy::deleted_measurement = sequence;
  storage_spy::measurement_exists = false;
  return true;
}

// ===========================================================================
// BleServiceTestAccess — friend class for private member access
// ===========================================================================

class BleServiceTestAccess {
public:
  // --- State setters ---
  static void set_server(BleService &svc, AgBleServer *server) { svc._server = server; }
  static void set_connected(BleService &svc, bool connected) { svc._connected.store(connected); }
  static void set_measures_char(BleService &svc, AgBleCharacteristic *c) { svc._measures_char = c; }
  static void set_status_char(BleService &svc, AgBleCharacteristic *c) { svc._status_char = c; }
  static void set_config_char(BleService &svc, AgBleCharacteristic *c) { svc._config_char = c; }
  static void set_history_char(BleService &svc, AgBleCharacteristic *c) { svc._history_char = c; }
  static void set_export_active(BleService &svc, bool active) { svc._export_active = active; }
  static void set_export_session_id(BleService &svc, uint32_t id) { svc._export_session_id = id; }

  // --- Private method access ---
  static void on_connect(BleService &svc, uint16_t h) { svc.on_connect(h); }
  static void on_disconnect(BleService &svc, uint16_t h, int r) { svc.on_disconnect(h, r); }
  static void on_config_write(BleService &svc, const uint8_t *d, size_t l) {
    svc.on_config_write(d, l);
  }
  static void on_history_write(BleService &svc, const uint8_t *d, size_t l) {
    svc.on_history_write(d, l);
  }

  static size_t encode_measures(BleService &svc, uint8_t *buf, size_t sz, const MeasuresAGo &m,
                                const GpsData &gps, time_t ts) {
    return svc.encode_measures(buf, sz, m, gps, ts);
  }
  static size_t encode_status(BleService &svc, uint8_t *buf, size_t sz, const PowerSnapshot &p,
                              const GpsData &gps, uint32_t session_id, TrackingState tracking_state,
                              uint32_t remaining_minutes) {
    return svc.encode_status(buf, sz, p, gps, session_id, tracking_state, remaining_minutes);
  }
  static size_t encode_config(BleService &svc, uint8_t *buf, size_t sz, const GoSettings &s) {
    return svc.encode_config(buf, sz, s);
  }
  static size_t encode_config_delta(BleService &svc, uint8_t *buf, size_t sz,
                                    const GoSettings &prev, const GoSettings &cur) {
    return svc.encode_config_delta(buf, sz, prev, cur);
  }
  static size_t encode_status_transition(BleService &svc, uint8_t *buf, size_t sz,
                                         uint32_t session_id, TrackingState tracking_state,
                                         uint32_t remaining_minutes) {
    return svc.encode_status_transition(buf, sz, session_id, tracking_state, remaining_minutes);
  }
  static size_t encode_status_charging(BleService &svc, uint8_t *buf, size_t sz,
                                       const PowerSnapshot &p) {
    return svc.encode_status_charging(buf, sz, p);
  }
  static size_t encode_status_disc(BleService &svc, uint8_t *buf, size_t sz, BleDiscReason r) {
    return svc.encode_status_disc(buf, sz, r);
  }
  static const char *disc_reason_to_str(BleDiscReason r) {
    return BleService::disc_reason_to_str(r);
  }

  static void route_point_to_wire(const RoutePoint &point, uint8_t *out) {
    BleService::route_point_to_wire(point, out);
  }

  static const char *charging_state_to_str(BmsChargingState state) {
    return BleService::charging_state_to_str(state);
  }
  static const char *gps_mode_to_str(GpsMode mode) { return BleService::gps_mode_to_str(mode); }
  static uint16_t measures_properties() { return BleService::measures_properties(); }
  static uint16_t status_properties() { return BleService::status_properties(); }
  static uint16_t config_properties() { return BleService::config_properties(); }
  static uint16_t history_properties() { return BleService::history_properties(); }

  // --- State readers ---
  static bool export_active(const BleService &svc) { return svc._export_active; }
  static uint32_t export_session_id(const BleService &svc) { return svc._export_session_id; }
};

// ===========================================================================
// CBOR decode helpers for test assertions
// ===========================================================================

/// Decode a CBOR map from a buffer. Returns key-value pairs as string->CborValue.
/// Only supports top-level flat maps. Asserts on decode errors.
struct CborMapEntry {
  std::string key;
  CborType type;
  // Decoded value — use whichever field matches .type
  int64_t int_val = 0;
  uint64_t uint_val = 0;
  double float_val = 0.0;
  bool bool_val = false;
  std::string text_val;
};

static std::vector<CborMapEntry> decode_cbor_map(const uint8_t *data, size_t len) {
  std::vector<CborMapEntry> entries;
  CborParser parser;
  CborValue it;
  REQUIRE(cbor_parser_init(data, len, 0, &parser, &it) == CborNoError);
  REQUIRE(cbor_value_is_map(&it));

  CborValue map;
  REQUIRE(cbor_value_enter_container(&it, &map) == CborNoError);

  while (!cbor_value_at_end(&map)) {
    CborMapEntry entry;

    // Key must be text
    REQUIRE(cbor_value_is_text_string(&map));
    size_t key_len = 0;
    cbor_value_get_string_length(&map, &key_len);
    entry.key.resize(key_len);
    cbor_value_copy_text_string(&map, entry.key.data(), &key_len, &map);

    // Value
    entry.type = cbor_value_get_type(&map);
    if (cbor_value_is_unsigned_integer(&map)) {
      cbor_value_get_uint64(&map, &entry.uint_val);
      cbor_value_advance_fixed(&map);
    } else if (cbor_value_is_integer(&map)) {
      cbor_value_get_int64(&map, &entry.int_val);
      cbor_value_advance_fixed(&map);
    } else if (cbor_value_is_float(&map)) {
      float f;
      cbor_value_get_float(&map, &f);
      entry.float_val = static_cast<double>(f);
      cbor_value_advance_fixed(&map);
    } else if (cbor_value_is_double(&map)) {
      cbor_value_get_double(&map, &entry.float_val);
      cbor_value_advance_fixed(&map);
    } else if (cbor_value_is_boolean(&map)) {
      cbor_value_get_boolean(&map, &entry.bool_val);
      cbor_value_advance_fixed(&map);
    } else if (cbor_value_is_text_string(&map)) {
      size_t val_len = 0;
      cbor_value_get_string_length(&map, &val_len);
      entry.text_val.resize(val_len);
      cbor_value_copy_text_string(&map, entry.text_val.data(), &val_len, &map);
    } else {
      // Skip unknown types
      cbor_value_advance(&map);
    }

    entries.push_back(entry);
  }

  return entries;
}

static const CborMapEntry *find_entry(const std::vector<CborMapEntry> &entries,
                                      const std::string &key) {
  for (const auto &e : entries) {
    if (e.key == key) {
      return &e;
    }
  }
  return nullptr;
}

static bool top_level_value_is_map(const uint8_t *data, size_t len, const char *target_key) {
  CborParser parser;
  CborValue root;
  REQUIRE(cbor_parser_init(data, len, 0, &parser, &root) == CborNoError);
  REQUIRE(cbor_value_is_map(&root));

  CborValue map;
  REQUIRE(cbor_value_enter_container(&root, &map) == CborNoError);
  while (!cbor_value_at_end(&map)) {
    REQUIRE(cbor_value_is_text_string(&map));
    size_t key_len = 0;
    cbor_value_get_string_length(&map, &key_len);
    std::string key(key_len, '\0');
    cbor_value_copy_text_string(&map, key.data(), &key_len, &map);

    if (key == target_key) {
      return cbor_value_is_map(&map);
    }
    cbor_value_advance(&map);
  }
  return false;
}

static uint64_t pm25_correction_flags(const uint8_t *data, size_t len) {
  CborParser parser;
  CborValue root;
  REQUIRE(cbor_parser_init(data, len, 0, &parser, &root) == CborNoError);

  CborValue map;
  REQUIRE(cbor_value_enter_container(&root, &map) == CborNoError);
  while (!cbor_value_at_end(&map)) {
    size_t key_len = 0;
    REQUIRE(cbor_value_get_string_length(&map, &key_len) == CborNoError);
    std::string key(key_len, '\0');
    REQUIRE(cbor_value_copy_text_string(&map, key.data(), &key_len, &map) == CborNoError);
    if (key != "pm25_corr") {
      REQUIRE(cbor_value_advance(&map) == CborNoError);
      continue;
    }

    CborValue correction;
    REQUIRE(cbor_value_enter_container(&map, &correction) == CborNoError);
    while (!cbor_value_at_end(&correction)) {
      REQUIRE(cbor_value_get_string_length(&correction, &key_len) == CborNoError);
      key.assign(key_len, '\0');
      REQUIRE(cbor_value_copy_text_string(&correction, key.data(), &key_len, &correction) ==
              CborNoError);
      if (key != "v") {
        REQUIRE(cbor_value_advance(&correction) == CborNoError);
        continue;
      }

      CborValue values;
      REQUIRE(cbor_value_enter_container(&correction, &values) == CborNoError);
      for (int i = 0; i < 3; ++i) {
        REQUIRE(cbor_value_advance(&values) == CborNoError);
      }
      uint64_t flags = 0;
      REQUIRE(cbor_value_get_uint64(&values, &flags) == CborNoError);
      return flags;
    }
  }
  FAIL("pm25_corr.v missing");
  return UINT64_MAX;
}

// Conservative single-PDU budget (mirrors BLE_NOTIFY_MAX_BYTES in go_ble.cpp);
// the 185-byte minimum MTU yields a 182-byte PDU, so 180 is the test bound.
static constexpr size_t TEST_NOTIFY_BUDGET = 180;
static constexpr int TEST_MAX_AUTO_LOCK_SECONDS = 60;

// ===========================================================================
// Test fixture helpers
// ===========================================================================

/// Null-backed PayloadCache and NandStorage for StorageService construction.
/// StorageService methods are all stubbed, so these are never used.
static PayloadCache *null_cache_ptr = nullptr;
static NandStorage *null_nand_ptr = nullptr;

/// Default BLE server for BleService construction.  Tests that need a live
/// mock for advertising assertions construct their own MockBleServer and
/// inject it via BleServiceTestAccess::set_server().
static MockBleServer default_ble_server;
class HistoryClock : public RTOS {
public:
  uint64_t now = 0;
  uint64_t get_time_ms_impl() override { return now; }
  std::function<void()> on_delay;
  void delay_ms_impl(uint32_t ms) override {
    now += ms;
    REQUIRE(on_delay);
    on_delay();
  }
};
static HistoryClock history_clock;
struct HistoryClockSetup {
  HistoryClockSetup() { RTOS::set_instance(&history_clock); }
  ~HistoryClockSetup() { RTOS::set_instance(nullptr); }
};
static HistoryClockSetup history_clock_setup;

/// Helper: constructs a valid MeasuresAGo with all sensors reading valid data.
static MeasuresAGo make_valid_measures() {
  MeasuresAGo m{};
  m.temp_hum_a.temperature = 23.5f;
  m.temp_hum_a.humidity = 45.2f;
  m.pm_a.pm_01 = 5.0f;
  m.pm_a.pm_25 = 8.3f;
  m.pm_a.pm_10 = 12.1f;
  m.co2.co2 = 450;
  m.tvoc_nox.tvoc_index = 120;
  m.tvoc_nox.nox_index = 5;
  m.pressure.pressure = 1013.2f;
  return m;
}

/// Helper: constructs a valid GpsData with a 3D fix.
static GpsData make_valid_gps() {
  GpsData gps{};
  gps.position.latitude = 47.376887;
  gps.position.longitude = 8.541694;
  gps.altitude_m = 408.0f;
  gps.fix.fix_type = GpsFixType::Fix3D;
  gps.fix.satellite_count = 12;
  return gps;
}

/// Helper: constructs default GoSettings.
static GoSettings make_default_settings() { return GoSettings{}; }

/// Helper: constructs a PowerSnapshot with valid data.
static PowerSnapshot make_valid_power() {
  PowerSnapshot p{};
  p.battery_voltage = 3.85f;
  p.battery_percentage = 72.0f;
  p.charging_status = BmsChargingState::NotCharging;
  return p;
}

// ===========================================================================
// Tests
// ===========================================================================

TEST_CASE("BLE: state queries default values") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  CHECK(svc.is_initialized() == false);
  CHECK(svc.is_connected() == false);
}

TEST_CASE("BLE: characteristics always require authenticated access") {
  const uint16_t measures_props = BleServiceTestAccess::measures_properties();
  const uint16_t status_props = BleServiceTestAccess::status_properties();
  const uint16_t config_props = BleServiceTestAccess::config_properties();
  const uint16_t history_props = BleServiceTestAccess::history_properties();

  CHECK((measures_props & (AgBleProperty::READ | AgBleProperty::NOTIFY)) ==
        (AgBleProperty::READ | AgBleProperty::NOTIFY));
  CHECK((status_props & (AgBleProperty::READ | AgBleProperty::NOTIFY)) ==
        (AgBleProperty::READ | AgBleProperty::NOTIFY));
  CHECK((config_props & (AgBleProperty::READ | AgBleProperty::WRITE | AgBleProperty::NOTIFY)) ==
        (AgBleProperty::READ | AgBleProperty::WRITE | AgBleProperty::NOTIFY));
  CHECK((history_props & (AgBleProperty::WRITE | AgBleProperty::NOTIFY)) ==
        (AgBleProperty::WRITE | AgBleProperty::NOTIFY));

  // Security is mandatory: every characteristic gates access behind pairing.
  CHECK((measures_props & AgBleProperty::READ_AUTHEN) != 0);
  CHECK((status_props & AgBleProperty::READ_AUTHEN) != 0);
  CHECK((config_props & AgBleProperty::READ_AUTHEN) != 0);
  CHECK((config_props & AgBleProperty::WRITE_AUTHEN) != 0);
  CHECK((history_props & AgBleProperty::WRITE_AUTHEN) != 0);
}

// ---------------------------------------------------------------------------
// Pending write buffers
// ---------------------------------------------------------------------------

TEST_CASE("BLE: take_pending_config_write returns 0 when no data pending") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  uint8_t buf[256];
  CHECK(svc.take_pending_config_write(buf, sizeof(buf)) == 0);
}

TEST_CASE("BLE: on_config_write stores data and take retrieves it") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  uint8_t write_data[] = {0xA1, 0x62, 0x6F, 0x70};
  BleServiceTestAccess::on_config_write(svc, write_data, sizeof(write_data));
  CHECK(svc.has_pending_writes());

  uint8_t buf[256];
  size_t len = svc.take_pending_config_write(buf, sizeof(buf));
  CHECK_FALSE(svc.has_pending_writes());
  REQUIRE(len == sizeof(write_data));
  CHECK(memcmp(buf, write_data, len) == 0);

  // Second call returns 0 (cleared)
  CHECK(svc.take_pending_config_write(buf, sizeof(buf)) == 0);
}

TEST_CASE("BLE: on_config_write rejects null data") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  BleServiceTestAccess::on_config_write(svc, nullptr, 4);

  uint8_t buf[256];
  CHECK(svc.take_pending_config_write(buf, sizeof(buf)) == 0);
}

TEST_CASE("BLE: on_config_write rejects zero length") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  uint8_t data[] = {0x01};
  BleServiceTestAccess::on_config_write(svc, data, 0);

  uint8_t buf[256];
  CHECK(svc.take_pending_config_write(buf, sizeof(buf)) == 0);
}

TEST_CASE("BLE: on_config_write rejects oversized data") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  uint8_t data[257];
  memset(data, 0xAA, sizeof(data));
  BleServiceTestAccess::on_config_write(svc, data, sizeof(data));

  uint8_t buf[257];
  CHECK(svc.take_pending_config_write(buf, sizeof(buf)) == 0);
}

TEST_CASE("BLE: take_pending_config_write truncates to buffer size") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  uint8_t write_data[16];
  for (size_t i = 0; i < sizeof(write_data); i++) {
    write_data[i] = static_cast<uint8_t>(i);
  }
  BleServiceTestAccess::on_config_write(svc, write_data, sizeof(write_data));

  uint8_t buf[4];
  size_t len = svc.take_pending_config_write(buf, sizeof(buf));
  REQUIRE(len == 4);
  CHECK(buf[0] == 0x00);
  CHECK(buf[3] == 0x03);
}

TEST_CASE("BLE: on_history_write stores data and take retrieves it") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  uint8_t write_data[] = {0xB1, 0x22, 0x33};
  BleServiceTestAccess::on_history_write(svc, write_data, sizeof(write_data));
  CHECK(svc.has_pending_writes());

  uint8_t buf[256];
  size_t len = svc.take_pending_history_write(buf, sizeof(buf));
  CHECK_FALSE(svc.has_pending_writes());
  REQUIRE(len == sizeof(write_data));
  CHECK(memcmp(buf, write_data, len) == 0);

  // Cleared after retrieval
  CHECK(svc.take_pending_history_write(buf, sizeof(buf)) == 0);
}

TEST_CASE("BLE: on_history_write rejects invalid input") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  // null data
  BleServiceTestAccess::on_history_write(svc, nullptr, 4);
  uint8_t buf[256];
  CHECK(svc.take_pending_history_write(buf, sizeof(buf)) == 0);

  // zero length
  uint8_t data[] = {0x01};
  BleServiceTestAccess::on_history_write(svc, data, 0);
  CHECK(svc.take_pending_history_write(buf, sizeof(buf)) == 0);
}

// ---------------------------------------------------------------------------
// CBOR encoding: Measures
// ---------------------------------------------------------------------------

TEST_CASE("BLE: encode_measures with all sensors valid and GPS fix") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  auto m = make_valid_measures();
  auto gps = make_valid_gps();
  time_t ts = 1711234567;

  uint8_t buf[512];
  size_t len = BleServiceTestAccess::encode_measures(svc, buf, sizeof(buf), m, gps, ts);
  REQUIRE(len > 0);

  auto entries = decode_cbor_map(buf, len);

  // All sensor fields present
  CHECK(find_entry(entries, "t") != nullptr);
  CHECK(find_entry(entries, "h") != nullptr);
  CHECK(find_entry(entries, "pm1") != nullptr);
  CHECK(find_entry(entries, "pm25") != nullptr);
  CHECK(find_entry(entries, "pm10") != nullptr);
  CHECK(find_entry(entries, "co2") != nullptr);
  CHECK(find_entry(entries, "tvoc") != nullptr);
  CHECK(find_entry(entries, "nox") != nullptr);
  CHECK(find_entry(entries, "pres") != nullptr);

  // GPS fields present
  CHECK(find_entry(entries, "lat") != nullptr);
  CHECK(find_entry(entries, "lon") != nullptr);
  CHECK(find_entry(entries, "alt") != nullptr);
  CHECK(find_entry(entries, "fix") != nullptr);
  CHECK(find_entry(entries, "sat") != nullptr);

  // Timestamp always present
  auto *ts_entry = find_entry(entries, "ts");
  REQUIRE(ts_entry != nullptr);
  CHECK(ts_entry->uint_val == 1711234567);

  // Spot-check values
  CHECK_THAT(find_entry(entries, "t")->float_val, Catch::Matchers::WithinAbs(23.5, 0.1));
  CHECK(find_entry(entries, "co2")->uint_val == 450);
  CHECK_THAT(find_entry(entries, "lat")->float_val, Catch::Matchers::WithinAbs(47.376887, 0.0001));
  CHECK(find_entry(entries, "fix")->uint_val == 3);
  CHECK(find_entry(entries, "sat")->uint_val == 12);
}

TEST_CASE("BLE: encode_measures without GPS fix omits GPS keys") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  auto m = make_valid_measures();
  GpsData gps{}; // default = NoFix
  time_t ts = 1711234567;

  uint8_t buf[512];
  size_t len = BleServiceTestAccess::encode_measures(svc, buf, sizeof(buf), m, gps, ts);
  REQUIRE(len > 0);

  auto entries = decode_cbor_map(buf, len);

  CHECK(find_entry(entries, "lat") == nullptr);
  CHECK(find_entry(entries, "lon") == nullptr);
  CHECK(find_entry(entries, "alt") == nullptr);
  CHECK(find_entry(entries, "fix") == nullptr);
  CHECK(find_entry(entries, "sat") == nullptr);

  // Sensor fields still present
  CHECK(find_entry(entries, "t") != nullptr);
  CHECK(find_entry(entries, "ts") != nullptr);
}

TEST_CASE("BLE: encode_measures omits invalid sensor fields") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  MeasuresAGo m{};
  // Only temperature is valid
  m.temp_hum_a.temperature = 22.0f;
  m.temp_hum_a.humidity = MeasuresInvalid::HUMIDITY;
  m.co2.co2 = MeasuresInvalid::CO2;
  m.tvoc_nox.tvoc_index = MeasuresInvalid::TVOC;
  m.tvoc_nox.nox_index = MeasuresInvalid::NOX;
  m.pressure.pressure = MeasuresInvalid::PRESSURE;

  GpsData gps{};
  time_t ts = 100;

  uint8_t buf[512];
  size_t len = BleServiceTestAccess::encode_measures(svc, buf, sizeof(buf), m, gps, ts);
  REQUIRE(len > 0);

  auto entries = decode_cbor_map(buf, len);

  CHECK(find_entry(entries, "t") != nullptr);
  CHECK(find_entry(entries, "h") == nullptr);
  CHECK(find_entry(entries, "co2") == nullptr);
  CHECK(find_entry(entries, "tvoc") == nullptr);
  CHECK(find_entry(entries, "nox") == nullptr);
  CHECK(find_entry(entries, "pres") == nullptr);
  CHECK(find_entry(entries, "ts") != nullptr);
}

TEST_CASE("BLE: encode_measures with no valid sensors has only timestamp") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  MeasuresAGo m{};
  m.temp_hum_a.temperature = MeasuresInvalid::TEMPERATURE;
  m.temp_hum_a.humidity = MeasuresInvalid::HUMIDITY;
  m.pm_a.pm_01 = MeasuresInvalid::PM;
  m.pm_a.pm_25 = MeasuresInvalid::PM;
  m.pm_a.pm_10 = MeasuresInvalid::PM;
  m.co2.co2 = MeasuresInvalid::CO2;
  m.tvoc_nox.tvoc_index = MeasuresInvalid::TVOC;
  m.tvoc_nox.nox_index = MeasuresInvalid::NOX;
  m.pressure.pressure = MeasuresInvalid::PRESSURE;

  GpsData gps{};
  time_t ts = 999;

  uint8_t buf[512];
  size_t len = BleServiceTestAccess::encode_measures(svc, buf, sizeof(buf), m, gps, ts);
  REQUIRE(len > 0);

  auto entries = decode_cbor_map(buf, len);
  CHECK(entries.size() == 1);
  CHECK(entries[0].key == "ts");
  CHECK(entries[0].uint_val == 999);
}

// ---------------------------------------------------------------------------
// CBOR encoding: Status
// ---------------------------------------------------------------------------

TEST_CASE("BLE: encode_status retains existing fields and adds trk") {
  storage_spy::reset();
  storage_spy::total_capacity_kb = 262144;
  storage_spy::used_kb = 8192;

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  auto power = make_valid_power();
  auto gps = make_valid_gps();

  uint8_t buf[256];
  size_t len =
      BleServiceTestAccess::encode_status(svc, buf, sizeof(buf), power, gps, 10042,
                                          TrackingState::Recording, TRACKING_DURATION_MAX_MINUTES);
  REQUIRE(len > 0);

  auto entries = decode_cbor_map(buf, len);
  CHECK(entries.size() == 12);

  CHECK(find_entry(entries, "gps_fix")->uint_val == 3);
  CHECK(find_entry(entries, "gps_sat")->uint_val == 12);
  CHECK(find_entry(entries, "bat_pct")->uint_val == 72);
  CHECK_THAT(find_entry(entries, "bat_v")->float_val, Catch::Matchers::WithinAbs(3.85, 0.01));
  CHECK(find_entry(entries, "charging")->text_val == "none");
  CHECK(find_entry(entries, "tracking")->bool_val == true);
  CHECK(find_entry(entries, "session")->uint_val == 10042);
  CHECK(find_entry(entries, "flash_kb")->uint_val == 262144);
  CHECK(find_entry(entries, "used_kb")->uint_val == 8192);
  CHECK(find_entry(entries, "trk")->uint_val == 1);
}

TEST_CASE("BLE: encode_status clamps negative battery values to 0") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  PowerSnapshot power{};
  power.battery_voltage = -1.0f;
  power.battery_percentage = -1.0f;
  GpsData gps{};

  uint8_t buf[256];
  size_t len = BleServiceTestAccess::encode_status(svc, buf, sizeof(buf), power, gps, 0,
                                                   TrackingState::Idle, TRACKING_TIME_INVALID_S);
  REQUIRE(len > 0);

  auto entries = decode_cbor_map(buf, len);
  CHECK(find_entry(entries, "bat_pct")->uint_val == 0);
  CHECK_THAT(find_entry(entries, "bat_v")->float_val, Catch::Matchers::WithinAbs(0.0, 0.01));
}

// ---------------------------------------------------------------------------
// CBOR encoding: Config
// ---------------------------------------------------------------------------

TEST_CASE("BLE: encode_config produces 20 keys with compact device config") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  auto settings = make_default_settings();

  uint8_t buf[512];
  size_t len = BleServiceTestAccess::encode_config(svc, buf, sizeof(buf), settings);
  REQUIRE(len > 0);

  auto entries = decode_cbor_map(buf, len);
  CHECK(entries.size() == 20);

  CHECK(find_entry(entries, "tracking_int") != nullptr);
  CHECK(find_entry(entries, "idle_int") != nullptr);
  CHECK(find_entry(entries, "wifi") != nullptr);
  CHECK(find_entry(entries, "meas_int") == nullptr);
  CHECK(find_entry(entries, "normal_int") == nullptr);
  CHECK(find_entry(entries, "pm_int") == nullptr);
  CHECK(find_entry(entries, "other_int") == nullptr);
  CHECK(find_entry(entries, "disp_int") == nullptr);
  CHECK(find_entry(entries, "temp_f") != nullptr);
  CHECK(find_entry(entries, "alt_ft") != nullptr);
  CHECK(find_entry(entries, "pm_aqi") != nullptr);
  REQUIRE(find_entry(entries, "pchart") != nullptr);
  CHECK(find_entry(entries, "pchart")->uint_val == 1);
  CHECK(find_entry(entries, "gps_mode") != nullptr);
  CHECK(find_entry(entries, "auto_lock") != nullptr);
  CHECK(find_entry(entries, "op_mode") == nullptr);
  CHECK(find_entry(entries, "bled") != nullptr);
  REQUIRE(find_entry(entries, "bledi") != nullptr);
  CHECK(find_entry(entries, "bledi")->text_val == "aqi");
  CHECK(find_entry(entries, "tled") != nullptr);
  CHECK(find_entry(entries, "buz") != nullptr);
  CHECK(find_entry(entries, "abc") != nullptr);
  CHECK(find_entry(entries, "tlo") != nullptr);
  CHECK(find_entry(entries, "nlo") != nullptr);
  CHECK(top_level_value_is_map(buf, len, "pm25_corr"));
  CHECK(top_level_value_is_map(buf, len, "temp_corr"));
  CHECK(top_level_value_is_map(buf, len, "hum_corr"));
  CHECK(len < 256);
}

TEST_CASE("BLE: encode_config values match settings") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  GoSettings s{};
  s.tracking_interval_seconds = 30;
  s.use_fahrenheit = true;
  s.use_feet = true;
  s.gps_mode = GpsMode::AlwaysOff;
  s.wifi_enabled = true;
  s.buzzer_enabled = true;
  s.co2_abc_days = CO2_ABC_DAYS_DISABLED;
  s.tvoc_learning_offset = LEARNING_OFFSET_HOURS_MIN;
  s.nox_learning_offset = LEARNING_OFFSET_HOURS_MAX;

  uint8_t buf[512];
  size_t len = BleServiceTestAccess::encode_config(svc, buf, sizeof(buf), s);
  REQUIRE(len > 0);

  auto entries = decode_cbor_map(buf, len);
  CHECK(find_entry(entries, "tracking_int")->uint_val == 30);
  REQUIRE(find_entry(entries, "idle_int") != nullptr);
  CHECK(find_entry(entries, "idle_int")->uint_val == s.idle_interval_seconds);
  REQUIRE(find_entry(entries, "wifi") != nullptr);
  CHECK(find_entry(entries, "wifi")->bool_val);
  CHECK(find_entry(entries, "pm_int") == nullptr);
  CHECK(find_entry(entries, "other_int") == nullptr);
  CHECK(find_entry(entries, "disp_int") == nullptr);
  CHECK(find_entry(entries, "temp_f")->bool_val == true);
  CHECK(find_entry(entries, "alt_ft")->bool_val == true);
  CHECK(find_entry(entries, "gps_mode")->text_val == "off");
  CHECK(find_entry(entries, "buz")->bool_val == true);
  CHECK(find_entry(entries, "abc")->int_val == CO2_ABC_DAYS_DISABLED);
  CHECK(find_entry(entries, "tlo")->uint_val == LEARNING_OFFSET_HOURS_MIN);
  CHECK(find_entry(entries, "nlo")->uint_val == LEARNING_OFFSET_HOURS_MAX);
}

TEST_CASE("BLE: encode_config clears the retired PM25 EPA flag") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  GoSettings settings{};
  settings.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::CustomViaPm25Raw;
  settings.corrections.pm25.use_epa2021 = true;

  uint8_t buf[512];
  const size_t len = BleServiceTestAccess::encode_config(svc, buf, sizeof(buf), settings);
  REQUIRE(len > 0);
  CHECK(pm25_correction_flags(buf, len) == 0);
}

TEST_CASE("BLE: factory PM calibration is reported as custom in config and notifications") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  GoSettings settings{};
  settings.corrections.pm25 = {Pm25CorrectionAlgorithm::FactoryCalibration, 1.25f, -0.5f, false};

  uint8_t buf[512];
  size_t len = 0;
  SECTION("full config") {
    len = BleServiceTestAccess::encode_config(svc, buf, sizeof(buf), settings);
  }
  SECTION("config notification") {
    const GoSettings previous{};
    len = BleServiceTestAccess::encode_config_delta(svc, buf, sizeof(buf), previous, settings);
  }
  REQUIRE(len > 0);

  CborParser parser;
  CborValue root;
  REQUIRE(cbor_parser_init(buf, len, 0, &parser, &root) == CborNoError);
  CborValue correction;
  REQUIRE(cbor_value_map_find_value(&root, "pm25_corr", &correction) == CborNoError);
  REQUIRE(cbor_value_is_map(&correction));
  CborValue array;
  REQUIRE(cbor_value_map_find_value(&correction, "v", &array) == CborNoError);
  REQUIRE(cbor_value_is_array(&array));
  CborValue values;
  REQUIRE(cbor_value_enter_container(&array, &values) == CborNoError);
  uint64_t algorithm = 0;
  REQUIRE(cbor_value_get_uint64(&values, &algorithm) == CborNoError);
  CHECK(algorithm == 2);
  REQUIRE(cbor_value_advance(&values) == CborNoError);
  float scale = 0.0f;
  REQUIRE(cbor_value_get_float(&values, &scale) == CborNoError);
  CHECK(scale == 1.25f);
  REQUIRE(cbor_value_advance(&values) == CborNoError);
  float intercept = 0.0f;
  REQUIRE(cbor_value_get_float(&values, &intercept) == CborNoError);
  CHECK(intercept == -0.5f);
  CHECK(pm25_correction_flags(buf, len) == 0);
  CHECK(settings.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::FactoryCalibration);
}

// ---------------------------------------------------------------------------
// encode_config_delta (NOTIFY form: "type":"config" + changed fields only)
// ---------------------------------------------------------------------------

TEST_CASE("BLE: encode_config_delta single-field change yields 2-key map") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  GoSettings prev = make_default_settings();
  GoSettings cur = prev;
  cur.tracking_interval_seconds = prev.tracking_interval_seconds + 5;

  uint8_t buf[256];
  size_t len = BleServiceTestAccess::encode_config_delta(svc, buf, sizeof(buf), prev, cur);
  REQUIRE(len > 0);
  CHECK(len <= TEST_NOTIFY_BUDGET);

  auto entries = decode_cbor_map(buf, len);
  CHECK(entries.size() == 2); // "type" + "tracking_int"
  CHECK(find_entry(entries, "type")->text_val == "config");
  REQUIRE(find_entry(entries, "tracking_int") != nullptr);
  CHECK(find_entry(entries, "tracking_int")->uint_val == cur.tracking_interval_seconds);
}

TEST_CASE("BLE: encode_config_delta correction change yields one nested field") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  GoSettings prev = make_default_settings();
  GoSettings cur = prev;
  cur.corrections.temperature.algorithm = LinearCorrectionAlgorithm::Custom;
  cur.corrections.temperature.scaling_factor = 1.01f;
  cur.corrections.temperature.intercept = -0.4f;

  uint8_t buf[256];
  size_t len = BleServiceTestAccess::encode_config_delta(svc, buf, sizeof(buf), prev, cur);
  REQUIRE(len > 0);
  CHECK(len <= TEST_NOTIFY_BUDGET);

  auto entries = decode_cbor_map(buf, len);
  CHECK(entries.size() == 2); // "type" + "temp_corr"
  CHECK(find_entry(entries, "type")->text_val == "config");
  CHECK(top_level_value_is_map(buf, len, "temp_corr"));
  CHECK(find_entry(entries, "pm25_corr") == nullptr);
  CHECK(find_entry(entries, "hum_corr") == nullptr);
}

TEST_CASE("BLE: encode_config_delta includes compact device config changes") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  GoSettings prev = make_default_settings();
  GoSettings cur = prev;
  cur.buzzer_enabled = true;
  cur.co2_abc_days = CO2_ABC_DAYS_DISABLED;
  cur.tvoc_learning_offset = LEARNING_OFFSET_HOURS_MIN;
  cur.nox_learning_offset = LEARNING_OFFSET_HOURS_MAX;

  uint8_t buf[256];
  size_t len = BleServiceTestAccess::encode_config_delta(svc, buf, sizeof(buf), prev, cur);
  REQUIRE(len > 0);
  CHECK(len <= TEST_NOTIFY_BUDGET);

  auto entries = decode_cbor_map(buf, len);
  CHECK(entries.size() == 5);
  CHECK(find_entry(entries, "buz")->bool_val == true);
  CHECK(find_entry(entries, "abc")->int_val == CO2_ABC_DAYS_DISABLED);
  CHECK(find_entry(entries, "tlo")->uint_val == LEARNING_OFFSET_HOURS_MIN);
  CHECK(find_entry(entries, "nlo")->uint_val == LEARNING_OFFSET_HOURS_MAX);
}

TEST_CASE("BLE: encode_config_delta skips changes outside the BLE config surface") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  GoSettings s = make_default_settings();

  uint8_t buf[256];
  CHECK(BleServiceTestAccess::encode_config_delta(svc, buf, sizeof(buf), s, s) == 0);

  GoSettings local_only = s;
  local_only.disable_cloud = true;
  CHECK(BleServiceTestAccess::encode_config_delta(svc, buf, sizeof(buf), s, local_only) == 0);
}

TEST_CASE("BLE: notify_config sends altitude-unit-only changes") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  GoSettings meters = make_default_settings();
  GoSettings feet = meters;
  feet.use_feet = true;

  svc.notify_config(meters, feet);

  CHECK(config_char.set_value_count == 1);
  REQUIRE(config_char.notify_count == 1);

  const auto read_entries =
      decode_cbor_map(config_char.last_value.data(), config_char.last_value.size());
  CHECK(read_entries.size() == 20);
  CHECK(find_entry(read_entries, "alt_ft")->bool_val);

  const auto notify_entries = decode_cbor_map(config_char.last_notified_value.data(),
                                              config_char.last_notified_value.size());
  CHECK(notify_entries.size() == 2);
  CHECK(find_entry(notify_entries, "type")->text_val == "config");
  CHECK(find_entry(notify_entries, "alt_ft")->bool_val);
}

// ---------------------------------------------------------------------------
// notify_config (delta via notify(data,len); READ stays full snapshot)
// ---------------------------------------------------------------------------

TEST_CASE("BLE: notify_config sends delta and keeps READ as full snapshot") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  GoSettings prev = make_default_settings();
  GoSettings cur = prev;
  cur.use_fahrenheit = !prev.use_fahrenheit;

  svc.notify_config(prev, cur);

  // Stored value (READ) refreshed to the full snapshot; notify carried the delta.
  REQUIRE(config_char.set_value_count == 1);
  REQUIRE(config_char.notify_count == 1);

  auto read_entries = decode_cbor_map(config_char.last_value.data(), config_char.last_value.size());
  CHECK(read_entries.size() == 20); // full snapshot, no "type"
  CHECK(find_entry(read_entries, "type") == nullptr);

  auto notify_entries = decode_cbor_map(config_char.last_notified_value.data(),
                                        config_char.last_notified_value.size());
  CHECK(notify_entries.size() == 2); // "type" + "temp_f"
  CHECK(find_entry(notify_entries, "type")->text_val == "config");
  CHECK(find_entry(notify_entries, "temp_f") != nullptr);

  // READ bytes != NOTIFY bytes.
  CHECK(config_char.last_value != config_char.last_notified_value);
}

// ---------------------------------------------------------------------------
// Encoder budget + overflow guards
// ---------------------------------------------------------------------------

TEST_CASE("BLE: max-size config snapshot encodes within the 512-byte ceiling") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  GoSettings s = make_default_settings();
  s.tracking_interval_seconds = 3600;
  s.auto_lock_seconds = TEST_MAX_AUTO_LOCK_SECONDS;
  s.gps_mode = GpsMode::OnWhenTracking;
  s.wifi_enabled = true;
  s.buzzer_enabled = true;
  s.co2_abc_days = CO2_ABC_DAYS_DISABLED;
  s.tvoc_learning_offset = LEARNING_OFFSET_HOURS_MAX;
  s.nox_learning_offset = LEARNING_OFFSET_HOURS_MAX;
  s.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::CustomViaPm25Raw;
  s.corrections.pm25.scaling_factor = 1.08f;
  s.corrections.pm25.intercept = -0.2f;
  s.corrections.pm25.use_epa2021 = true;
  s.corrections.temperature.algorithm = LinearCorrectionAlgorithm::Custom;
  s.corrections.temperature.scaling_factor = 1.01f;
  s.corrections.temperature.intercept = -0.4f;
  s.corrections.humidity.algorithm = LinearCorrectionAlgorithm::Custom;
  s.corrections.humidity.scaling_factor = 0.98f;
  s.corrections.humidity.intercept = 1.5f;

  uint8_t buf[512];
  size_t len = BleServiceTestAccess::encode_config(svc, buf, sizeof(buf), s);
  REQUIRE(len > 0);
  CHECK(len <= 512);
}

TEST_CASE("BLE: encode_config returns 0 on encoder overflow") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  GoSettings s = make_default_settings();

  uint8_t tiny[16]; // deliberately too small for the full snapshot
  size_t len = BleServiceTestAccess::encode_config(svc, tiny, sizeof(tiny), s);
  CHECK(len == 0);
}

TEST_CASE("BLE: status transition delta and cmd_result are within budget") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  uint8_t buf[64];
  size_t len = BleServiceTestAccess::encode_status_transition(
      svc, buf, sizeof(buf), 0xFFFFFFFFu, TrackingState::Recording, TRACKING_DURATION_MAX_MINUTES);
  REQUIRE(len > 0);
  CHECK(len == 46); // Full-width session ID and maximum countdown.
  CHECK(len <= TEST_NOTIFY_BUDGET);

  auto entries = decode_cbor_map(buf, len);
  CHECK(entries.size() == 5);
  CHECK(find_entry(entries, "tracking") != nullptr);
  CHECK(find_entry(entries, "session") != nullptr);
  CHECK(find_entry(entries, "trk")->uint_val == 1);
}

TEST_CASE("BLE: status charging delta is within budget") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  // Worst case: longest charging string ("trickle"), full battery.
  PowerSnapshot power{};
  power.charging_status = BmsChargingState::TrickleCharge;
  power.battery_percentage = 100.0f;
  power.battery_voltage = 4.20f;

  uint8_t buf[256];
  size_t len = BleServiceTestAccess::encode_status_charging(svc, buf, sizeof(buf), power);
  REQUIRE(len > 0);
  CHECK(len <= TEST_NOTIFY_BUDGET);

  auto entries = decode_cbor_map(buf, len);
  CHECK(entries.size() == 3);
  CHECK(find_entry(entries, "charging")->text_val == "trickle");
  CHECK(find_entry(entries, "bat_pct")->uint_val == 100);
  CHECK(find_entry(entries, "bat_v") != nullptr);
}

// ---------------------------------------------------------------------------
// notify_command_result
// ---------------------------------------------------------------------------

TEST_CASE("BLE: notify_command_result success has 3 keys") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_command_result(BleCommand::Co2Calibration, true);

  // Command notifications go out via notify(data,len); the Config stored
  // value (READ snapshot) is never overwritten.
  REQUIRE(config_char.notify_count == 1);
  CHECK(config_char.set_value_count == 0);
  auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                 config_char.last_notified_value.size());
  CHECK(entries.size() == 3);
  CHECK(find_entry(entries, "type")->text_val == "cmd_result");
  CHECK(find_entry(entries, "cmd")->text_val == "co2_cal");
  CHECK(find_entry(entries, "ok")->bool_val == true);
  CHECK(find_entry(entries, "err") == nullptr);
}

TEST_CASE("BLE: notify_command_result failure with error has 4 keys") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_command_result(BleCommand::Co2Calibration, false, "sensor_not_ready");

  auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                 config_char.last_notified_value.size());
  CHECK(entries.size() == 4);
  CHECK(find_entry(entries, "ok")->bool_val == false);
  CHECK(find_entry(entries, "err")->text_val == "sensor_not_ready");
}

TEST_CASE("BLE: notify_command_result failure without error string has 3 keys") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_command_result(BleCommand::ClearData, false);

  auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                 config_char.last_notified_value.size());
  CHECK(entries.size() == 3);
  CHECK(find_entry(entries, "ok")->bool_val == false);
  CHECK(find_entry(entries, "err") == nullptr);
}

TEST_CASE("BLE: notify_command_result encodes start_tracking cmd string") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_command_result(BleCommand::StartTracking, true);

  auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                 config_char.last_notified_value.size());
  CHECK(find_entry(entries, "type")->text_val == "cmd_result");
  CHECK(find_entry(entries, "cmd")->text_val == "start_tracking");
  CHECK(find_entry(entries, "ok")->bool_val == true);
}

TEST_CASE("BLE: notify_command_result encodes stop_tracking cmd string") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_command_result(BleCommand::StopTracking, false, "not_tracking");

  auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                 config_char.last_notified_value.size());
  CHECK(find_entry(entries, "type")->text_val == "cmd_result");
  CHECK(find_entry(entries, "cmd")->text_val == "stop_tracking");
  CHECK(find_entry(entries, "ok")->bool_val == false);
  CHECK(find_entry(entries, "err")->text_val == "not_tracking");
}

// ---------------------------------------------------------------------------
// notify_command_progress
// ---------------------------------------------------------------------------

TEST_CASE("BLE: notify_command_progress sends 2-key CBOR map") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_command_progress(BleCommand::Co2Calibration);

  REQUIRE(config_char.notify_count == 1);
  CHECK(config_char.set_value_count == 0);
  auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                 config_char.last_notified_value.size());
  CHECK(entries.size() == 2);
  CHECK(find_entry(entries, "type")->text_val == "cmd_progress");
  CHECK(find_entry(entries, "cmd")->text_val == "co2_cal");
  CHECK(find_entry(entries, "ok") == nullptr);
  CHECK(find_entry(entries, "err") == nullptr);
}

TEST_CASE("BLE: notify_command_progress encodes clear_data cmd string") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_command_progress(BleCommand::ClearData);

  auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                 config_char.last_notified_value.size());
  CHECK(find_entry(entries, "type")->text_val == "cmd_progress");
  CHECK(find_entry(entries, "cmd")->text_val == "clear_data");
}

TEST_CASE("BLE: notify_command_progress encodes factory_rst cmd string") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_command_progress(BleCommand::FactoryReset);

  auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                 config_char.last_notified_value.size());
  CHECK(find_entry(entries, "type")->text_val == "cmd_progress");
  CHECK(find_entry(entries, "cmd")->text_val == "factory_rst");
}

TEST_CASE("BLE: notify_command_progress is no-op when not connected") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);

  svc.notify_command_progress(BleCommand::Co2Calibration);
  CHECK(config_char.set_value_count == 0);
  CHECK(config_char.notify_count == 0);
}

// ---------------------------------------------------------------------------
// decode_config_write: command round-trip
// ---------------------------------------------------------------------------

static size_t encode_cmd_cbor(uint8_t *buf, size_t sz, const char *cmd_str) {
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sz, 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "cmd");
  cbor_encode_text_stringz(&map, "cmd");
  cbor_encode_text_stringz(&map, cmd_str);
  cbor_encoder_close_container(&enc, &map);
  return cbor_encoder_get_buffer_size(&enc, buf);
}

TEST_CASE("BLE: decode_config_write decodes start_tracking command") {
  uint8_t buf[64];
  size_t len = encode_cmd_cbor(buf, sizeof(buf), "start_tracking");

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Command);
  CHECK(result.cmd == BleCommand::StartTracking);
}

TEST_CASE("BLE: decode_config_write decodes stop_tracking command") {
  uint8_t buf[64];
  size_t len = encode_cmd_cbor(buf, sizeof(buf), "stop_tracking");

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Command);
  CHECK(result.cmd == BleCommand::StopTracking);
}

TEST_CASE("BLE: pause and resume commands decode and acknowledge without schema changes") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);
  for (const auto *command : {"pause_tracking", "resume_tracking"}) {
    uint8_t buf[64];
    const auto len = encode_cmd_cbor(buf, sizeof(buf), command);
    GoSettings settings;
    const auto decoded = BleService::decode_config_write(buf, len, settings);
    REQUIRE(decoded.op == BleConfigOp::Command);
    CHECK(decoded.cmd == (std::string(command) == "pause_tracking" ? BleCommand::PauseTracking
                                                                   : BleCommand::ResumeTracking));
    svc.notify_command_result(decoded.cmd, true);
    const auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                         config_char.last_notified_value.size());
    CHECK(entries.size() == 3);
    REQUIRE(find_entry(entries, "cmd") != nullptr);
    CHECK(find_entry(entries, "cmd")->text_val == command);
  }
}

// ---------------------------------------------------------------------------
// decode_config_write: unknown key detection
// ---------------------------------------------------------------------------

/// Encode a set-config CBOR map with a single key-value pair.
static size_t encode_set_uint(uint8_t *buf, size_t sz, const char *key, uint64_t value) {
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sz, 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, key);
  cbor_encode_uint(&map, value);
  cbor_encoder_close_container(&enc, &map);
  return cbor_encoder_get_buffer_size(&enc, buf);
}

static size_t encode_set_int(uint8_t *buf, size_t sz, const char *key, int64_t value) {
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sz, 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, key);
  cbor_encode_int(&map, value);
  cbor_encoder_close_container(&enc, &map);
  return cbor_encoder_get_buffer_size(&enc, buf);
}

static size_t encode_set_bool(uint8_t *buf, size_t sz, const char *key, bool value) {
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sz, 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, key);
  cbor_encode_boolean(&map, value);
  cbor_encoder_close_container(&enc, &map);
  return cbor_encoder_get_buffer_size(&enc, buf);
}

static size_t encode_set_text(uint8_t *buf, size_t sz, const char *key, const char *value) {
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sz, 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, key);
  cbor_encode_text_stringz(&map, value);
  cbor_encoder_close_container(&enc, &map);
  return cbor_encoder_get_buffer_size(&enc, buf);
}

static size_t encode_set_pm25_correction(uint8_t *buf, size_t sz, uint64_t algorithm, float scale,
                                         float intercept, bool use_epa, uint64_t schema = 1) {
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sz, 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, "pm25_corr");

  CborEncoder correction;
  cbor_encoder_create_map(&map, &correction, 2);
  cbor_encode_text_stringz(&correction, "s");
  cbor_encode_uint(&correction, schema);
  cbor_encode_text_stringz(&correction, "v");
  CborEncoder values;
  cbor_encoder_create_array(&correction, &values, 4);
  cbor_encode_uint(&values, algorithm);
  cbor_encode_float(&values, scale);
  cbor_encode_float(&values, intercept);
  cbor_encode_uint(&values, use_epa ? 1 : 0);
  cbor_encoder_close_container(&correction, &values);
  cbor_encoder_close_container(&map, &correction);
  cbor_encoder_close_container(&enc, &map);
  return cbor_encoder_get_buffer_size(&enc, buf);
}

static size_t encode_set_linear_correction(uint8_t *buf, size_t sz, const char *key,
                                           uint64_t algorithm, float scale, float intercept,
                                           uint64_t schema = 1) {
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sz, 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, key);

  CborEncoder correction;
  cbor_encoder_create_map(&map, &correction, 2);
  cbor_encode_text_stringz(&correction, "s");
  cbor_encode_uint(&correction, schema);
  cbor_encode_text_stringz(&correction, "v");
  CborEncoder values;
  cbor_encoder_create_array(&correction, &values, 3);
  cbor_encode_uint(&values, algorithm);
  cbor_encode_float(&values, scale);
  cbor_encode_float(&values, intercept);
  cbor_encoder_close_container(&correction, &values);
  cbor_encoder_close_container(&map, &correction);
  cbor_encoder_close_container(&enc, &map);
  return cbor_encoder_get_buffer_size(&enc, buf);
}

/// Encode a set-config CBOR map with two key-value pairs (both uint).
static size_t encode_set_two_uints(uint8_t *buf, size_t sz, const char *key1, uint64_t val1,
                                   const char *key2, uint64_t val2) {
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sz, 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 3);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, key1);
  cbor_encode_uint(&map, val1);
  cbor_encode_text_stringz(&map, key2);
  cbor_encode_uint(&map, val2);
  cbor_encoder_close_container(&enc, &map);
  return cbor_encoder_get_buffer_size(&enc, buf);
}

TEST_CASE("BLE: decode_config_write with known key has no unknown keys") {
  uint8_t buf[64];
  size_t len = encode_set_uint(buf, sizeof(buf), "tracking_int", 30);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK(settings.tracking_interval_seconds == 30);
}

TEST_CASE("BLE: pinned chart choices round-trip and notify independently of interval") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  for (int interval : {30, 300}) {
    for (uint64_t choice = 0; choice <= 8; ++choice) {
      CAPTURE(interval, choice);
      GoSettings previous = make_default_settings();
      previous.tracking_interval_seconds = interval;
      previous.pinned_chart = choice == 0 ? Metric::Pm25 : Metric::None;
      GoSettings settings = previous;
      uint8_t buf[64];
      const size_t len = encode_set_uint(buf, sizeof(buf), "pchart", choice);
      const auto result = BleService::decode_config_write(buf, len, settings);
      REQUIRE(result.op == BleConfigOp::Set);
      CHECK(result.recognized_config_key_count == 1);
      CHECK_FALSE(result.has_unknown_keys);
      CHECK_FALSE(result.has_invalid_config_values);
      CHECK(settings.pinned_chart == static_cast<Metric>(choice));
      CHECK(settings.tracking_interval_seconds == interval);

      config_char.reset();
      svc.notify_config(previous, settings);
      REQUIRE(config_char.notify_count == 1);
      const auto snapshot =
          decode_cbor_map(config_char.last_value.data(), config_char.last_value.size());
      REQUIRE(find_entry(snapshot, "pchart") != nullptr);
      CHECK(find_entry(snapshot, "pchart")->uint_val == choice);
      const auto delta = decode_cbor_map(config_char.last_notified_value.data(),
                                         config_char.last_notified_value.size());
      CHECK(delta.size() == 2);
      REQUIRE(find_entry(delta, "type") != nullptr);
      CHECK(find_entry(delta, "type")->text_val == "config");
      REQUIRE(find_entry(delta, "pchart") != nullptr);
      CHECK(find_entry(delta, "pchart")->uint_val == choice);
      CHECK(config_char.last_notified_value.size() <= TEST_NOTIFY_BUDGET);

      config_char.reset();
      svc.notify_config(settings, settings);
      CHECK(config_char.notify_count == 0);
    }
  }
}

TEST_CASE("BLE: LED indicator round-trips and notifies independently of brightness") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  for (auto brightness :
       {LedBrightness::Off, LedBrightness::Dim, LedBrightness::Mid, LedBrightness::Bright}) {
    for (auto indicator : {BackLedIndicator::Aqi, BackLedIndicator::Co2}) {
      CAPTURE(brightness, indicator);
      const char *wire = indicator == BackLedIndicator::Co2 ? "co2" : "aqi";
      auto previous = make_default_settings();
      previous.back_led_brightness = brightness;
      previous.back_led_indicator =
          indicator == BackLedIndicator::Co2 ? BackLedIndicator::Aqi : BackLedIndicator::Co2;
      auto settings = previous;
      uint8_t buf[64];
      const auto len = encode_set_text(buf, sizeof(buf), "bledi", wire);
      const auto result = BleService::decode_config_write(buf, len, settings);
      REQUIRE(result.op == BleConfigOp::Set);
      CHECK(result.recognized_config_key_count == 1);
      CHECK_FALSE(result.has_unknown_keys);
      CHECK_FALSE(result.has_invalid_config_values);
      CHECK(settings.back_led_indicator == indicator);
      CHECK(settings.back_led_brightness == brightness);

      config_char.reset();
      svc.notify_config(previous, settings);
      REQUIRE(config_char.notify_count == 1);
      const auto snapshot =
          decode_cbor_map(config_char.last_value.data(), config_char.last_value.size());
      REQUIRE(find_entry(snapshot, "bledi") != nullptr);
      CHECK(find_entry(snapshot, "bledi")->text_val == wire);
      REQUIRE(find_entry(snapshot, "bled") != nullptr);
      CHECK(find_entry(snapshot, "bled")->uint_val == static_cast<uint64_t>(brightness));
      const auto delta = decode_cbor_map(config_char.last_notified_value.data(),
                                         config_char.last_notified_value.size());
      REQUIRE(delta.size() == 2);
      REQUIRE(find_entry(delta, "type") != nullptr);
      CHECK(find_entry(delta, "type")->text_val == "config");
      REQUIRE(find_entry(delta, "bledi") != nullptr);
      CHECK(find_entry(delta, "bledi")->text_val == wire);
      CHECK(config_char.last_notified_value.size() <= TEST_NOTIFY_BUDGET);

      config_char.reset();
      svc.notify_config(settings, settings);
      CHECK(config_char.notify_count == 0);
    }
  }
}

TEST_CASE("BLE: brightness-only writes preserve the LED indicator") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  auto previous = make_default_settings();
  previous.back_led_indicator = BackLedIndicator::Co2;
  previous.back_led_brightness = LedBrightness::Off;
  auto settings = previous;
  uint8_t buf[64];
  const auto len =
      encode_set_uint(buf, sizeof(buf), "bled", static_cast<uint64_t>(LedBrightness::Bright));
  const auto result = BleService::decode_config_write(buf, len, settings);
  CHECK_FALSE(result.has_invalid_config_values);
  CHECK(settings.back_led_indicator == BackLedIndicator::Co2);
  CHECK(settings.back_led_brightness == LedBrightness::Bright);
  const auto delta_len =
      BleServiceTestAccess::encode_config_delta(svc, buf, sizeof(buf), previous, settings);
  REQUIRE(delta_len > 0);
  const auto delta = decode_cbor_map(buf, delta_len);
  REQUIRE(delta.size() == 2);
  CHECK(find_entry(delta, "bledi") == nullptr);
  REQUIRE(find_entry(delta, "bled") != nullptr);
  CHECK(find_entry(delta, "bled")->uint_val == static_cast<uint64_t>(LedBrightness::Bright));
}

TEST_CASE("BLE: LED indicator rejects invalid text and CBOR types") {
  uint8_t buf[128];
  size_t len = 0;
  SECTION("invalid names") {
    const auto value = GENERATE("", "AQI", "CO2", "pm25-aqi", "off", "co2-extra");
    len = encode_set_text(buf, sizeof(buf), "bledi", value);
  }
  SECTION("integer") { len = encode_set_uint(buf, sizeof(buf), "bledi", 1); }
  SECTION("boolean") { len = encode_set_bool(buf, sizeof(buf), "bledi", true); }
  SECTION("other types and embedded null") {
    CborEncoder encoder;
    CborEncoder map;
    cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
    cbor_encoder_create_map(&encoder, &map, 2);
    cbor_encode_text_stringz(&map, "op");
    cbor_encode_text_stringz(&map, "set");
    cbor_encode_text_stringz(&map, "bledi");
    SECTION("null") { cbor_encode_null(&map); }
    SECTION("float") { cbor_encode_float(&map, 1.0f); }
    SECTION("bytes") { cbor_encode_byte_string(&map, reinterpret_cast<const uint8_t *>("co2"), 3); }
    SECTION("embedded null") { cbor_encode_text_string(&map, "co2\0extra", 9); }
    SECTION("array") {
      CborEncoder array;
      cbor_encoder_create_array(&map, &array, 0);
      cbor_encoder_close_container(&map, &array);
    }
    SECTION("map") {
      CborEncoder nested;
      cbor_encoder_create_map(&map, &nested, 0);
      cbor_encoder_close_container(&map, &nested);
    }
    cbor_encoder_close_container(&encoder, &map);
    len = cbor_encoder_get_buffer_size(&encoder, buf);
  }
  auto settings = make_default_settings();
  settings.back_led_indicator = BackLedIndicator::Aqi;
  const auto original = settings;
  const auto result = BleService::decode_config_write(buf, len, settings);
  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 1);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK(result.has_invalid_config_values);
  CHECK(settings.back_led_indicator == original.back_led_indicator);
  CHECK(settings.back_led_brightness == original.back_led_brightness);
}

TEST_CASE("BLE: LED indicator and brightness count as separate config fields") {
  uint8_t buf[64];
  CborEncoder encoder;
  CborEncoder map;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  cbor_encoder_create_map(&encoder, &map, 3);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, "bledi");
  cbor_encode_text_stringz(&map, "co2");
  cbor_encode_text_stringz(&map, "bled");
  cbor_encode_uint(&map, 1);
  cbor_encoder_close_container(&encoder, &map);
  auto settings = make_default_settings();
  const auto result =
      BleService::decode_config_write(buf, cbor_encoder_get_buffer_size(&encoder, buf), settings);
  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 2);
  CHECK(result.requested_fields == (static_cast<uint32_t>(GoConfigField::BackLedIndicator) |
                                    static_cast<uint32_t>(GoConfigField::BackLedBrightness)));
  CHECK_FALSE(result.has_unknown_keys);
  CHECK_FALSE(result.has_invalid_config_values);
}

TEST_CASE("BLE: pinned chart rejects out-of-range values and incorrect CBOR types") {
  uint8_t buf[64];
  size_t len = 0;
  SECTION("above last metric") { len = encode_set_uint(buf, sizeof(buf), "pchart", 9); }
  SECTION("must not wrap to None") { len = encode_set_uint(buf, sizeof(buf), "pchart", 256); }
  SECTION("maximum uint64") { len = encode_set_uint(buf, sizeof(buf), "pchart", UINT64_MAX); }
  SECTION("negative") { len = encode_set_int(buf, sizeof(buf), "pchart", -1); }
  SECTION("boolean") { len = encode_set_bool(buf, sizeof(buf), "pchart", true); }
  SECTION("text") { len = encode_set_text(buf, sizeof(buf), "pchart", "1"); }
  SECTION("float") {
    CborEncoder encoder;
    CborEncoder map;
    cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
    cbor_encoder_create_map(&encoder, &map, 2);
    cbor_encode_text_stringz(&map, "op");
    cbor_encode_text_stringz(&map, "set");
    cbor_encode_text_stringz(&map, "pchart");
    cbor_encode_float(&map, 1.0f);
    cbor_encoder_close_container(&encoder, &map);
    len = cbor_encoder_get_buffer_size(&encoder, buf);
  }
  GoSettings settings = make_default_settings();
  const GoSettings previous = settings;
  const auto result = BleService::decode_config_write(buf, len, settings);
  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 1);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK(result.has_invalid_config_values);
  CHECK(settings.pinned_chart == previous.pinned_chart);
}

TEST_CASE("BLE: decode_config_write identifies touch LED writes even when unchanged") {
  for (const auto intensity :
       {TouchLedIntensity::Off, TouchLedIntensity::Dim, TouchLedIntensity::Bright}) {
    CAPTURE(intensity);
    uint8_t buf[64];
    GoSettings settings{};
    const size_t len = encode_set_uint(buf, sizeof(buf), "tled", static_cast<uint64_t>(intensity));
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(result.op == BleConfigOp::Set);
    CHECK(result.requested_fields == static_cast<uint32_t>(GoConfigField::TouchLedIntensity));
    CHECK(result.recognized_config_key_count == 1);
    CHECK_FALSE(result.has_invalid_config_values);
    CHECK(settings.touch_led_intensity == intensity);
  }
}

TEST_CASE("BLE: decode_config_write decodes compact device config fields") {
  uint8_t buf[64];
  GoSettings settings;

  SECTION("buzzer") {
    const size_t len = encode_set_bool(buf, sizeof(buf), "buz", true);
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(settings.buzzer_enabled);
    CHECK(result.requested_fields == static_cast<uint32_t>(GoConfigField::BuzzerEnabled));
    CHECK(result.recognized_config_key_count == 1);
    CHECK_FALSE(result.has_invalid_config_values);
  }

  SECTION("altitude unit") {
    const size_t len = encode_set_bool(buf, sizeof(buf), "alt_ft", true);
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(settings.use_feet);
    CHECK(result.recognized_config_key_count == 1);
    CHECK_FALSE(result.has_invalid_config_values);
  }

  SECTION("ABC disabled") {
    const size_t len = encode_set_int(buf, sizeof(buf), "abc", CO2_ABC_DAYS_DISABLED);
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(settings.co2_abc_days == CO2_ABC_DAYS_DISABLED);
    CHECK(result.recognized_config_key_count == 1);
    CHECK_FALSE(result.has_invalid_config_values);
  }

  SECTION("ABC enabled") {
    const size_t len = encode_set_int(buf, sizeof(buf), "abc", CO2_ABC_DAYS_MAX);
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(settings.co2_abc_days == CO2_ABC_DAYS_MAX);
    CHECK(result.recognized_config_key_count == 1);
    CHECK_FALSE(result.has_invalid_config_values);
  }

  SECTION("TVOC learning") {
    const size_t len = encode_set_uint(buf, sizeof(buf), "tlo", LEARNING_OFFSET_HOURS_MIN);
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(settings.tvoc_learning_offset == LEARNING_OFFSET_HOURS_MIN);
    CHECK(result.recognized_config_key_count == 1);
    CHECK_FALSE(result.has_invalid_config_values);
  }

  SECTION("NOx learning") {
    const size_t len = encode_set_uint(buf, sizeof(buf), "nlo", LEARNING_OFFSET_HOURS_MAX);
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(settings.nox_learning_offset == LEARNING_OFFSET_HOURS_MAX);
    CHECK(result.recognized_config_key_count == 1);
    CHECK_FALSE(result.has_invalid_config_values);
  }

  SECTION("GPS mode") {
    const size_t len = encode_set_text(buf, sizeof(buf), "gps_mode", "off");
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(settings.gps_mode == GpsMode::AlwaysOff);
    CHECK(result.recognized_config_key_count == 1);
    CHECK_FALSE(result.has_invalid_config_values);
  }
}

TEST_CASE("BLE: decode_config_write rejects invalid requested config values") {
  uint8_t buf[64];
  GoSettings settings;
  const GoSettings original = settings;
  size_t len = 0;

  SECTION("measurement interval") {
    len = encode_set_uint(buf, sizeof(buf), "tracking_int", TRACKING_INTERVAL_SECONDS_MIN - 1);
  }
  SECTION("GPS mode") { len = encode_set_text(buf, sizeof(buf), "gps_mode", "sometimes"); }
  SECTION("retired Always On") { len = encode_set_text(buf, sizeof(buf), "gps_mode", "always"); }
  SECTION("back LED") {
    len =
        encode_set_uint(buf, sizeof(buf), "bled", static_cast<uint64_t>(LedBrightness::Bright) + 1);
  }
  SECTION("touch LED") {
    len = encode_set_uint(buf, sizeof(buf), "tled",
                          static_cast<uint64_t>(TouchLedIntensity::Bright) + 1);
  }
  SECTION("buzzer type") { len = encode_set_uint(buf, sizeof(buf), "buz", 1); }
  SECTION("ABC days") { len = encode_set_int(buf, sizeof(buf), "abc", CO2_ABC_DAYS_MIN - 1); }
  SECTION("TVOC learning") {
    len = encode_set_uint(buf, sizeof(buf), "tlo", LEARNING_OFFSET_HOURS_MIN - 1);
  }
  SECTION("NOx learning") {
    len = encode_set_uint(buf, sizeof(buf), "nlo", LEARNING_OFFSET_HOURS_MAX + 1);
  }

  const auto result = BleService::decode_config_write(buf, len, settings);
  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 1);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK(result.has_invalid_config_values);
  CHECK(settings.tracking_interval_seconds == original.tracking_interval_seconds);
  CHECK(settings.gps_mode == original.gps_mode);
  CHECK(settings.back_led_brightness == original.back_led_brightness);
  CHECK(settings.touch_led_intensity == original.touch_led_intensity);
  CHECK(settings.buzzer_enabled == original.buzzer_enabled);
  CHECK(settings.co2_abc_days == original.co2_abc_days);
  CHECK(settings.tvoc_learning_offset == original.tvoc_learning_offset);
  CHECK(settings.nox_learning_offset == original.nox_learning_offset);
}

TEST_CASE("BLE: decode_config_write ignores the retired PM25 EPA flag") {
  uint8_t buf[192];
  size_t len = encode_set_pm25_correction(buf, sizeof(buf), 2, 1.08f, -0.2f, true);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 1);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK_FALSE(result.has_invalid_config_values);
  CHECK(settings.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw);
  CHECK(settings.corrections.pm25.scaling_factor == Catch::Approx(1.08f));
  CHECK(settings.corrections.pm25.intercept == Catch::Approx(-0.2f));
  CHECK_FALSE(settings.corrections.pm25.use_epa2021);
}

TEST_CASE("BLE: decode_config_write rejects EPA without changing PM calibration") {
  uint8_t buf[192];
  const size_t len = encode_set_pm25_correction(buf, sizeof(buf), 1, 1.0f, 0.0f, false);
  GoSettings settings;
  settings.corrections.pm25 = {Pm25CorrectionAlgorithm::FactoryCalibration, 1.2f, -0.4f, false};
  const GoSettings original = settings;

  const auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 1);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK(result.has_invalid_config_values);
  CHECK(settings.corrections.pm25.algorithm == original.corrections.pm25.algorithm);
  CHECK(settings.corrections.pm25.scaling_factor == original.corrections.pm25.scaling_factor);
  CHECK(settings.corrections.pm25.intercept == original.corrections.pm25.intercept);
  CHECK(settings.corrections.pm25.use_epa2021 == original.corrections.pm25.use_epa2021);
}

TEST_CASE("BLE: decode_config_write decodes linear correction group") {
  uint8_t buf[160];
  size_t len = encode_set_linear_correction(buf, sizeof(buf), "temp_corr", 1, 1.01f, -0.4f);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 1);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK_FALSE(result.has_invalid_config_values);
  CHECK(settings.corrections.temperature.algorithm == LinearCorrectionAlgorithm::Custom);
  CHECK(settings.corrections.temperature.scaling_factor == Catch::Approx(1.01f));
  CHECK(settings.corrections.temperature.intercept == Catch::Approx(-0.4f));
}

TEST_CASE("BLE: decode_config_write rejects invalid correction values") {
  uint8_t buf[160];
  size_t len = encode_set_linear_correction(buf, sizeof(buf), "temp_corr", 99, 1.0f, 0.0f);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK(result.has_invalid_config_values);
  CHECK(settings.corrections.temperature.algorithm == LinearCorrectionAlgorithm::None);
}

TEST_CASE("BLE: decode_config_write rejects unsupported correction schema") {
  uint8_t buf[160];
  size_t len = encode_set_linear_correction(buf, sizeof(buf), "temp_corr", 1, 1.0f, 0.0f, 2);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK(result.has_invalid_config_values);
  CHECK(settings.corrections.temperature.algorithm == LinearCorrectionAlgorithm::None);
}

TEST_CASE("BLE: decode_config_write with deprecated key has no unknown keys") {
  uint8_t buf[64];
  size_t len = encode_set_uint(buf, sizeof(buf), "pm_int", 30);

  GoSettings settings;
  settings.tracking_interval_seconds = 10;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK(settings.tracking_interval_seconds == 10); // unchanged
}

TEST_CASE("BLE: decode_config_write treats removed dev_name as unknown") {
  uint8_t buf[64];
  size_t len = encode_set_text(buf, sizeof(buf), "dev_name", "test-device");

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.has_unknown_keys);
}

TEST_CASE("BLE: decode_config_write with mixed known and unknown keys sets has_unknown_keys") {
  uint8_t buf[128];
  size_t len = encode_set_two_uints(buf, sizeof(buf), "tracking_int", 30, "bad_key", 42);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.has_unknown_keys);
}

// ---------------------------------------------------------------------------
// decode_config_write: single-field "set" enforcement
// ---------------------------------------------------------------------------

TEST_CASE("BLE: decode_config_write counts a single recognized config key") {
  uint8_t buf[64];
  size_t len = encode_set_uint(buf, sizeof(buf), "tracking_int", 30);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 1);
  CHECK_FALSE(result.has_unknown_keys);
}

TEST_CASE("BLE: decode_config_write counts duplicate config-key occurrences") {
  uint8_t buf[128];
  size_t len = encode_set_two_uints(buf, sizeof(buf), "tracking_int", 30, "tracking_int", 40);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 2);
}

TEST_CASE("BLE: deprecated keys do not count toward recognized config keys") {
  uint8_t buf[64];
  size_t len = encode_set_uint(buf, sizeof(buf), "pm_int", 30);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.recognized_config_key_count == 0);
  CHECK_FALSE(result.has_unknown_keys);
}

TEST_CASE("BLE: aiding key under op:set is flagged as unknown config key") {
  uint8_t buf[64];
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sizeof(buf), 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, "lat");
  cbor_encode_double(&map, 47.376887);
  cbor_encoder_close_container(&enc, &map);
  size_t len = cbor_encoder_get_buffer_size(&enc, buf);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Set);
  CHECK(result.has_unknown_keys); // aiding key meaningless under "set"
  CHECK(result.recognized_config_key_count == 0);
}

// ---------------------------------------------------------------------------
// decode_config_write: set_aiding command
// ---------------------------------------------------------------------------

/// Encode a set_aiding command with all aiding fields as CBOR.
static size_t encode_set_aiding_full(uint8_t *buf, size_t sz, double lat, double lon, float alt,
                                     float pos_acc, uint64_t epoch, uint32_t time_acc) {
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sz, 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 8);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "cmd");
  cbor_encode_text_stringz(&map, "cmd");
  cbor_encode_text_stringz(&map, "set_aiding");
  cbor_encode_text_stringz(&map, "lat");
  cbor_encode_double(&map, lat);
  cbor_encode_text_stringz(&map, "lon");
  cbor_encode_double(&map, lon);
  cbor_encode_text_stringz(&map, "alt");
  cbor_encode_float(&map, alt);
  cbor_encode_text_stringz(&map, "pos_acc");
  cbor_encode_float(&map, pos_acc);
  cbor_encode_text_stringz(&map, "epoch");
  cbor_encode_uint(&map, epoch);
  cbor_encode_text_stringz(&map, "time_acc");
  cbor_encode_uint(&map, time_acc);
  cbor_encoder_close_container(&enc, &map);
  return cbor_encoder_get_buffer_size(&enc, buf);
}

TEST_CASE("BLE: decode_config_write decodes set_aiding command with all fields") {
  uint8_t buf[128];
  size_t len = encode_set_aiding_full(buf, sizeof(buf), 47.376887, 8.541694, 408.0f, 50.0f,
                                      1711234567, 2000);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Command);
  CHECK(result.cmd == BleCommand::SetAiding);
  CHECK_FALSE(result.has_unknown_keys);
  CHECK(result.aiding.latitude == 47.376887);
  CHECK(result.aiding.longitude == 8.541694);
  CHECK(result.aiding.altitude_m == 408.0f);
  CHECK(result.aiding.pos_acc_m == 50.0f);
  CHECK(result.aiding.epoch_s == 1711234567);
  CHECK(result.aiding.time_acc_ms == 2000);
}

TEST_CASE("BLE: decode_config_write decodes set_aiding with position only") {
  uint8_t buf[128];
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sizeof(buf), 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 4);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "cmd");
  cbor_encode_text_stringz(&map, "cmd");
  cbor_encode_text_stringz(&map, "set_aiding");
  cbor_encode_text_stringz(&map, "lat");
  cbor_encode_double(&map, 47.376887);
  cbor_encode_text_stringz(&map, "lon");
  cbor_encode_double(&map, 8.541694);
  cbor_encoder_close_container(&enc, &map);
  size_t len = cbor_encoder_get_buffer_size(&enc, buf);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Command);
  CHECK(result.cmd == BleCommand::SetAiding);
  CHECK(result.aiding.latitude == 47.376887);
  CHECK(result.aiding.longitude == 8.541694);
  // Unset fields remain at default sentinels
  CHECK(result.aiding.epoch_s == 0);
  CHECK(result.aiding.altitude_m == GPS_ALTITUDE_INVALID);
}

TEST_CASE("BLE: decode_config_write decodes set_aiding with time only") {
  uint8_t buf[128];
  CborEncoder enc;
  cbor_encoder_init(&enc, buf, sizeof(buf), 0);
  CborEncoder map;
  cbor_encoder_create_map(&enc, &map, 4);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "cmd");
  cbor_encode_text_stringz(&map, "cmd");
  cbor_encode_text_stringz(&map, "set_aiding");
  cbor_encode_text_stringz(&map, "epoch");
  cbor_encode_uint(&map, 1711234567);
  cbor_encode_text_stringz(&map, "time_acc");
  cbor_encode_uint(&map, 2000);
  cbor_encoder_close_container(&enc, &map);
  size_t len = cbor_encoder_get_buffer_size(&enc, buf);

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Command);
  CHECK(result.cmd == BleCommand::SetAiding);
  CHECK(result.aiding.epoch_s == 1711234567);
  CHECK(result.aiding.time_acc_ms == 2000);
  // Position fields remain at invalid sentinels
  CHECK(result.aiding.latitude == GPS_LATITUDE_INVALID);
  CHECK(result.aiding.longitude == GPS_LONGITUDE_INVALID);
}

// ---------------------------------------------------------------------------
// Wire format: RoutePointWire
// ---------------------------------------------------------------------------

TEST_CASE("BLE: route_point_to_wire produces 56 bytes with all valid fields") {
  RoutePoint point{};
  point.timestamp = 1711234567;
  point.gps.position.latitude = 47.376887;
  point.gps.position.longitude = 8.541694;
  point.gps.altitude_m = 408.0f;
  point.gps.fix.fix_type = GpsFixType::Fix3D;
  point.sensors.temp_hum_a.temperature = 23.5f;
  point.sensors.temp_hum_a.humidity = 45.2f;
  point.sensors.pm_a.pm_01 = 5.0f;
  point.sensors.pm_a.pm_25 = 8.3f;
  point.sensors.pm_a.pm_10 = 12.1f;
  point.sensors.co2.co2 = 450;
  point.sensors.tvoc_nox.tvoc_index = 120;
  point.sensors.tvoc_nox.nox_index = 5;
  point.sensors.pressure.pressure = 1013.2f;
  point.battery_percentage = 72.0f;

  uint8_t wire[56];
  BleServiceTestAccess::route_point_to_wire(point, wire);

  // Verify timestamp at offset 0 (uint32_le)
  uint32_t ts;
  memcpy(&ts, wire, sizeof(ts));
  CHECK(ts == 1711234567);

  // Verify latitude at offset 4 (float64_le)
  double lat;
  memcpy(&lat, wire + 4, sizeof(lat));
  CHECK_THAT(lat, Catch::Matchers::WithinAbs(47.376887, 0.0001));

  // Verify longitude at offset 12 (float64_le)
  double lon;
  memcpy(&lon, wire + 12, sizeof(lon));
  CHECK_THAT(lon, Catch::Matchers::WithinAbs(8.541694, 0.0001));

  // Verify altitude at offset 20 (float32_le)
  float alt;
  memcpy(&alt, wire + 20, sizeof(alt));
  CHECK_THAT(static_cast<double>(alt), Catch::Matchers::WithinAbs(408.0, 0.1));

  // Verify gps_fix at offset 24 (uint8)
  CHECK(wire[24] == 3);

  // Verify temperature at offset 25 (float32_le)
  float temp;
  memcpy(&temp, wire + 25, sizeof(temp));
  CHECK_THAT(static_cast<double>(temp), Catch::Matchers::WithinAbs(23.5, 0.1));

  // Verify co2 at offset 45 (int16_le)
  int16_t co2;
  memcpy(&co2, wire + 45, sizeof(co2));
  CHECK(co2 == 450);

  // Verify pressure at offset 51 (float32_le)
  float pres;
  memcpy(&pres, wire + 51, sizeof(pres));
  CHECK_THAT(static_cast<double>(pres), Catch::Matchers::WithinAbs(1013.2, 0.1));

  // Verify battery_percentage at offset 55 (uint8)
  CHECK(wire[55] == 72);
}

TEST_CASE("BLE: route_point_to_wire uses sentinels for invalid fields") {
  RoutePoint point{};
  point.timestamp = 100;
  // GPS invalid (defaults)
  point.sensors.temp_hum_a.temperature = MeasuresInvalid::TEMPERATURE;
  point.sensors.temp_hum_a.humidity = MeasuresInvalid::HUMIDITY;
  point.sensors.pm_a.pm_01 = MeasuresInvalid::PM;
  point.sensors.pm_a.pm_25 = MeasuresInvalid::PM;
  point.sensors.pm_a.pm_10 = MeasuresInvalid::PM;
  point.sensors.co2.co2 = MeasuresInvalid::CO2;
  point.sensors.tvoc_nox.tvoc_index = MeasuresInvalid::TVOC;
  point.sensors.tvoc_nox.nox_index = MeasuresInvalid::NOX;
  point.sensors.pressure.pressure = MeasuresInvalid::PRESSURE;
  // battery_percentage left at default -1.0f (invalid)

  uint8_t wire[56];
  BleServiceTestAccess::route_point_to_wire(point, wire);

  // Latitude should be GPS_LATITUDE_INVALID (91.0)
  double lat;
  memcpy(&lat, wire + 4, sizeof(lat));
  CHECK_THAT(lat, Catch::Matchers::WithinAbs(91.0, 0.001));

  // Longitude should be GPS_LONGITUDE_INVALID (181.0)
  double lon;
  memcpy(&lon, wire + 12, sizeof(lon));
  CHECK_THAT(lon, Catch::Matchers::WithinAbs(181.0, 0.001));

  // Altitude should be GPS_ALTITUDE_INVALID (-10000.0)
  float alt;
  memcpy(&alt, wire + 20, sizeof(alt));
  CHECK_THAT(static_cast<double>(alt), Catch::Matchers::WithinAbs(-10000.0, 0.1));

  // CO2 should be -1
  int16_t co2;
  memcpy(&co2, wire + 45, sizeof(co2));
  CHECK(co2 == -1);

  // TVOC should be -1
  int16_t tvoc;
  memcpy(&tvoc, wire + 47, sizeof(tvoc));
  CHECK(tvoc == -1);

  // NOx should be -1
  int16_t nox;
  memcpy(&nox, wire + 49, sizeof(nox));
  CHECK(nox == -1);

  // Battery percentage should be 255 (invalid sentinel)
  CHECK(wire[55] == 255);
}

// ---------------------------------------------------------------------------
// String mapping
// ---------------------------------------------------------------------------

TEST_CASE("BLE: charging_state_to_str maps all values") {
  CHECK(std::string(BleServiceTestAccess::charging_state_to_str(BmsChargingState::Unknown)) ==
        "unknown");
  CHECK(std::string(BleServiceTestAccess::charging_state_to_str(BmsChargingState::NotCharging)) ==
        "none");
  CHECK(std::string(BleServiceTestAccess::charging_state_to_str(BmsChargingState::TrickleCharge)) ==
        "trickle");
  CHECK(std::string(BleServiceTestAccess::charging_state_to_str(BmsChargingState::PreCharge)) ==
        "pre");
  CHECK(std::string(BleServiceTestAccess::charging_state_to_str(BmsChargingState::FastCharge)) ==
        "fast");
  CHECK(std::string(BleServiceTestAccess::charging_state_to_str(BmsChargingState::TaperCharge)) ==
        "taper");
  CHECK(std::string(BleServiceTestAccess::charging_state_to_str(
            BmsChargingState::TopOffTimerActiveCharging)) == "topoff");
  CHECK(std::string(BleServiceTestAccess::charging_state_to_str(
            BmsChargingState::ChargeTerminationDone)) == "done");
}

TEST_CASE("BLE: gps_mode_to_str maps all values") {
  CHECK(std::string(BleServiceTestAccess::gps_mode_to_str(GpsMode::AlwaysOff)) == "off");
  CHECK(std::string(BleServiceTestAccess::gps_mode_to_str(GpsMode::OnWhenTracking)) == "tracking");
}

TEST_CASE("BLE: notify_measures sets value but skips notify when not connected") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic measures_char;
  BleServiceTestAccess::set_measures_char(svc, &measures_char);
  // Not connected (default)

  svc.notify_measures(make_valid_measures(), make_valid_gps(), 100);
  CHECK(measures_char.set_value_count == 1);
  CHECK(measures_char.notify_count == 0);
  CHECK(!measures_char.last_value.empty());
}

TEST_CASE("BLE: notify_measures encodes and notifies when connected") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic measures_char;
  BleServiceTestAccess::set_measures_char(svc, &measures_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_measures(make_valid_measures(), make_valid_gps(), 100);
  CHECK(measures_char.set_value_count == 1);
  CHECK(measures_char.notify_count == 1);
  CHECK(!measures_char.last_value.empty());
}

TEST_CASE("BLE: update_status is no-op when char is null") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  // _status_char is nullptr by default

  // Should not crash
  svc.update_status(make_valid_power(), make_valid_gps(), 0, TrackingState::Idle,
                    TRACKING_TIME_INVALID_S);
}

TEST_CASE("BLE: update_status sets value but does not notify") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic status_char;
  BleServiceTestAccess::set_status_char(svc, &status_char);

  // Confirm update_status() does not invoke notify(), even when connected
  // — it is the steady-state set-value-only path.
  BleServiceTestAccess::set_connected(svc, true);

  svc.update_status(make_valid_power(), make_valid_gps(), 10042, TrackingState::Recording,
                    TRACKING_DURATION_MAX_MINUTES);
  CHECK(status_char.set_value_count == 1);
  CHECK(status_char.notify_count == 0);
}

TEST_CASE("BLE: Status Read and tracking notifications report the enum alongside legacy fields") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic status_char;
  BleServiceTestAccess::set_status_char(svc, &status_char);
  BleServiceTestAccess::set_connected(svc, true);
  struct Case {
    TrackingState state;
    uint64_t wire_state;
    bool tracking;
    uint32_t session;
    uint32_t remaining_minutes;
  };
  const Case cases[] = {{TrackingState::Idle, 0, false, 0, TRACKING_TIME_INVALID_S},
                        {TrackingState::Recording, 1, true, 99999, TRACKING_TIME_INVALID_S},
                        {TrackingState::Recording, 1, true, 99999, 1440},
                        {TrackingState::Paused, 2, true, 99999, 1}};
  for (const auto &c : cases) {
    svc.notify_tracking_status(make_valid_power(), make_valid_gps(), c.session, c.state,
                               c.remaining_minutes);
    const auto read = decode_cbor_map(status_char.last_value.data(), status_char.last_value.size());
    const auto notify = decode_cbor_map(status_char.last_notified_value.data(),
                                        status_char.last_notified_value.size());
    REQUIRE(read.size() == 12);
    REQUIRE(notify.size() == 5);
    for (const auto &entries : {read, notify}) {
      REQUIRE(find_entry(entries, "trk") != nullptr);
      REQUIRE(find_entry(entries, "tracking") != nullptr);
      REQUIRE(find_entry(entries, "session") != nullptr);
      CHECK(find_entry(entries, "trk")->type == CborIntegerType);
      CHECK(find_entry(entries, "trk")->uint_val == c.wire_state);
      CHECK(find_entry(entries, "tracking")->type == CborBooleanType);
      CHECK(find_entry(entries, "tracking")->bool_val == c.tracking);
      CHECK(find_entry(entries, "session")->uint_val == c.session);
      const auto *remaining = find_entry(entries, "rem_min");
      REQUIRE(remaining != nullptr);
      if (c.remaining_minutes == TRACKING_TIME_INVALID_S) {
        CHECK(remaining->type == CborNullType);
      } else {
        CHECK(remaining->type == CborIntegerType);
        CHECK(remaining->uint_val == c.remaining_minutes);
      }
      CHECK(find_entry(entries, "paused") == nullptr);
    }
  }
  CHECK(status_char.notify_count == 4);
}

TEST_CASE("BLE: notify_tracking_status sends tracking delta and stores full snapshot") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic status_char;
  BleServiceTestAccess::set_status_char(svc, &status_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_tracking_status(make_valid_power(), make_valid_gps(), 10042, TrackingState::Recording,
                             TRACKING_DURATION_MAX_MINUTES);
  CHECK(status_char.set_value_count == 1);
  CHECK(status_char.notify_count == 1);

  // Stored value (READ) is the full Status snapshot.
  auto read_entries = decode_cbor_map(status_char.last_value.data(), status_char.last_value.size());
  CHECK(read_entries.size() == 12);
  CHECK(find_entry(read_entries, "type") == nullptr);

  // NOTIFY carries the tracking fields.
  auto notify_entries = decode_cbor_map(status_char.last_notified_value.data(),
                                        status_char.last_notified_value.size());
  CHECK(notify_entries.size() == 5);
  CHECK(find_entry(notify_entries, "tracking")->bool_val == true);
  CHECK(find_entry(notify_entries, "session")->uint_val == 10042);
  CHECK(find_entry(notify_entries, "trk")->uint_val == 1);
}

TEST_CASE("BLE: notify_tracking_status sets value but skips notify when not connected") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic status_char;
  BleServiceTestAccess::set_status_char(svc, &status_char);

  // Disconnected (default): value still updated for the next Read.
  svc.notify_tracking_status(make_valid_power(), make_valid_gps(), 0, TrackingState::Idle,
                             TRACKING_TIME_INVALID_S);
  CHECK(status_char.set_value_count == 1);
  CHECK(status_char.notify_count == 0);
}

TEST_CASE("BLE: notify_tracking_status is no-op when char is null") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  // _status_char is nullptr by default — must not crash.
  svc.notify_tracking_status(make_valid_power(), make_valid_gps(), 0, TrackingState::Idle,
                             TRACKING_TIME_INVALID_S);
}

TEST_CASE("BLE: notify_charging_status sends power delta and stores full snapshot") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic status_char;
  BleServiceTestAccess::set_status_char(svc, &status_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_charging_status(make_valid_power(), make_valid_gps(), 10042, TrackingState::Paused,
                             12);
  CHECK(status_char.set_value_count == 1);
  CHECK(status_char.notify_count == 1);

  // Stored value (READ) is the full Status snapshot, no discriminator.
  auto read_entries = decode_cbor_map(status_char.last_value.data(), status_char.last_value.size());
  CHECK(read_entries.size() == 12);
  CHECK(find_entry(read_entries, "tracking")->bool_val == true);
  CHECK(find_entry(read_entries, "session")->uint_val == 10042);
  CHECK(find_entry(read_entries, "trk")->uint_val == 2);
  REQUIRE(find_entry(read_entries, "rem_min") != nullptr);
  CHECK(find_entry(read_entries, "rem_min")->uint_val == 12);
  CHECK(find_entry(read_entries, "type") == nullptr);

  // NOTIFY carries only the {charging, bat_pct, bat_v} power delta — keys
  // disjoint from the tracking transition delta, no "type" discriminator.
  auto notify_entries = decode_cbor_map(status_char.last_notified_value.data(),
                                        status_char.last_notified_value.size());
  CHECK(notify_entries.size() == 3);
  CHECK(find_entry(notify_entries, "charging") != nullptr);
  CHECK(find_entry(notify_entries, "bat_pct") != nullptr);
  CHECK(find_entry(notify_entries, "bat_v") != nullptr);
  CHECK(find_entry(notify_entries, "type") == nullptr);
  CHECK(find_entry(notify_entries, "tracking") == nullptr);
  CHECK(find_entry(notify_entries, "session") == nullptr);
}

TEST_CASE("BLE: notify_charging_status sets value but skips notify when not connected") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic status_char;
  BleServiceTestAccess::set_status_char(svc, &status_char);

  // Disconnected (default): snapshot still refreshed for the next Read.
  svc.notify_charging_status(make_valid_power(), make_valid_gps(), 0, TrackingState::Idle,
                             TRACKING_TIME_INVALID_S);
  CHECK(status_char.set_value_count == 1);
  CHECK(status_char.notify_count == 0);
}

TEST_CASE("BLE: notify_charging_status is no-op when char is null") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  // _status_char is nullptr by default — must not crash.
  svc.notify_charging_status(make_valid_power(), make_valid_gps(), 0, TrackingState::Idle,
                             TRACKING_TIME_INVALID_S);
}

TEST_CASE("BLE: encode_status_charging overflows on undersized buffer") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  uint8_t tiny[4];
  size_t len =
      BleServiceTestAccess::encode_status_charging(svc, tiny, sizeof(tiny), make_valid_power());
  CHECK(len == 0);
}

TEST_CASE("BLE: notify_disconnect sends a 1-key {disc} delta without touching the READ value") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic status_char;
  BleServiceTestAccess::set_status_char(svc, &status_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_disconnect(BleDiscReason::IdleTimeout);

  // NOTIFY-only: the stored READ value is never written.
  CHECK(status_char.set_value_count == 0);
  CHECK(status_char.notify_count == 1);

  auto entries = decode_cbor_map(status_char.last_notified_value.data(),
                                 status_char.last_notified_value.size());
  CHECK(entries.size() == 1);
  CHECK(find_entry(entries, "disc")->text_val == "idle_timeout");
}

TEST_CASE("BLE: notify_disconnect skips notify when not connected") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic status_char;
  BleServiceTestAccess::set_status_char(svc, &status_char);

  svc.notify_disconnect(BleDiscReason::Overheat);
  CHECK(status_char.set_value_count == 0);
  CHECK(status_char.notify_count == 0);
}

TEST_CASE("BLE: notify_disconnect is no-op when char is null") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  BleServiceTestAccess::set_connected(svc, true);
  // _status_char is nullptr by default — must not crash.
  svc.notify_disconnect(BleDiscReason::User);
}

TEST_CASE("BLE: disc delta is within budget for every reason") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  for (auto reason :
       {BleDiscReason::Overheat, BleDiscReason::LowBatt, BleDiscReason::User,
        BleDiscReason::OpStationary, BleDiscReason::OpOffline, BleDiscReason::IdleTimeout}) {
    uint8_t buf[256];
    size_t len = BleServiceTestAccess::encode_status_disc(svc, buf, sizeof(buf), reason);
    REQUIRE(len > 0);
    CHECK(len <= TEST_NOTIFY_BUDGET);

    auto entries = decode_cbor_map(buf, len);
    CHECK(entries.size() == 1);
    CHECK(find_entry(entries, "disc")->text_val ==
          std::string(BleServiceTestAccess::disc_reason_to_str(reason)));
  }
}

TEST_CASE("BLE: encode_status_disc overflows on undersized buffer") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);

  uint8_t tiny[4];
  size_t len = BleServiceTestAccess::encode_status_disc(svc, tiny, sizeof(tiny),
                                                        BleDiscReason::OpStationary);
  CHECK(len == 0);
}

TEST_CASE("BLE: update_config sets value but does not notify") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);

  svc.update_config(make_default_settings());
  CHECK(config_char.set_value_count == 1);
  CHECK(config_char.notify_count == 0);
}

TEST_CASE("BLE: notify_config refreshes snapshot but skips notify when not connected") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);

  GoSettings prev = make_default_settings();
  GoSettings cur = prev;
  cur.use_fahrenheit = !prev.use_fahrenheit;

  svc.notify_config(prev, cur);
  // Stored snapshot is refreshed via internal update_config() even when
  // disconnected; no notification is sent.
  CHECK(config_char.set_value_count == 1);
  CHECK(config_char.notify_count == 0);
}

TEST_CASE("BLE: notify_command_result is no-op when not connected") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);

  svc.notify_command_result(BleCommand::Unknown, true);
  CHECK(config_char.set_value_count == 0);
}

// ---------------------------------------------------------------------------
// Connection lifecycle
// ---------------------------------------------------------------------------

TEST_CASE("BLE: advertising uses the Go interval before first start and after reconnect") {
  constexpr uint32_t expected_interval_us = 500000;
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  MockBleServer server;
  BleService svc(nullptr, storage, server);

  REQUIRE(svc.start_advertising());
  CHECK(svc.is_initialized());
  REQUIRE(server.started_intervals_us.size() == 1);
  CHECK(server.started_intervals_us[0] == expected_interval_us);

  // Repeated setup must not configure an interval while advertising is active.
  REQUIRE(svc.start_advertising());
  CHECK(server.set_advertising_interval_count == 1);
  CHECK(server.start_advertising_count == 1);

  BleServiceTestAccess::on_connect(svc, 1);
  BleServiceTestAccess::on_disconnect(svc, 1, 0);
  REQUIRE(server.started_intervals_us.size() == 2);
  CHECK(server.started_intervals_us[1] == expected_interval_us);
  CHECK(server.set_advertising_interval_count == 1);

  svc.deinit();
  CHECK_FALSE(svc.is_initialized());
  CHECK(server.advertising_interval_us == 0);
  REQUIRE(svc.start_advertising());
  CHECK(server.set_advertising_interval_count == 2);
  CHECK(server.started_intervals_us.back() == expected_interval_us);
}

TEST_CASE("BLE: interval configuration failure defers teardown to the owner") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  MockBleServer server;
  BleService svc(nullptr, storage, server);
  server.set_advertising_interval_result = false;

  CHECK_FALSE(svc.start_advertising());
  CHECK_FALSE(svc.is_initialized());
  CHECK(server.start_advertising_count == 0);
  CHECK(server.deinit_count == 0); // Companion GATT services must detach first.
}

TEST_CASE("BLE: advertising start failure defers teardown to the owner") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  MockBleServer server;
  BleService svc(nullptr, storage, server);
  server.start_advertising_result = false;

  CHECK_FALSE(svc.start_advertising());
  CHECK_FALSE(svc.is_initialized());
  CHECK(server.set_advertising_interval_count == 1);
  CHECK(server.start_advertising_count == 1);
  CHECK(server.deinit_count == 0); // Companion GATT services must detach first.
}

TEST_CASE("BLE: on_connect sets connected and stops advertising") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleServer server;
  BleServiceTestAccess::set_server(svc, &server);

  CHECK(svc.is_connected() == false);
  BleServiceTestAccess::on_connect(svc, 1);
  CHECK(svc.is_connected() == true);
  // Link starts unauthenticated until the peer pairs.
  CHECK(svc.is_authenticated() == false);
  CHECK(server.stop_advertising_count == 1);
}

TEST_CASE("BLE: is_authenticated tracks live peer state while connected") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleServer server;
  BleServiceTestAccess::set_server(svc, &server);

  // Not connected: never authenticated regardless of peer state.
  server.peer_authenticated = true;
  CHECK(svc.is_authenticated() == false);

  // Connected + authenticated peer → usable link.
  BleServiceTestAccess::on_connect(svc, 1);
  CHECK(svc.is_authenticated() == true);

  // Peer auth dropping reflects immediately — no stale cached flag.
  server.peer_authenticated = false;
  CHECK(svc.is_authenticated() == false);
}

TEST_CASE("BLE: on_disconnect clears state and restarts advertising") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleServer server;
  BleServiceTestAccess::set_server(svc, &server);
  BleServiceTestAccess::set_connected(svc, true);
  server.peer_authenticated = true;
  BleServiceTestAccess::set_export_active(svc, true);
  BleServiceTestAccess::set_export_session_id(svc, 10042);

  BleServiceTestAccess::on_disconnect(svc, 1, 0);
  CHECK(svc.is_connected() == false);
  CHECK(svc.is_authenticated() == false);
  CHECK(BleServiceTestAccess::export_active(svc) == false);
  svc.handle_history_end(); // Application-task disconnect cleanup.
  CHECK(BleServiceTestAccess::export_session_id(svc) == 0);
  CHECK(server.start_advertising_count == 1);
}

TEST_CASE("BLE: delete_all_bonds proxies to server") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleServer server;
  BleServiceTestAccess::set_server(svc, &server);

  CHECK(svc.delete_all_bonds());
  CHECK(server.delete_all_bonds_count == 1);
}

// ---------------------------------------------------------------------------
// History download
// ---------------------------------------------------------------------------

TEST_CASE("BLE: handle_history_list is no-op when char is null") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  // _history_char is nullptr — should not crash
  svc.handle_history_list();
}

TEST_CASE("BLE: handle_history_list sends session list with pagination fields") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 150, 1737000000}, {10002, 300, 1737100000}};

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_list();

  // 2 sessions fit in a single page
  REQUIRE(history_char.set_value_count == 1);
  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);

  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "sessions");
  CHECK(find_entry(entries, "pg")->uint_val == 1);
  CHECK(find_entry(entries, "tpg")->uint_val == 1);
  CHECK(find_entry(entries, "cnt")->uint_val == 2);
}

TEST_CASE("BLE: handle_history_list empty list sends one page with count zero") {
  storage_spy::reset();
  storage_spy::sessions.clear();

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_list();

  REQUIRE(history_char.set_value_count == 1);
  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);

  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "sessions");
  CHECK(find_entry(entries, "pg")->uint_val == 1);
  CHECK(find_entry(entries, "tpg")->uint_val == 1);
  CHECK(find_entry(entries, "cnt")->uint_val == 0);
}

TEST_CASE("BLE: handle_history_list paginates large session lists") {
  storage_spy::reset();

  // Page 257 exercises the widest possible pg, tpg and cnt encodings.
  const std::string name(32, 'x');
  for (uint32_t i = 0; i < 772; ++i) {
    storage_spy::sessions.push_back({70000 + i, UINT32_MAX, INT64_MAX, i == 0 ? "" : name});
  }

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_list();

  REQUIRE(history_char.all_values.size() == 258);
  uint32_t next_id = 70000;
  for (size_t page = 0; page < history_char.all_values.size(); ++page) {
    const auto &val = history_char.all_values[page];
    REQUIRE(val[0] == 0);
    CHECK(val.size() <= 253);
    auto entries = decode_cbor_map(val.data() + 1, val.size() - 1);
    CHECK(find_entry(entries, "pg")->uint_val == page + 1);
    CHECK(find_entry(entries, "tpg")->uint_val == 258);
    CHECK(find_entry(entries, "cnt")->uint_val == 772);

    CborParser parser;
    CborValue root, sessions, item;
    REQUIRE(cbor_parser_init(val.data() + 1, val.size() - 1, 0, &parser, &root) == CborNoError);
    REQUIRE(cbor_value_map_find_value(&root, "sessions", &sessions) == CborNoError);
    REQUIRE(cbor_value_enter_container(&sessions, &item) == CborNoError);
    const size_t page_count = page + 1 == history_char.all_values.size() ? 1 : 3;
    for (size_t i = 0; i < page_count; ++i) {
      CborValue field;
      uint64_t id = 0;
      REQUIRE(cbor_value_map_find_value(&item, "id", &field) == CborNoError);
      REQUIRE(cbor_value_get_uint64(&field, &id) == CborNoError);
      REQUIRE(id == next_id++);
      REQUIRE(cbor_value_map_find_value(&item, "name", &field) == CborNoError);
      if (id == 70000) {
        CHECK(!cbor_value_is_valid(&field));
      } else {
        bool matches = false;
        REQUIRE(cbor_value_text_string_equals(&field, name.c_str(), &matches) == CborNoError);
        CHECK(matches);
      }
      REQUIRE(cbor_value_advance(&item) == CborNoError);
    }
    CHECK(cbor_value_at_end(&item));
  }
  CHECK(history_char.all_values[256].size() == 253);
}

TEST_CASE("BLE: handle_history_start sends error for non-existent session") {
  storage_spy::reset();

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_start(99999);

  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);

  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "error");
  CHECK(find_entry(entries, "err")->text_val == "session_not_found");
}

TEST_CASE("BLE: handle_history_start completes an empty session") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 0, 0}};

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_start(10001);

  REQUIRE(history_char.all_values.size() == 2);

  const auto &started_value = history_char.all_values[0];
  REQUIRE(!started_value.empty());
  CHECK(started_value[0] == 0x00);
  auto started_entries = decode_cbor_map(started_value.data() + 1, started_value.size() - 1);
  CHECK(find_entry(started_entries, "type")->text_val == "started");
  CHECK(find_entry(started_entries, "session")->uint_val == 10001);
  CHECK(find_entry(started_entries, "total")->uint_val == 0);
  CHECK(find_entry(started_entries, "pt_size")->uint_val == EXPECTED_ROUTE_POINT_WIRE_SIZE);

  const auto &done_value = history_char.all_values[1];
  REQUIRE(!done_value.empty());
  CHECK(done_value[0] == 0x00);
  auto done_entries = decode_cbor_map(done_value.data() + 1, done_value.size() - 1);
  CHECK(find_entry(done_entries, "type")->text_val == "done");
  CHECK(find_entry(done_entries, "sent")->uint_val == 0);
}

TEST_CASE("BLE: handle_history_start streams points and sends done") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 2, 1737000000}};

  RoutePoint pt1{};
  pt1.timestamp = 1737000000;
  pt1.sensors.temp_hum_a.temperature = 20.0f;
  pt1.sensors.temp_hum_a.humidity = 50.0f;
  RoutePoint pt2{};
  pt2.timestamp = 1737000060;
  pt2.sensors.temp_hum_a.temperature = 21.0f;
  pt2.sensors.temp_hum_a.humidity = 48.0f;
  storage_spy::points = {pt1, pt2};

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_start(10001);

  // Should have sent multiple notifications:
  // 1. started (CBOR tag 0x00)
  // 2. binary data (tag 0x01)
  // 3. done (CBOR tag 0x00)
  // The last set_value is the "done" response
  REQUIRE(history_char.set_value_count >= 3);
  REQUIRE(history_char.notify_count >= 3);

  // Last notification should be "done"
  CHECK(history_char.last_value[0] == 0x00);
  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "done");
  CHECK(find_entry(entries, "sent")->uint_val == 2);
}

TEST_CASE("BLE: history export sends raw route points") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 1, 1737000000}};

  RoutePoint point{};
  point.timestamp = 1737000000;
  point.sensors.temp_hum_a.temperature = 20.0f;
  point.sensors.temp_hum_a.humidity = 50.0f;
  point.sensors.pm_a.pm_25 = 10.0f;
  storage_spy::points = {point};

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_start(10001);

  const auto binary =
      std::find_if(history_char.all_values.begin(), history_char.all_values.end(),
                   [](const auto &value) { return !value.empty() && value[0] == 0x01; });
  REQUIRE(binary != history_char.all_values.end());
  float temperature = 0.0f;
  float pm25 = 0.0f;
  memcpy(&temperature, binary->data() + 3 + 25, sizeof(temperature));
  memcpy(&pm25, binary->data() + 3 + 37, sizeof(pm25));
  CHECK(temperature == 20.0f);
  CHECK(pm25 == 10.0f);
  CHECK(storage_spy::points[0].sensors.temp_hum_a.temperature == 20.0f);
  CHECK(storage_spy::points[0].sensors.pm_a.pm_25 == 10.0f);
}

TEST_CASE("BLE: history fill sends raw route points") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 1, 1737000000}};

  RoutePoint point{};
  point.sensors.pm_a.pm_25 = 10.0f;
  storage_spy::points = {point};

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_start(10001);

  history_char.all_values.clear();
  uint32_t index = 0;
  svc.handle_history_fill(&index, 1);

  const auto binary =
      std::find_if(history_char.all_values.begin(), history_char.all_values.end(),
                   [](const auto &value) { return !value.empty() && value[0] == 0x01; });
  REQUIRE(binary != history_char.all_values.end());
  float pm25 = 0.0f;
  memcpy(&pm25, binary->data() + 3 + 37, sizeof(pm25));
  CHECK(pm25 == 10.0f);
}

TEST_CASE("BLE: handle_history_fill sends error when no active download") {
  storage_spy::reset();

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  uint32_t indices[] = {0, 1};
  svc.handle_history_fill(indices, 2);

  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);
  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "error");
  CHECK(find_entry(entries, "err")->text_val == "no_active_download");
}

TEST_CASE("BLE: handle_history_fill retransmits requested points") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 3, 1737000000}};

  RoutePoint pt{};
  pt.timestamp = 1737000000;
  storage_spy::points = {pt, pt, pt};

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;
  svc.handle_history_start(10001);
  history_char.reset();

  uint32_t indices[] = {0, 2};
  svc.handle_history_fill(indices, 2);

  // Should have sent: 2 binary data + 1 done
  REQUIRE(history_char.notify_count >= 3);

  // Last notification is "done" with sent: 2
  CHECK(history_char.last_value[0] == 0x00);
  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "done");
  CHECK(find_entry(entries, "sent")->uint_val == 2);
}

TEST_CASE("BLE: handle_history_end clears export state and sends ended") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;
  BleServiceTestAccess::set_export_active(svc, true);
  BleServiceTestAccess::set_export_session_id(svc, 10042);

  svc.handle_history_end();

  CHECK(BleServiceTestAccess::export_active(svc) == false);
  CHECK(BleServiceTestAccess::export_session_id(svc) == 0);

  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);
  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "ended");
}

// ---------------------------------------------------------------------------
// History delete
// ---------------------------------------------------------------------------

TEST_CASE("BLE: handle_history_delete is no-op when char is null") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  // _history_char is nullptr — should not crash
  svc.handle_history_delete(10001);
}

TEST_CASE("BLE: handle_history_delete sends error for non-existent session") {
  storage_spy::reset();

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_delete(99999);

  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);

  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "error");
  CHECK(find_entry(entries, "err")->text_val == "session_not_found");
}

TEST_CASE("BLE: handle_history_delete succeeds and sends deleted response") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 150, 1737000000}};
  storage_spy::delete_route_returns = true;

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_delete(10001);

  CHECK(storage_spy::last_deleted_session_id == 10001);

  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);

  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "deleted");
  CHECK(find_entry(entries, "session")->uint_val == 10001);
}

TEST_CASE("BLE: handle_history_delete deletes an empty session") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 0, 0}};

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_delete(10001);

  CHECK(storage_spy::last_deleted_session_id == 10001);
  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);

  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "deleted");
  CHECK(find_entry(entries, "session")->uint_val == 10001);
}

TEST_CASE("BLE: handle_history_delete sends error when storage delete fails") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 150, 1737000000}};
  storage_spy::delete_route_returns = false;

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.handle_history_delete(10001);

  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);

  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "error");
  CHECK(find_entry(entries, "err")->text_val == "delete_failed");
}

TEST_CASE("BLE: handle_history_delete ends active export for deleted session") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 150, 1737000000}};
  storage_spy::delete_route_returns = true;

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;
  svc.handle_history_start(10001);
  history_char.reset();

  svc.handle_history_delete(10001);

  CHECK(BleServiceTestAccess::export_active(svc) == false);
  CHECK(BleServiceTestAccess::export_session_id(svc) == 0);
  CHECK(storage_spy::last_deleted_session_id == 10001);

  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "deleted");
}

TEST_CASE("BLE: handle_history_delete does not end export for different session") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 150, 1737000000}};
  storage_spy::delete_route_returns = true;

  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;
  BleServiceTestAccess::set_export_active(svc, true);
  BleServiceTestAccess::set_export_session_id(svc, 20001);

  svc.handle_history_delete(10001);

  // Export for session 20001 should remain active
  CHECK(BleServiceTestAccess::export_active(svc) == true);
  CHECK(BleServiceTestAccess::export_session_id(svc) == 20001);
}

TEST_CASE("BLE: notify_history_error sends error notification") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history_char;
  BleServiceTestAccess::set_history_char(svc, &history_char);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;

  svc.notify_history_error(BLE_VAL_ERR_SESSION_ACTIVE);

  REQUIRE(!history_char.last_value.empty());
  CHECK(history_char.last_value[0] == 0x00);

  auto entries =
      decode_cbor_map(history_char.last_value.data() + 1, history_char.last_value.size() - 1);
  CHECK(find_entry(entries, "type")->text_val == "error");
  CHECK(find_entry(entries, "err")->text_val == "session_active");
}

TEST_CASE("BLE: set_name requires a route ID and an explicit valid UTF-8 name") {
  std::string name = u8" walk=🌳 ";
  bool include_name = true;
  bool text = true;
  bool measurements = false;
  uint32_t session = 10042;
  auto expected = BleHistoryOp::SetName;
  SECTION("spaces, equals and multibyte text") {}
  SECTION("empty string clears") { name.clear(); }
  SECTION("32 UTF-8 bytes") { name = std::string(28, 'x') + u8"🌳"; }
  SECTION("ASCII controls other than CR LF NUL are allowed") { name = "a\tb"; }
  SECTION("33 UTF-8 bytes") {
    name = std::string(29, 'x') + u8"🌳";
    expected = BleHistoryOp::InvalidName;
  }
  SECTION("missing name") {
    include_name = false;
    expected = BleHistoryOp::InvalidName;
  }
  SECTION("non-text name") {
    text = false;
    expected = BleHistoryOp::InvalidName;
  }
  SECTION("missing session") {
    session = 0;
    expected = BleHistoryOp::InvalidName;
  }
  SECTION("measurement log") {
    measurements = true;
    expected = BleHistoryOp::InvalidName;
  }
  SECTION("invalid bytes") {
    name = GENERATE(std::string("a\0b", 3), std::string("a\nb"), std::string("a\rb"),
                    std::string("\xc0\xaf"), std::string("\xed\xa0\x80"), std::string("\xe2\x82"));
    expected = BleHistoryOp::InvalidName;
  }
  uint8_t buf[128];
  CborEncoder encoder, map;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  cbor_encoder_create_map(&encoder, &map, 1 + include_name + (session != 0) + measurements);
  if (include_name) {
    cbor_encode_text_stringz(&map, "name");
    if (text) {
      cbor_encode_text_string(&map, name.data(), name.size());
    } else {
      cbor_encode_uint(&map, 42);
    }
  }
  if (session) {
    cbor_encode_text_stringz(&map, "session");
    cbor_encode_uint(&map, session);
  }
  if (measurements) {
    cbor_encode_text_stringz(&map, "kind");
    cbor_encode_text_stringz(&map, "measurements");
  }
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set_name");
  REQUIRE(cbor_encoder_close_container(&encoder, &map) == CborNoError);
  const auto result =
      BleService::decode_history_write(buf, cbor_encoder_get_buffer_size(&encoder, buf));
  REQUIRE(result.op == expected);
  if (expected == BleHistoryOp::SetName) {
    CHECK(result.session_id == session);
    CHECK(result.name == name);
  }
}

TEST_CASE("BLE: set_name acknowledges only authenticated, persisted route edits") {
  storage_spy::reset();
  storage_spy::sessions = {{10001, 0, 0, "previous"}};
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic history;
  BleServiceTestAccess::set_history_char(svc, &history);
  BleServiceTestAccess::set_connected(svc, true);
  default_ble_server.peer_authenticated = true;
  uint32_t session = 10001;
  const char *name = "new";
  const char *error = nullptr;
  SECTION("saved") {}
  SECTION("cleared") { name = ""; }
  SECTION("missing route") {
    session = 12345;
    error = "session_not_found";
  }
  SECTION("failed save") {
    storage_spy::metadata_write_ok = false;
    error = "flash_error";
  }
  SECTION("unauthenticated") {
    default_ble_server.peer_authenticated = false;
    svc.handle_history_set_name(session, name);
    CHECK(history.last_value.empty());
    CHECK(storage_spy::sessions.front().name == "previous");
    return;
  }
  svc.handle_history_set_name(session, name);
  REQUIRE(!history.last_value.empty());
  auto entries = decode_cbor_map(history.last_value.data() + 1, history.last_value.size() - 1);
  if (error) {
    CHECK(find_entry(entries, "err")->text_val == error);
    CHECK(storage_spy::sessions.front().name == "previous");
  } else {
    CHECK(find_entry(entries, "type")->text_val == "name_set");
    CHECK(find_entry(entries, "session")->uint_val == session);
    CHECK(storage_spy::sessions.front().name == name);
  }
}

TEST_CASE("BLE: History compares the full CBOR key and operation") {
  using namespace std::string_view_literals;
  std::string_view key = "op";
  std::string_view op = "list";
  SECTION("embedded NUL in key") { key = "op\0suffix"sv; }
  SECTION("embedded NUL in operation") { op = "list\0suffix"sv; }
  SECTION("key fills the 32-byte buffer") { key = "0123456789abcdef0123456789abcdef"; }
  SECTION("operation fills the 16-byte buffer") { op = "0123456789abcdef"; }

  uint8_t buf[64];
  CborEncoder encoder, map;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  cbor_encoder_create_map(&encoder, &map, 1);
  cbor_encode_text_string(&map, key.data(), key.size());
  cbor_encode_text_string(&map, op.data(), op.size());
  REQUIRE(cbor_encoder_close_container(&encoder, &map) == CborNoError);
  const auto result =
      BleService::decode_history_write(buf, cbor_encoder_get_buffer_size(&encoder, buf));
  CHECK(result.op == BleHistoryOp::Invalid);
}

TEST_CASE("BLE: decode_history_write decodes delete operation") {
  // Encode: {"op": "delete", "session": 10042}
  uint8_t buf[64];
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "delete");
  cbor_encode_text_stringz(&map, "session");
  cbor_encode_uint(&map, 10042);
  cbor_encoder_close_container(&encoder, &map);
  size_t len = cbor_encoder_get_buffer_size(&encoder, buf);

  BleHistoryDecodeResult result = BleService::decode_history_write(buf, len);
  CHECK(result.op == BleHistoryOp::Delete);
  CHECK(result.session_id == 10042);
}

TEST_CASE("BLE: deinit is no-op when not initialized") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  // Should not crash
  svc.deinit();
  CHECK(svc.is_initialized() == false);
}

TEST_CASE("BLE: compute_ble_adv_name uses the serial tail") {
  char name[BLE_ADV_NAME_BUF_SIZE];

  compute_ble_adv_name("d0cf13e847e8", name, sizeof(name));
  CHECK(std::string(name) == "AirGradient Go 47e8");

  // Shorter-than-suffix and null fall back to "0000".
  compute_ble_adv_name("ab", name, sizeof(name));
  CHECK(std::string(name) == "AirGradient Go 0000");
  compute_ble_adv_name(nullptr, name, sizeof(name));
  CHECK(std::string(name) == "AirGradient Go 0000");
}

TEST_CASE("BLE: retired operating mode writes are unknown and leave preferences intact") {
  for (const auto *mode : {"portable", "stationary", "offline"}) {
    uint8_t buf[64];
    const size_t len = encode_set_text(buf, sizeof(buf), "op_mode", mode);
    GoSettings settings;
    const GoSettings before = settings;
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(result.op == BleConfigOp::Set);
    CHECK(result.has_unknown_keys);
    CHECK(result.recognized_config_key_count == 0);
    CHECK(settings.wifi_enabled == before.wifi_enabled);
    CHECK(settings.local_server_enabled == before.local_server_enabled);
    CHECK(settings.tracking_interval_seconds == before.tracking_interval_seconds);
    CHECK(settings.idle_interval_seconds == before.idle_interval_seconds);
    CHECK(settings.gps_mode == before.gps_mode);
  }
}

TEST_CASE("BLE handoff suppresses disconnect advertising and reuses the stack") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  MockBleServer server;
  BleService svc(nullptr, storage, server);
  CHECK_FALSE(svc.is_connectable());
  REQUIRE(svc.start_advertising());
  CHECK(svc.is_connectable());
  BleServiceTestAccess::on_connect(svc, 1);
  REQUIRE(svc.set_connectable(false));
  CHECK_FALSE(svc.is_connectable());
  const auto starts = server.start_advertising_count;
  BleServiceTestAccess::on_disconnect(svc, 1, 0);
  CHECK(server.start_advertising_count == starts);
  CHECK(svc.is_initialized());
  REQUIRE(svc.set_connectable(true));
  CHECK(svc.is_connectable());
  CHECK(server.start_advertising_count == starts + 1);
  CHECK(server.deinit_count == 0);
  svc.deinit();
  CHECK_FALSE(svc.is_connectable());
}

TEST_CASE("BLE connectability stays disabled when advertising restart fails") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  MockBleServer server;
  BleService svc(nullptr, storage, server);
  REQUIRE(svc.start_advertising());
  REQUIRE(svc.set_connectable(false));
  server.start_advertising_result = false;
  CHECK_FALSE(svc.set_connectable(true));
  CHECK(svc.is_initialized());
  CHECK_FALSE(svc.is_connectable());
}

TEST_CASE("BLE: notify_command_result encodes release_ble cmd string") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  svc.notify_command_result(BleCommand::ReleaseBle, true);

  auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                 config_char.last_notified_value.size());
  CHECK(find_entry(entries, "type")->text_val == "cmd_result");
  CHECK(find_entry(entries, "cmd")->text_val == "release_ble");
  CHECK(find_entry(entries, "ok")->bool_val == true);
}

TEST_CASE("BLE: decode_config_write decodes release_ble command") {
  uint8_t buf[64];
  size_t len = encode_cmd_cbor(buf, sizeof(buf), "release_ble");

  GoSettings settings;
  auto result = BleService::decode_config_write(buf, len, settings);

  CHECK(result.op == BleConfigOp::Command);
  CHECK(result.cmd == BleCommand::ReleaseBle);
}

TEST_CASE("BLE: interval writes update only their named preference and notify the same key") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);

  for (const auto *key : {"idle_int", "tracking_int"}) {
    for (uint64_t seconds : {1u, 17u, 299u, 300u, 301u, 420u, 900u, 3600u}) {
      CAPTURE(key, seconds);
      GoSettings previous{};
      previous.idle_interval_seconds = 600;
      GoSettings settings = previous;
      uint8_t buf[64]{};
      const auto len = encode_set_uint(buf, sizeof(buf), key, seconds);
      const auto result = BleService::decode_config_write(buf, len, settings);
      REQUIRE(result.op == BleConfigOp::Set);
      CHECK_FALSE(result.has_unknown_keys);
      CHECK(result.recognized_config_key_count == 1);
      const bool idle = std::strcmp(key, "idle_int") == 0;
      if (idle && seconds < 300) {
        CHECK(result.has_invalid_config_values);
        CHECK(settings.idle_interval_seconds == previous.idle_interval_seconds);
        CHECK(settings.tracking_interval_seconds == previous.tracking_interval_seconds);
        continue;
      }
      CHECK_FALSE(result.has_invalid_config_values);

      CHECK(settings.idle_interval_seconds == (idle ? seconds : previous.idle_interval_seconds));
      CHECK(settings.tracking_interval_seconds ==
            (idle ? previous.tracking_interval_seconds : seconds));
      CHECK(has_go_config_field(result.requested_fields, idle ? GoConfigField::IdleInterval
                                                              : GoConfigField::TrackingInterval));
      svc.notify_config(previous, settings);
      const auto delta = decode_cbor_map(config_char.last_notified_value.data(),
                                         config_char.last_notified_value.size());
      REQUIRE(delta.size() == 2);
      CHECK(find_entry(delta, "type")->text_val == "config");
      REQUIRE(find_entry(delta, key) != nullptr);
      CHECK(find_entry(delta, key)->uint_val == seconds);
    }
  }
}

TEST_CASE("BLE: both intervals reject out-of-range and wrongly typed values") {
  for (const auto *key : {"idle_int", "tracking_int"}) {
    for (int kind = 0; kind < 6; ++kind) {
      CAPTURE(key, kind);
      uint8_t buf[64]{};
      size_t len = 0;
      switch (kind) {
      case 0:
        len = encode_set_uint(buf, sizeof(buf), key, 0);
        break;
      case 1:
        len = encode_set_uint(buf, sizeof(buf), key, 3601);
        break;
      case 2:
        len = encode_set_uint(buf, sizeof(buf), key, UINT64_MAX);
        break;
      case 3:
        len = encode_set_int(buf, sizeof(buf), key, -1);
        break;
      case 4:
        len = encode_set_bool(buf, sizeof(buf), key, true);
        break;
      case 5: {
        CborEncoder encoder, map;
        cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
        cbor_encoder_create_map(&encoder, &map, 2);
        cbor_encode_text_stringz(&map, "op");
        cbor_encode_text_stringz(&map, "set");
        cbor_encode_text_stringz(&map, key);
        cbor_encode_double(&map, 10.5);
        cbor_encoder_close_container(&encoder, &map);
        len = cbor_encoder_get_buffer_size(&encoder, buf);
        break;
      }
      }
      GoSettings settings{};
      const GoSettings previous = settings;
      const auto result = BleService::decode_config_write(buf, len, settings);
      CHECK(result.has_invalid_config_values);
      CHECK_FALSE(result.has_unknown_keys);
      CHECK(settings.idle_interval_seconds == previous.idle_interval_seconds);
      CHECK(settings.tracking_interval_seconds == previous.tracking_interval_seconds);
      CHECK(settings.wifi_enabled == previous.wifi_enabled);
    }
  }
}

TEST_CASE("BLE: retired interval keys and mode commands are rejected") {
  for (const auto *key : {"meas_int", "normal_int"}) {
    uint8_t buf[64]{};
    const auto len = encode_set_uint(buf, sizeof(buf), key, 60);
    GoSettings settings{};
    const GoSettings previous = settings;
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(result.has_unknown_keys);
    CHECK(result.recognized_config_key_count == 0);
    CHECK(settings.idle_interval_seconds == previous.idle_interval_seconds);
    CHECK(settings.tracking_interval_seconds == previous.tracking_interval_seconds);
    CHECK(settings.wifi_enabled == previous.wifi_enabled);
  }
  for (const auto *command : {"portable", "stationary", "offline", "set_mode"}) {
    uint8_t buf[64]{};
    const auto len = encode_cmd_cbor(buf, sizeof(buf), command);
    GoSettings settings{};
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK(result.cmd == BleCommand::Unknown);
  }
}

TEST_CASE("BLE: wifi preference accepts only booleans and shares the config registry") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);
  for (bool enabled : {false, true}) {
    GoSettings previous{};
    previous.wifi_enabled = !enabled;
    GoSettings settings = previous;
    uint8_t buf[64]{};
    const auto len = encode_set_bool(buf, sizeof(buf), "wifi", enabled);
    const auto result = BleService::decode_config_write(buf, len, settings);
    CHECK_FALSE(result.has_invalid_config_values);
    CHECK_FALSE(result.has_unknown_keys);
    CHECK(result.recognized_config_key_count == 1);
    CHECK(settings.wifi_enabled == enabled);
    CHECK(settings.idle_interval_seconds == previous.idle_interval_seconds);
    CHECK(settings.tracking_interval_seconds == previous.tracking_interval_seconds);
    svc.notify_config(previous, settings);
    const auto delta = decode_cbor_map(config_char.last_notified_value.data(),
                                       config_char.last_notified_value.size());
    REQUIRE(delta.size() == 2);
    CHECK(find_entry(delta, "type")->text_val == "config");
    REQUIRE(find_entry(delta, "wifi") != nullptr);
    CHECK(find_entry(delta, "wifi")->bool_val == enabled);
  }
  GoSettings settings{};
  uint8_t buf[64]{};
  const auto len = encode_set_uint(buf, sizeof(buf), "wifi", 1);
  CHECK(BleService::decode_config_write(buf, len, settings).has_invalid_config_values);
  CHECK_FALSE(settings.wifi_enabled);
}

struct MeasurementHistoryFixture {
  StorageService storage{*null_cache_ptr, *null_nand_ptr};
  MockBleServer server;
  BleService service{nullptr, storage, server};
  MockBleCharacteristic characteristic;
  MeasurementHistoryFixture() {
    storage_spy::reset();
    history_clock.now = 0;
    history_clock.on_delay = nullptr;
    server.peer_authenticated = true;
    BleServiceTestAccess::set_connected(service, true);
    BleServiceTestAccess::set_history_char(service, &characteristic);
    MeasurementLogRecord record{};
    record.timestamp = 0x123456789LL;
    record.sensors = make_valid_measures();
    record.battery_percentage = 72;
    storage_spy::measurements = {record, record};
  }
  ~MeasurementHistoryFixture() {
    characteristic.notify_returns = true;
    service.handle_history_end();
    history_clock.on_delay = nullptr;
  }
  auto response() {
    REQUIRE(characteristic.last_value.size() > 1);
    REQUIRE(characteristic.last_value[0] == 0);
    return decode_cbor_map(characteristic.last_value.data() + 1,
                           characteristic.last_value.size() - 1);
  }
};

TEST_CASE_METHOD(MeasurementHistoryFixture,
                 "Measurement history completes a blocking fixed snapshot with 39-byte records",
                 "[BLE][logs]") {
  characteristic.on_notify = [&] {
    if (characteristic.set_value_count == 1) {
      storage_spy::measurements.push_back({}); // Outside the snapshot captured before started.
    }
  };
  service.handle_measurement_start(1);
  REQUIRE(service.export_active());
  REQUIRE(characteristic.all_values.size() == 3); // started, binary batch, done before return
  const auto &header = characteristic.all_values[0];
  auto started = decode_cbor_map(header.data() + 1, header.size() - 1);
  CHECK(find_entry(started, "total")->uint_val == 2);
  CHECK(find_entry(started, "pt_size")->uint_val == 39);
  CHECK(find_entry(started, "version")->uint_val == 1);
  CHECK(find_entry(started, "kind")->text_val == "measurements");
  const auto packet = characteristic.all_values[1];
  REQUIRE(packet.size() == 3 + 2 * 39);
  CHECK(packet[0] == 1);
  CHECK(packet[1] == 0);
  CHECK(packet[2] == 0);
  const uint8_t timestamp[] = {0x89, 0x67, 0x45, 0x23, 0x01, 0, 0, 0};
  CHECK(std::equal(std::begin(timestamp), std::end(timestamp), packet.begin() + 3));
  RoutePoint point{};
  point.sensors = storage_spy::measurements[0].sensors;
  point.battery_percentage = 72;
  uint8_t route[56]{};
  BleServiceTestAccess::route_point_to_wire(point, route);
  CHECK(std::equal(route + 25, route + 56, packet.begin() + 11));
  CHECK(find_entry(response(), "sent")->uint_val == 2);
  CHECK_FALSE(storage.delete_measurement_log(1));
  const uint32_t outside = 2;
  service.handle_history_fill(&outside, 1);
  CHECK(find_entry(response(), "err")->text_val == "invalid_index");
  const uint32_t index = 0;
  const auto before_fill = characteristic.all_values.size();
  service.handle_history_fill(&index, 1);
  REQUIRE(characteristic.all_values.size() == before_fill + 2);
  const auto &filled = characteristic.all_values[before_fill];
  REQUIRE(filled.size() == 42);
  CHECK(std::equal(filled.begin(), filled.end(), packet.begin()));
  CHECK(find_entry(response(), "sent")->uint_val == 1);
  service.handle_history_fill(nullptr, 0);
  CHECK(find_entry(response(), "sent")->uint_val == 0);
  CHECK(service.export_active());
  service.handle_history_end();
  CHECK_FALSE(service.export_active());
  CHECK(storage.delete_measurement_log(1));
}

TEST_CASE_METHOD(MeasurementHistoryFixture, "Route History retains four-point blocking batches",
                 "[BLE][history]") {
  storage_spy::sessions = {{10001, 7, 0}};
  storage_spy::points.resize(7);
  for (size_t i = 0; i < storage_spy::points.size(); ++i) {
    storage_spy::points[i].timestamp = 1800000018 + 10 * i;
  }
  service.handle_history_start(10001);
  REQUIRE(characteristic.all_values.size() == 4); // started, 4 points, 3 points, done
  const auto &first = characteristic.all_values[1];
  const auto &last = characteristic.all_values[2];
  REQUIRE(first.size() == 3 + 4 * 56);
  REQUIRE(last.size() == 3 + 3 * 56);
  CHECK(first[0] == 1);
  CHECK(first[1] == 0);
  CHECK(last[0] == 1);
  CHECK(last[1] == 4);
  CHECK(find_entry(response(), "sent")->uint_val == 7);
  const auto timestamp_at = [](const std::vector<uint8_t> &packet, size_t slot) {
    uint32_t timestamp;
    std::memcpy(&timestamp, packet.data() + 3 + 56 * slot, sizeof(timestamp));
    return timestamp;
  };
  CHECK(timestamp_at(first, 3) == 1800000048);
  CHECK(timestamp_at(last, 0) == 1800000058);
  const uint32_t missing[] = {100, 4, 3};
  service.handle_history_fill(missing, 3);
  REQUIRE(characteristic.all_values.size() == 7); // two valid indices, then done
  const auto &fill_four = characteristic.all_values[4];
  const auto &fill_three = characteristic.all_values[5];
  REQUIRE(fill_four.size() == 3 + 56);
  REQUIRE(fill_three.size() == 3 + 56);
  CHECK(timestamp_at(fill_four, 0) == 1800000058);
  CHECK(timestamp_at(fill_three, 0) == 1800000048);
  CHECK(find_entry(response(), "sent")->uint_val == 2);
}

TEST_CASE_METHOD(MeasurementHistoryFixture, "History retries backpressure inside the handler",
                 "[BLE][history]") {
  characteristic.notify_returns = false;
  unsigned retries = 0;
  history_clock.on_delay = [&] {
    ++retries;
    characteristic.notify_returns = true;
  };
  SECTION("measurement log") { service.handle_measurement_start(1); }
  SECTION("route") {
    storage_spy::sessions = {{10001, 1, 0}};
    storage_spy::points.resize(1);
    service.handle_history_start(10001);
  }
  CHECK(retries == 1);
  CHECK(history_clock.now == 1);
  CHECK(find_entry(response(), "type")->text_val == "done");
  CHECK(service.export_active());
}

TEST_CASE_METHOD(MeasurementHistoryFixture,
                 "Measurement listing includes unknown-time logs and cursor exhaustion",
                 "[BLE][logs]") {
  storage_spy::measurements[0].timestamp = 0;
  service.handle_measurement_list(0);
  auto list = response();
  CHECK(find_entry(list, "kind")->text_val == "measurements");
  CHECK(find_entry(list, "next")->uint_val == 1);
  CborParser parser;
  CborValue root, logs, entry, value;
  REQUIRE(cbor_parser_init(characteristic.last_value.data() + 1,
                           characteristic.last_value.size() - 1, 0, &parser, &root) == CborNoError);
  REQUIRE(cbor_value_map_find_value(&root, "logs", &logs) == CborNoError);
  REQUIRE(cbor_value_enter_container(&logs, &entry) == CborNoError);
  REQUIRE(cbor_value_map_find_value(&entry, "first_ts", &value) == CborNoError);
  int64_t timestamp = -1;
  REQUIRE(cbor_value_get_int64(&value, &timestamp) == CborNoError);
  CHECK(timestamp == 0);
  REQUIRE(cbor_value_map_find_value(&entry, "boundary", &value) == CborNoError);
  CHECK(cbor_value_get_type(&value) == CborInvalidType);
  service.handle_measurement_list(1);
  CHECK(find_entry(response(), "next")->uint_val == 0);
}

TEST_CASE_METHOD(MeasurementHistoryFixture,
                 "Measurement history releases protection on failure disconnect and replacement",
                 "[BLE][logs]") {
  SECTION("read failure during initial download") {
    characteristic.on_notify = [&] {
      if (characteristic.set_value_count == 1) {
        storage_spy::measurements.clear();
      }
    };
    service.handle_measurement_start(1);
    CHECK(find_entry(response(), "err")->text_val == "flash_error");
  }
  SECTION("read failure during fill") {
    service.handle_measurement_start(1);
    storage_spy::measurements.clear();
    const uint32_t index = 0;
    service.handle_history_fill(&index, 1);
    CHECK(find_entry(response(), "err")->text_val == "flash_error");
  }
  SECTION("disconnect during notification retries") {
    characteristic.notify_returns = false;
    history_clock.on_delay = [&] { BleServiceTestAccess::on_disconnect(service, 1, 0); };
    service.handle_measurement_start(1);
  }
  SECTION("disconnect between passes") {
    service.handle_measurement_start(1);
    REQUIRE(service.export_active());
    BleServiceTestAccess::on_disconnect(service, 1, 0);
    service.handle_history_end(); // Application-task disconnect handler.
  }
  SECTION("disconnect after a binary notification") {
    characteristic.on_notify = [&] {
      if (characteristic.last_value[0] == 1) {
        BleServiceTestAccess::on_disconnect(service, 1, 0);
      }
    };
    service.handle_measurement_start(1);
    CHECK(characteristic.all_values.size() == 2); // No done after disconnect.
  }
  SECTION("replacement with nonexistent route") {
    service.handle_measurement_start(1);
    service.handle_history_start(10001);
  }
  CHECK_FALSE(service.export_active());
  CHECK(storage.delete_measurement_log(1));
}

TEST_CASE_METHOD(MeasurementHistoryFixture,
                 "Measurement history checks authentication snapshot setup and writer deletion",
                 "[BLE][logs]") {
  SECTION("authentication") {
    server.peer_authenticated = false;
    service.handle_measurement_start(1);
    service.handle_measurement_list(0);
    service.handle_measurement_delete(1);
    CHECK(characteristic.all_values.empty());
    CHECK_FALSE(service.export_active());
    CHECK(storage_spy::deleted_measurement == 0);
  }
  SECTION("sync failure at setup") {
    storage_spy::snapshot_ok = false;
    service.handle_measurement_start(1);
    CHECK_FALSE(service.export_active());
    CHECK(storage.delete_measurement_log(1));
  }
  SECTION("disconnect while sending setup") {
    characteristic.notify_returns = false;
    history_clock.on_delay = [&] { BleServiceTestAccess::on_disconnect(service, 1, 0); };
    service.handle_measurement_start(1);
    CHECK_FALSE(service.export_active());
    CHECK(storage.delete_measurement_log(1));
  }
  SECTION("explicit exported file deletion") {
    service.handle_measurement_start(1);
    service.handle_measurement_delete(1);
    CHECK_FALSE(service.export_active());
    CHECK(storage_spy::deleted_measurement == 1);
  }
  SECTION("current writer remains undeletable") {
    storage_spy::measurement_writer = 1;
    service.handle_measurement_start(1);
    service.handle_measurement_delete(1);
    CHECK_FALSE(service.export_active());
    CHECK(storage_spy::deleted_measurement == 0);
    CHECK(find_entry(response(), "err")->text_val == "delete_failed");
  }
  SECTION("tracking transfer count limit") {
    storage_spy::sessions = {{10001, 65536, 0}};
    service.handle_history_start(10001);
    CHECK_FALSE(service.export_active());
    CHECK(find_entry(response(), "err")->text_val == "unsupported_export");
  }
}

TEST_CASE("BLE measurement History parses kind after fill indices and validates sequence range",
          "[BLE][logs]") {
  for (uint64_t sequence : {uint64_t(1), uint64_t(UINT32_MAX), uint64_t(UINT32_MAX) + 1}) {
    uint8_t buf[128]{};
    CborEncoder encoder, map, array;
    cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
    cbor_encoder_create_map(&encoder, &map, 4);
    cbor_encode_text_stringz(&map, "pts");
    cbor_encoder_create_array(&map, &array, 1);
    cbor_encode_uint(&array, 0);
    cbor_encoder_close_container(&map, &array);
    cbor_encode_text_stringz(&map, "kind");
    cbor_encode_text_stringz(&map, "measurements");
    cbor_encode_text_stringz(&map, "op");
    cbor_encode_text_stringz(&map, "fill");
    cbor_encode_text_stringz(&map, "after");
    cbor_encode_uint(&map, sequence);
    cbor_encoder_close_container(&encoder, &map);
    const auto decoded =
        BleService::decode_history_write(buf, cbor_encoder_get_buffer_size(&encoder, buf));
    if (sequence > UINT32_MAX)
      CHECK(decoded.op == BleHistoryOp::Invalid);
    else {
      CHECK(decoded.op == BleHistoryOp::Fill);
      CHECK(decoded.measurement_log);
      CHECK(decoded.after == sequence);
      CHECK(decoded.point_count == 1);
    }
  }
}

TEST_CASE("BLE logging Config uses a boolean preference without a capability field",
          "[BLE][logs]") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService service(nullptr, storage, default_ble_server);
  GoSettings settings;
  uint8_t buf[512]{};
  auto size = BleServiceTestAccess::encode_config(service, buf, sizeof(buf), settings);
  auto fields = decode_cbor_map(buf, size);
  REQUIRE(find_entry(fields, "log_m") != nullptr);
  CHECK_FALSE(find_entry(fields, "log_m")->bool_val);
  CHECK(find_entry(fields, "log_v") == nullptr);
  auto enabled = settings;
  enabled.log_measurements = true;
  size = BleServiceTestAccess::encode_config_delta(service, buf, sizeof(buf), settings, enabled);
  fields = decode_cbor_map(buf, size);
  CHECK(find_entry(fields, "log_m")->bool_val);
  CHECK(find_entry(fields, "log_v") == nullptr);
  CHECK(fields.size() == 2); // type + preference
  for (bool value : {true, false}) {
    CborEncoder encoder, map;
    cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
    cbor_encoder_create_map(&encoder, &map, 2);
    cbor_encode_text_stringz(&map, "op");
    cbor_encode_text_stringz(&map, "set");
    cbor_encode_text_stringz(&map, "log_m");
    cbor_encode_boolean(&map, value);
    cbor_encoder_close_container(&encoder, &map);
    auto result =
        BleService::decode_config_write(buf, cbor_encoder_get_buffer_size(&encoder, buf), settings);
    CHECK_FALSE(result.has_invalid_config_values);
    CHECK_FALSE(result.has_unknown_keys);
    CHECK(settings.log_measurements == value);
    CHECK(result.requested_fields == static_cast<uint32_t>(GoConfigField::LogMeasurements));
  }
  size = encode_set_text(buf, sizeof(buf), "log_m", "true");
  CHECK(BleService::decode_config_write(buf, size, settings).has_invalid_config_values);
  CHECK_FALSE(settings.log_measurements);
}

TEST_CASE("BLE: tracking durations require whole unsigned minutes in the correct command",
          "[duration]") {
  for (const char *command : {"start_tracking", "tracking_duration", "stop_tracking"}) {
    for (int value : {-1, 0, 1, 1440, 1441}) {
      for (int encoding = 0; encoding < 6; ++encoding) {
        CAPTURE(command, value, encoding);
        uint8_t buf[128];
        CborEncoder encoder, map;
        cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
        cbor_encoder_create_map(&encoder, &map, CborIndefiniteLength);
        cbor_encode_text_stringz(&map, "op");
        cbor_encode_text_stringz(&map, "cmd");
        cbor_encode_text_stringz(&map, "cmd");
        cbor_encode_text_stringz(&map, command);
        if (encoding != 5) {
          cbor_encode_text_stringz(&map, "duration_min");
          switch (encoding) {
          case 0:
            cbor_encode_int(&map, value);
            break;
          case 1:
            cbor_encode_double(&map, value);
            break;
          case 2:
            cbor_encode_boolean(&map, true);
            break;
          case 3:
            cbor_encode_text_stringz(&map, "30");
            break;
          case 4:
            cbor_encode_int(&map, value);
            cbor_encode_text_stringz(&map, "duration_min");
            cbor_encode_int(&map, value);
            break;
          }
        }
        cbor_encoder_close_container(&encoder, &map);
        GoSettings settings;
        auto result = BleService::decode_config_write(
            buf, cbor_encoder_get_buffer_size(&encoder, buf), settings);
        const bool start = std::string(command) == "start_tracking";
        const bool change = std::string(command) == "tracking_duration";
        const bool valid = encoding == 5 ? !change
                                         : encoding == 0 && value <= 1440 &&
                                               ((start && value >= 1) || (change && value >= 0));
        CHECK(result.has_invalid_config_values == !valid);
        if (valid && encoding == 0)
          CHECK(result.duration_minutes == value);
      }
    }
  }
}

TEST_CASE("BLE: duration is not a persistent Config field", "[duration]") {
  uint8_t buf[64];
  CborEncoder encoder, map;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  cbor_encoder_create_map(&encoder, &map, 2);
  cbor_encode_text_stringz(&map, "op");
  cbor_encode_text_stringz(&map, "set");
  cbor_encode_text_stringz(&map, "duration_min");
  cbor_encode_uint(&map, 30);
  cbor_encoder_close_container(&encoder, &map);
  GoSettings settings;
  const auto result =
      BleService::decode_config_write(buf, cbor_encoder_get_buffer_size(&encoder, buf), settings);
  CHECK(result.has_invalid_config_values);
  CHECK(result.recognized_config_key_count == 0);
}

TEST_CASE("BLE: stop reason is present in snapshots and deltas and survives reconnect",
          "[duration]") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic status;
  BleServiceTestAccess::set_status_char(svc, &status);
  const TrackingStopReason reasons[] = {TrackingStopReason::None, TrackingStopReason::User,
                                        TrackingStopReason::Duration};
  for (int i = 0; i < 3; ++i) {
    svc.set_tracking_stop_reason(reasons[i]);
    BleServiceTestAccess::set_connected(svc, false);
    svc.notify_tracking_status(make_valid_power(), make_valid_gps(), 0, TrackingState::Idle,
                               TRACKING_TIME_INVALID_S);
    BleServiceTestAccess::set_connected(svc, true);
    svc.notify_tracking_status(make_valid_power(), make_valid_gps(), 0, TrackingState::Idle,
                               TRACKING_TIME_INVALID_S);
    for (const auto &bytes : {status.last_value, status.last_notified_value}) {
      auto entries = decode_cbor_map(bytes.data(), bytes.size());
      REQUIRE(find_entry(entries, "stop") != nullptr);
      CHECK(find_entry(entries, "stop")->type == CborIntegerType);
      CHECK(find_entry(entries, "stop")->uint_val == static_cast<uint64_t>(i));
      CHECK(find_entry(entries, "stop_reason") == nullptr);
      CHECK(bytes.size() <= TEST_NOTIFY_BUDGET);
    }
  }
}

TEST_CASE("BLE: refresh command decodes and acknowledges on Config", "[ble_refresh]") {
  StorageService storage(*null_cache_ptr, *null_nand_ptr);
  BleService svc(nullptr, storage, default_ble_server);
  MockBleCharacteristic config_char;
  BleServiceTestAccess::set_config_char(svc, &config_char);
  BleServiceTestAccess::set_connected(svc, true);
  uint8_t buf[64];
  const auto len = encode_cmd_cbor(buf, sizeof(buf), "refresh");
  GoSettings settings;
  const auto decoded = BleService::decode_config_write(buf, len, settings);
  REQUIRE(decoded.op == BleConfigOp::Command);
  REQUIRE(decoded.cmd == BleCommand::Refresh);
  CHECK_FALSE(decoded.has_invalid_config_values);
  const char *error = nullptr;
  SECTION("accepted") {}
  SECTION("busy") { error = BLE_VAL_ERR_BUSY; }
  SECTION("tracking") { error = BLE_VAL_ERR_ALREADY_TRACKING; }
  svc.notify_command_result(decoded.cmd, error == nullptr, error);
  const auto entries = decode_cbor_map(config_char.last_notified_value.data(),
                                       config_char.last_notified_value.size());
  REQUIRE(find_entry(entries, "type") != nullptr);
  CHECK(find_entry(entries, "type")->text_val == "cmd_result");
  REQUIRE(find_entry(entries, "cmd") != nullptr);
  CHECK(find_entry(entries, "cmd")->text_val == "refresh");
  REQUIRE(find_entry(entries, "ok") != nullptr);
  CHECK(find_entry(entries, "ok")->bool_val == (error == nullptr));
  if (error) {
    REQUIRE(find_entry(entries, "err") != nullptr);
    CHECK(find_entry(entries, "err")->text_val == error);
  }
}

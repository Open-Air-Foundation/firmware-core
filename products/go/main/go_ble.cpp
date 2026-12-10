/**
 * AirGradient Go — BLE Service implementation
 *
 * GATT setup, CBOR encoding/decoding, NimBLE callbacks, and binary
 * history streaming. GATT registration is excluded under TEST_HOST; advertising,
 * encoding and event handlers use the abstract BLE server interface.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "go_ble.h"

#include "ag_log.h"
#include "go_ble_protocol.h"
#include "go_events.h"
#include "go_storage.h"
#include "go_type_helpers.hpp"

#ifndef TEST_HOST
#include "sdkconfig.h"
#endif
#include "rtos.h"
#include "services/ble_device_information.h"

#include <cbor.h>

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

static constexpr const char *TAG = "BLE";

// Forward declaration — defined in the CBOR decode helpers section.
static const char *ble_command_to_str(BleCommand cmd);

// ---------------------------------------------------------------------------
// GATT UUIDs
// ---------------------------------------------------------------------------

static constexpr const char *DIS_MANUFACTURER = "AirGradient";

static constexpr const char *SERVICE_UUID = "d1c0c0a0-6b48-4b2a-9b1d-59f9f2b0a1e1";
static constexpr const char *MEASURES_CHAR_UUID = "d1c0c0a1-6b48-4b2a-9b1d-59f9f2b0a1e1";
static constexpr const char *STATUS_CHAR_UUID = "d1c0c0a2-6b48-4b2a-9b1d-59f9f2b0a1e1";
static constexpr const char *CONFIG_CHAR_UUID = "d1c0c0a3-6b48-4b2a-9b1d-59f9f2b0a1e1";
static constexpr const char *HISTORY_CHAR_UUID = "d1c0c0a4-6b48-4b2a-9b1d-59f9f2b0a1e1";

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------

// Shorter advertising interval to address Android app connection failures.
static constexpr float ADVERTISING_INTERVAL_MS = 500.0f;

// Advertised name ("AirGradient Go <last4hex>") is computed by the shared
// compute_ble_adv_name() helper (go_ble.h) into BleService::_adv_name.

/// Minimum negotiated MTU below which notifications are suppressed.
static constexpr size_t MIN_USEFUL_MTU = 128;

/// CBOR encoding buffer size — Status, Measures, History, and Config deltas.
static constexpr size_t CBOR_BUF_SIZE = 256;

/// Full Config snapshot (READ) buffer — sized to the 512-byte ATT attribute
/// ceiling that Read-Long can serve, giving the snapshot room to grow.
static constexpr size_t CONFIG_SNAPSHOT_BUF_SIZE = 512;

/// Status delta buffer — fits tracking with stop reason (up to 46 B) and charging (~39 B).
static constexpr size_t STATUS_DELTA_BUF_SIZE = 64;

// NOTIFY single-PDU budget note: every Config/Status notification is bounded at
// the source (single-field config delta, fixed command strings, small status
// delta) so it fits a conservative ~180-byte budget (the 185-byte minimum
// negotiated MTU yields an MTU-3 = 182-byte PDU). This is a correctness
// invariant, enforced by host tests (TEST_NOTIFY_BUDGET in go_ble.tests.cpp),
// not a runtime gate: the device does not track the negotiated MTU, so it never
// drops a payload that a larger MTU could carry. If a payload ever exceeds the
// real negotiated MTU, NimBLE truncates the single PDU; the client detects the
// CBOR decode failure and re-READs the authoritative full snapshot.

/// RoutePointWire: packed binary format, 56 bytes per point.
static constexpr size_t ROUTE_POINT_WIRE_SIZE = 56;
static constexpr size_t MEASUREMENT_WIRE_SIZE = 39;

/// History notification tag bytes.
static constexpr uint8_t HISTORY_TAG_CBOR = 0x00;
static constexpr uint8_t HISTORY_TAG_BINARY = 0x01;

/// Binary data notification header: tag (1) + point_index (2) = 3 bytes.
static constexpr size_t BINARY_HEADER_SIZE = 3;

/// Maximum ATT payload for a single notification (assumes 247-byte MTU).
/// Conservative estimate; actual limit depends on negotiated MTU.
static constexpr size_t MAX_NOTIFY_PAYLOAD = 244;

/// Keep the existing four-record History read/notification batch.
static constexpr uint16_t HISTORY_READ_BATCH = 4;
static constexpr uint32_t NOTIFY_RETRY_DELAY_MS = 1;

/// Maximum number of tracking sessions per BLE History list notification.
/// Three named sessions can use 252 CBOR bytes plus the one-byte History tag.
static constexpr uint16_t SESSIONS_PER_PAGE = 3;

namespace {

uint64_t pm25_correction_algorithm_to_wire(Pm25CorrectionAlgorithm algorithm) {
  switch (algorithm) {
  case Pm25CorrectionAlgorithm::None:
    return 0;
  case Pm25CorrectionAlgorithm::CustomViaPm25Raw:
  case Pm25CorrectionAlgorithm::FactoryCalibration:
    return 2;
  default:
    return 0;
  }
}

uint64_t linear_correction_algorithm_to_wire(LinearCorrectionAlgorithm algorithm) {
  switch (algorithm) {
  case LinearCorrectionAlgorithm::None:
    return 0;
  case LinearCorrectionAlgorithm::Custom:
    return 1;
  }
  return 0;
}

bool pm25_correction_algorithm_from_wire(uint64_t value, Pm25CorrectionAlgorithm &algorithm) {
  switch (value) {
  case 0:
    algorithm = Pm25CorrectionAlgorithm::None;
    return true;
  // ID 1 is reserved for EPA 2021, which Go does not support.
  case 2:
    algorithm = Pm25CorrectionAlgorithm::CustomViaPm25Raw;
    return true;
  default:
    return false;
  }
}

bool linear_correction_algorithm_from_wire(uint64_t value, LinearCorrectionAlgorithm &algorithm) {
  switch (value) {
  case 0:
    algorithm = LinearCorrectionAlgorithm::None;
    return true;
  case 1:
    algorithm = LinearCorrectionAlgorithm::Custom;
    return true;
  default:
    return false;
  }
}

void encode_linear_correction(CborEncoder &map, const LinearCorrection &correction) {
  CborEncoder value;
  cbor_encoder_create_map(&map, &value, 2);

  cbor_encode_text_stringz(&value, BLE_KEY_CORRECTION_SCHEMA);
  cbor_encode_uint(&value, BLE_CORRECTION_SCHEMA_VERSION);
  cbor_encode_text_stringz(&value, BLE_KEY_CORRECTION_VALUES);

  CborEncoder values;
  cbor_encoder_create_array(&value, &values, 3);
  cbor_encode_uint(&values, linear_correction_algorithm_to_wire(correction.algorithm));
  cbor_encode_float(&values, correction.scaling_factor);
  cbor_encode_float(&values, correction.intercept);
  cbor_encoder_close_container(&value, &values);

  cbor_encoder_close_container(&map, &value);
}

void encode_pm25_correction(CborEncoder &map, const Pm25Correction &correction) {
  CborEncoder value;
  cbor_encoder_create_map(&map, &value, 2);

  cbor_encode_text_stringz(&value, BLE_KEY_CORRECTION_SCHEMA);
  cbor_encode_uint(&value, BLE_CORRECTION_SCHEMA_VERSION);
  cbor_encode_text_stringz(&value, BLE_KEY_CORRECTION_VALUES);

  CborEncoder values;
  cbor_encoder_create_array(&value, &values, 4);
  cbor_encode_uint(&values, pm25_correction_algorithm_to_wire(correction.algorithm));
  cbor_encode_float(&values, correction.scaling_factor);
  cbor_encode_float(&values, correction.intercept);
  cbor_encode_uint(&values, 0);
  cbor_encoder_close_container(&value, &values);

  cbor_encoder_close_container(&map, &value);
}

bool decode_route_name(const CborValue &value,
                       char (&name)[BleHistoryDecodeResult::MAX_NAME_BYTES + 1]) {
  using namespace std::string_view_literals;
  if (!cbor_value_is_text_string(&value)) {
    return false;
  }
  size_t length = sizeof(name);
  if (cbor_value_copy_text_string(&value, name, &length, nullptr) != CborNoError ||
      length > BleHistoryDecodeResult::MAX_NAME_BYTES) {
    return false;
  }
  if (cbor_value_validate(&value, CborValidateUtf8) != CborNoError) {
    return false;
  }
  return std::string_view(name, length).find_first_of("\r\n\0"sv) == std::string_view::npos;
}

bool read_uint(CborValue &value, uint64_t &out) {
  return cbor_value_is_unsigned_integer(&value) &&
         cbor_value_get_uint64(&value, &out) == CborNoError;
}

bool read_finite_float(CborValue &value, float &out) {
  if (cbor_value_is_float(&value)) {
    float parsed = 0.0f;
    if (cbor_value_get_float(&value, &parsed) == CborNoError && std::isfinite(parsed)) {
      out = parsed;
      return true;
    }
  } else if (cbor_value_is_double(&value)) {
    double parsed = 0.0;
    if (cbor_value_get_double(&value, &parsed) == CborNoError && std::isfinite(parsed)) {
      const float narrowed = static_cast<float>(parsed);
      if (std::isfinite(narrowed)) {
        out = narrowed;
        return true;
      }
    }
  }
  return false;
}

bool decode_pm25_values(CborValue &value, Pm25Correction &out, bool &invalid) {
  if (!cbor_value_is_array(&value)) {
    invalid = true;
    return false;
  }

  CborValue values;
  if (cbor_value_enter_container(&value, &values) != CborNoError) {
    invalid = true;
    return false;
  }

  uint64_t algorithm = 0;
  if (cbor_value_at_end(&values) || !read_uint(values, algorithm) ||
      !pm25_correction_algorithm_from_wire(algorithm, out.algorithm)) {
    invalid = true;
  }
  if (!cbor_value_at_end(&values)) {
    cbor_value_advance(&values);
  }

  if (cbor_value_at_end(&values) || !read_finite_float(values, out.scaling_factor)) {
    invalid = true;
  }
  if (!cbor_value_at_end(&values)) {
    cbor_value_advance(&values);
  }

  if (cbor_value_at_end(&values) || !read_finite_float(values, out.intercept)) {
    invalid = true;
  }
  if (!cbor_value_at_end(&values)) {
    cbor_value_advance(&values);
  }

  uint64_t flags = 0;
  if (cbor_value_at_end(&values) || !read_uint(values, flags) ||
      (flags & ~BLE_PM25_CORRECTION_ALLOWED_RESERVED_FLAGS) != 0 ||
      (out.algorithm != Pm25CorrectionAlgorithm::CustomViaPm25Raw && flags != 0)) {
    invalid = true;
  }
  if (!cbor_value_at_end(&values)) {
    cbor_value_advance(&values);
  }

  while (!cbor_value_at_end(&values)) {
    invalid = true;
    cbor_value_advance(&values);
  }

  if (cbor_value_leave_container(&value, &values) != CborNoError) {
    invalid = true;
  }

  return true;
}

bool decode_linear_values(CborValue &value, LinearCorrection &out, bool &invalid) {
  if (!cbor_value_is_array(&value)) {
    invalid = true;
    return false;
  }

  CborValue values;
  if (cbor_value_enter_container(&value, &values) != CborNoError) {
    invalid = true;
    return false;
  }

  uint64_t algorithm = 0;
  if (cbor_value_at_end(&values) || !read_uint(values, algorithm) ||
      !linear_correction_algorithm_from_wire(algorithm, out.algorithm)) {
    invalid = true;
  }
  if (!cbor_value_at_end(&values)) {
    cbor_value_advance(&values);
  }

  if (cbor_value_at_end(&values) || !read_finite_float(values, out.scaling_factor)) {
    invalid = true;
  }
  if (!cbor_value_at_end(&values)) {
    cbor_value_advance(&values);
  }

  if (cbor_value_at_end(&values) || !read_finite_float(values, out.intercept)) {
    invalid = true;
  }
  if (!cbor_value_at_end(&values)) {
    cbor_value_advance(&values);
  }

  while (!cbor_value_at_end(&values)) {
    invalid = true;
    cbor_value_advance(&values);
  }

  if (cbor_value_leave_container(&value, &values) != CborNoError) {
    invalid = true;
  }

  return true;
}

bool decode_pm25_correction(CborValue &value, Pm25Correction &out, bool &unknown, bool &invalid) {
  if (!cbor_value_is_map(&value)) {
    invalid = true;
    return false;
  }

  CborValue fields;
  if (cbor_value_enter_container(&value, &fields) != CborNoError) {
    invalid = true;
    return false;
  }

  Pm25Correction parsed{};
  bool schema_seen = false;
  bool values_seen = false;

  while (!cbor_value_at_end(&fields)) {
    if (!cbor_value_is_text_string(&fields)) {
      unknown = true;
      cbor_value_advance(&fields);
      if (!cbor_value_at_end(&fields)) {
        cbor_value_advance(&fields);
      }
      continue;
    }

    bool handled = false;
    bool values_consumed = false;
    if (cbor_value_text_string_equals(&fields, BLE_KEY_CORRECTION_SCHEMA, &handled) ==
            CborNoError &&
        handled) {
      cbor_value_advance(&fields);
      if (schema_seen) {
        invalid = true;
      } else {
        schema_seen = true;
        uint64_t schema = 0;
        if (!read_uint(fields, schema) || schema != BLE_CORRECTION_SCHEMA_VERSION) {
          invalid = true;
        }
      }
    } else if (cbor_value_text_string_equals(&fields, BLE_KEY_CORRECTION_VALUES, &handled) ==
                   CborNoError &&
               handled) {
      cbor_value_advance(&fields);
      if (values_seen) {
        invalid = true;
      } else {
        values_seen = true;
        values_consumed = decode_pm25_values(fields, parsed, invalid);
      }
    } else {
      unknown = true;
      cbor_value_advance(&fields);
    }

    if (values_consumed) {
      continue;
    }
    if (!cbor_value_at_end(&fields)) {
      cbor_value_advance(&fields);
    }
  }

  if (cbor_value_leave_container(&value, &fields) != CborNoError) {
    invalid = true;
  }

  if (!schema_seen || !values_seen) {
    invalid = true;
  }

  if (!unknown && !invalid) {
    out = parsed;
  }
  return true;
}

bool decode_linear_correction(CborValue &value, LinearCorrection &out, bool &unknown,
                              bool &invalid) {
  if (!cbor_value_is_map(&value)) {
    invalid = true;
    return false;
  }

  CborValue fields;
  if (cbor_value_enter_container(&value, &fields) != CborNoError) {
    invalid = true;
    return false;
  }

  LinearCorrection parsed{};
  bool schema_seen = false;
  bool values_seen = false;

  while (!cbor_value_at_end(&fields)) {
    if (!cbor_value_is_text_string(&fields)) {
      unknown = true;
      cbor_value_advance(&fields);
      if (!cbor_value_at_end(&fields)) {
        cbor_value_advance(&fields);
      }
      continue;
    }

    bool handled = false;
    bool values_consumed = false;
    if (cbor_value_text_string_equals(&fields, BLE_KEY_CORRECTION_SCHEMA, &handled) ==
            CborNoError &&
        handled) {
      cbor_value_advance(&fields);
      if (schema_seen) {
        invalid = true;
      } else {
        schema_seen = true;
        uint64_t schema = 0;
        if (!read_uint(fields, schema) || schema != BLE_CORRECTION_SCHEMA_VERSION) {
          invalid = true;
        }
      }
    } else if (cbor_value_text_string_equals(&fields, BLE_KEY_CORRECTION_VALUES, &handled) ==
                   CborNoError &&
               handled) {
      cbor_value_advance(&fields);
      if (values_seen) {
        invalid = true;
      } else {
        values_seen = true;
        values_consumed = decode_linear_values(fields, parsed, invalid);
      }
    } else {
      unknown = true;
      cbor_value_advance(&fields);
    }

    if (values_consumed) {
      continue;
    }
    if (!cbor_value_at_end(&fields)) {
      cbor_value_advance(&fields);
    }
  }

  if (cbor_value_leave_container(&value, &fields) != CborNoError) {
    invalid = true;
  }

  if (!schema_seen || !values_seen) {
    invalid = true;
  }

  if (!unknown && !invalid) {
    out = parsed;
  }
  return true;
}

} // namespace

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

uint16_t BleService::measures_properties() {
  return AgBleProperty::READ | AgBleProperty::NOTIFY | AgBleProperty::READ_AUTHEN;
}

uint16_t BleService::status_properties() {
  // READ = steady-state polling; NOTIFY = urgent tracking transitions
  // (delivery best-effort; Read is authoritative on connect).
  return AgBleProperty::READ | AgBleProperty::NOTIFY | AgBleProperty::READ_AUTHEN;
}

uint16_t BleService::config_properties() {
  return AgBleProperty::READ | AgBleProperty::WRITE | AgBleProperty::NOTIFY |
         AgBleProperty::READ_AUTHEN | AgBleProperty::WRITE_AUTHEN;
}

uint16_t BleService::history_properties() {
  return AgBleProperty::WRITE | AgBleProperty::NOTIFY | AgBleProperty::WRITE_AUTHEN;
}

BleService::BleService(RtosQueueHandle event_queue, StorageService &storage,
                       AgBleServer &ble_server)
    : _event_queue(event_queue), _storage(storage), _server(&ble_server) {}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

#ifndef TEST_HOST

bool BleService::init(const char *serial, const char *model, const char *firmware_version) {
  if (!init_stack_and_register(serial, model, firmware_version)) {
    return false;
  }
  if (start_advertising()) {
    return true;
  }
  deinit();
  return false;
}

bool BleService::init_stack_and_register(const char *serial, const char *model,
                                         const char *firmware_version) {
  if (_initialized) {
    AG_LOGW(TAG, "already initialized");
    return true;
  }

  // Computed once; stored for start_advertising().
  compute_ble_adv_name(serial, _adv_name, sizeof(_adv_name));

  // BLE server is borrowed from the board; the orchestrator guarantees
  // mutual exclusion across operating modes.
  if (!_server->init(_adv_name)) {
    AG_LOGE(TAG, "BLE stack init failed");
    return false;
  }

  _stack_initialized = true;

  // --- Security: Passkey Entry (Display Only) ---
  if (!_server->set_security(AgBleIoCapability::DISPLAY_ONLY, AgBleAuth::BOND | AgBleAuth::MITM)) {
    AG_LOGE(TAG, "set_security failed");
    deinit();
    return false;
  }

  // --- GATT Service ---
  auto *svc = _server->add_service(SERVICE_UUID);
  if (svc == nullptr) {
    AG_LOGE(TAG, "add_service failed");
    deinit();
    return false;
  }

  // --- Characteristics ---

  // Measures: Read + Notify, authenticated to force pairing before subscribe/read.
  _measures_char = svc->add_characteristic(MEASURES_CHAR_UUID, measures_properties());
  if (_measures_char == nullptr) {
    AG_LOGE(TAG, "add Measures characteristic failed");
    deinit();
    return false;
  }

  // Status: Read + Notify, authenticated
  _status_char = svc->add_characteristic(STATUS_CHAR_UUID, status_properties());
  if (_status_char == nullptr) {
    AG_LOGE(TAG, "add Status characteristic failed");
    deinit();
    return false;
  }

  // Config: Read + Write + Notify, authenticated
  _config_char = svc->add_characteristic(CONFIG_CHAR_UUID, config_properties());
  if (_config_char == nullptr) {
    AG_LOGE(TAG, "add Config characteristic failed");
    deinit();
    return false;
  }

  // History: Write + Notify, authenticated
  _history_char = svc->add_characteristic(HISTORY_CHAR_UUID, history_properties());
  if (_history_char == nullptr) {
    AG_LOGE(TAG, "add History characteristic failed");
    deinit();
    return false;
  }

  // --- Write callbacks ---
  _config_char->set_write_callback(
      [this](const uint8_t *data, size_t len) { on_config_write(data, len); });
  _history_char->set_write_callback(
      [this](const uint8_t *data, size_t len) { on_history_write(data, len); });

  // --- Start GATT service ---
  if (!svc->start()) {
    AG_LOGE(TAG, "service start failed");
    deinit();
    return false;
  }

  // Device Information is independent of the provisioning transport.
  const DeviceInformation info{model, serial, firmware_version, DIS_MANUFACTURER};
  constexpr uint16_t properties = AgBleProperty::READ | AgBleProperty::READ_ENC;
  if (!register_device_information(*_server, info, properties)) {
    AG_LOGE(TAG, "Device Information registration failed");
    deinit();
    return false;
  }

  // --- Callbacks ---
  _server->set_connect_callback([this](uint16_t conn_handle) { on_connect(conn_handle); });
  _server->set_disconnect_callback(
      [this](uint16_t conn_handle, int reason) { on_disconnect(conn_handle, reason); });
  _server->set_passkey_display_callback([this](uint32_t passkey) { on_passkey_request(passkey); });
  _server->set_auth_complete_callback([this](uint16_t /*conn_handle*/, bool success) {
    // Drives onboarding via the event. The icon reads live link state in
    // is_authenticated(), so no flag is cached here.
    AG_LOGI(TAG, "auth %s", success ? "OK" : "FAILED");
    Event evt{};
    evt.type = EventType::BleAuthComplete;
    evt.ble_auth_ok = success;
    RTOS::queue_send(_event_queue, &evt);
  });

  AG_LOGI(TAG, "stack init + GATT registered (advertising deferred)");
  return true;
}

#endif // TEST_HOST

bool BleService::start_advertising() {
  if (_initialized) {
    return true;
  }

  // --- Advertising ---
  if (!_server->set_advertising_name(_adv_name)) {
    AG_LOGE(TAG, "set_advertising_name failed");
    return false;
  }

  if (!_server->add_advertised_service_uuid(SERVICE_UUID)) {
    AG_LOGE(TAG, "add_advertised_service_uuid failed");
    return false;
  }

  if (!_server->set_advertising_interval(static_cast<uint32_t>(ADVERTISING_INTERVAL_MS * 1000))) {
    AG_LOGE(TAG, "set_advertising_interval failed");
    return false;
  }

  if (!_server->start_advertising()) {
    AG_LOGE(TAG, "start_advertising failed");
    return false;
  }

  _initialized = true;
  AG_LOGI(TAG, "initialized, advertising as '%s'", _adv_name);
  return true;
}

void BleService::deinit() {
  if (!_initialized && !_stack_initialized) {
    return;
  }

  _connectable.store(false);
  _connected.store(false);
  release_export();

  // _server stays bound — it is borrowed from the board for the service
  // lifetime.  Clearing characteristic pointers prevents stale pointer
  // dereferences if the next owner (e.g. provisioning) rebuilds the GATT
  // table differently.
  _server->deinit();
  _initialized = false;
  _stack_initialized = false;
  _config_write_pending = false;
  _config_write_len = 0;
  _history_write_pending = false;
  _history_write_len = 0;
  _measures_char = nullptr;
  _status_char = nullptr;
  _config_char = nullptr;
  _history_char = nullptr;

  AG_LOGI(TAG, "deinitialized");
}

void BleService::set_disconnect_observer(AgBleDisconnectCallback cb) {
  _disconnect_observer = std::move(cb);
}

bool BleService::delete_all_bonds() {
  // Borrowed server is always bound after ctor; proxy directly.
  const bool ok = _server->delete_all_bonds();
  if (!ok) {
    AG_LOGW(TAG, "delete_all_bonds failed");
  }

  return ok;
}

// ---------------------------------------------------------------------------
// State queries
// ---------------------------------------------------------------------------

bool BleService::is_initialized() const { return _initialized; }

bool BleService::is_connectable() const { return _initialized && _connectable.load(); }

bool BleService::is_connected() const { return _connected.load(); }

bool BleService::set_connectable(bool allowed) {
  const bool changed = _connectable.exchange(allowed) != allowed;
  if (!_initialized || !changed || _connected.load()) {
    return true;
  }
  const bool ok = allowed ? _server->start_advertising() : _server->stop_advertising();
  if (!ok) {
    AG_LOGE(TAG, "failed to change connectable advertising to %d", allowed);
    _connectable.store(!allowed);
  }
  return ok;
}

bool BleService::is_authenticated() const {
  return _connected.load() && _server->is_peer_authenticated();
}

// ---------------------------------------------------------------------------
// NimBLE callbacks (run in NimBLE task context)
// ---------------------------------------------------------------------------

void BleService::on_connect(uint16_t conn_handle) {
  AG_LOGI(TAG, "client connected: handle=%u", conn_handle);
  _connected.store(true);

  // Stop advertising — single connection device.  The borrowed server is
  // always bound; the NimBLE callback would not have fired otherwise.
  _server->stop_advertising();

  Event evt{};
  evt.type = EventType::BleConnected;
  RTOS::queue_send(_event_queue, &evt);
}

void BleService::on_disconnect(uint16_t conn_handle, int reason) {
  AG_LOGI(TAG, "client disconnected: handle=%u reason=%d", conn_handle, reason);

  // Fan out to the observer FIRST so an in-flight OTA aborts synchronously,
  // before advertising restarts. BleService keeps sole ownership of the slot.
  if (_disconnect_observer) {
    _disconnect_observer(conn_handle, reason);
  }

  _connected.store(false);

  // The transfer or application-task disconnect handler releases storage ownership.
  _export_active.store(false);

  if (_connectable.load()) {
    _server->start_advertising();
  }

  Event evt{};
  evt.type = EventType::BleDisconnected;
  RTOS::queue_send(_event_queue, &evt);
}

void BleService::on_config_write(const uint8_t *data, size_t len) {
  if (data == nullptr || len == 0 || len > WRITE_BUF_SIZE) {
    AG_LOGW(TAG, "config write: invalid length %u", static_cast<unsigned>(len));
    return;
  }

  _config_write_mutex.lock();
  memcpy(_config_write_buf, data, len);
  _config_write_len = len;
  _config_write_pending = true;
  _config_write_mutex.unlock();

  Event evt{};
  evt.type = EventType::BleConfigWrite;
  RTOS::queue_send(_event_queue, &evt);
}

void BleService::on_history_write(const uint8_t *data, size_t len) {
  if (data == nullptr || len == 0 || len > WRITE_BUF_SIZE) {
    AG_LOGW(TAG, "history write: invalid length %u", static_cast<unsigned>(len));
    return;
  }

  _history_write_mutex.lock();
  memcpy(_history_write_buf, data, len);
  _history_write_len = len;
  _history_write_pending = true;
  _history_write_mutex.unlock();

  Event evt{};
  evt.type = EventType::BleHistoryWrite;
  RTOS::queue_send(_event_queue, &evt);
}

void BleService::on_passkey_request(uint32_t passkey) {
  AG_LOGI(TAG, "passkey display: %06" PRIu32, passkey);

  Event evt{};
  evt.type = EventType::BlePairingRequest;
  evt.ble_passkey = passkey;
  RTOS::queue_send(_event_queue, &evt);
}

// ---------------------------------------------------------------------------
// Pending write retrieval (called by orchestrator task)
// ---------------------------------------------------------------------------

bool BleService::has_pending_writes() {
  _config_write_mutex.lock();
  const bool config_pending = _config_write_pending;
  _config_write_mutex.unlock();
  _history_write_mutex.lock();
  const bool history_pending = _history_write_pending;
  _history_write_mutex.unlock();
  return config_pending || history_pending;
}

size_t BleService::take_pending_config_write(uint8_t *buf, size_t buf_size) {
  _config_write_mutex.lock();
  if (!_config_write_pending) {
    _config_write_mutex.unlock();
    return 0;
  }
  size_t len = std::min(_config_write_len, buf_size);
  memcpy(buf, _config_write_buf, len);
  _config_write_pending = false;
  _config_write_len = 0;
  _config_write_mutex.unlock();
  return len;
}

size_t BleService::take_pending_history_write(uint8_t *buf, size_t buf_size) {
  _history_write_mutex.lock();
  if (!_history_write_pending) {
    _history_write_mutex.unlock();
    return 0;
  }
  size_t len = std::min(_history_write_len, buf_size);
  memcpy(buf, _history_write_buf, len);
  _history_write_pending = false;
  _history_write_len = 0;
  _history_write_mutex.unlock();
  return len;
}

// ---------------------------------------------------------------------------
// Data output: Measures
// ---------------------------------------------------------------------------

void BleService::notify_measures(const MeasuresAGo &measures, const GpsData &gps,
                                 time_t timestamp) {
  if (_measures_char == nullptr) {
    return;
  }

  uint8_t buf[CBOR_BUF_SIZE];
  size_t len = encode_measures(buf, sizeof(buf), measures, gps, timestamp);
  if (len == 0) {
    AG_LOGW(TAG, "measures encode failed");
    return;
  }

  _measures_char->set_value(buf, len);

  if (_connected.load()) {
    _measures_char->notify();
  }
}

// ---------------------------------------------------------------------------
// Data output: Status
// ---------------------------------------------------------------------------

void BleService::update_status(const PowerSnapshot &power, const GpsData &gps, uint32_t session_id,
                               TrackingState tracking_state, uint32_t remaining_minutes) {
  if (_status_char == nullptr) {
    return;
  }

  uint8_t buf[CBOR_BUF_SIZE];
  size_t len =
      encode_status(buf, sizeof(buf), power, gps, session_id, tracking_state, remaining_minutes);
  if (len == 0) {
    AG_LOGW(TAG, "status encode failed");
    return;
  }

  _status_char->set_value(buf, len);
}

void BleService::notify_tracking_status(const PowerSnapshot &power, const GpsData &gps,
                                        uint32_t session_id, TrackingState tracking_state,
                                        uint32_t remaining_minutes) {
  // Refresh the full Status snapshot through the sole writer (READ stays full).
  update_status(power, gps, session_id, tracking_state, remaining_minutes);

  if (!_connected.load() || _status_char == nullptr) {
    return;
  }

  // NOTIFY carries the tracking transition delta ({tracking, session, trk, stop, rem_min}).
  uint8_t delta[STATUS_DELTA_BUF_SIZE];
  size_t len =
      encode_status_transition(delta, sizeof(delta), session_id, tracking_state, remaining_minutes);
  if (len == 0) {
    return; // encoder overflow guard (logged in encode_status_transition)
  }
  _status_char->notify(delta, len);
}

void BleService::notify_charging_status(const PowerSnapshot &power, const GpsData &gps,
                                        uint32_t session_id, TrackingState tracking_state,
                                        uint32_t remaining_minutes) {
  // Refresh the full Status snapshot through the sole writer (READ stays full).
  update_status(power, gps, session_id, tracking_state, remaining_minutes);

  if (!_connected.load() || _status_char == nullptr) {
    return;
  }

  // Power delta only; keys disjoint from the tracking delta, so no "type".
  uint8_t delta[STATUS_DELTA_BUF_SIZE];
  size_t len = encode_status_charging(delta, sizeof(delta), power);
  if (len == 0) {
    return; // encoder overflow guard
  }
  _status_char->notify(delta, len);
}

void BleService::notify_disconnect(BleDiscReason reason) {
  if (!_connected.load() || _status_char == nullptr) {
    return;
  }

  // NOTIFY-only: the `disc` key never enters the READ snapshot, so this never
  // touches the stored value. Best-effort; the caller settles before teardown.
  uint8_t delta[STATUS_DELTA_BUF_SIZE];
  size_t len = encode_status_disc(delta, sizeof(delta), reason);
  if (len == 0) {
    return; // encoder overflow guard
  }
  _status_char->notify(delta, len);
}

// ---------------------------------------------------------------------------
// Data output: Config
// ---------------------------------------------------------------------------

void BleService::update_config(const GoSettings &settings) {
  if (_config_char == nullptr) {
    return;
  }

  // Full snapshot — buffer sized to the 512-byte ATT ceiling for Read-Long.
  uint8_t buf[CONFIG_SNAPSHOT_BUF_SIZE];
  size_t len = encode_config(buf, sizeof(buf), settings);
  if (len == 0) {
    AG_LOGW(TAG, "config encode failed");
    return;
  }

  _config_char->set_value(buf, len);
}

void BleService::notify_config(const GoSettings &prev, const GoSettings &cur) {
  // Sole writer of the stored snapshot (READ) — refresh before any delta goes
  // out, closing the READ-vs-notify race without call-site ordering.
  update_config(cur);

  if (!_connected.load() || _config_char == nullptr) {
    return;
  }

  // NOTIFY carries only the delta; the stored READ value stays the full snapshot.
  uint8_t buf[CBOR_BUF_SIZE];
  size_t len = encode_config_delta(buf, sizeof(buf), prev, cur);
  if (len == 0) {
    return; // no BLE-visible change, or encoder overflow (logged by the encoder)
  }
  _config_char->notify(buf, len);
}

void BleService::notify_command_result(BleCommand cmd, bool success, const char *error) {
  if (!_connected.load() || _config_char == nullptr) {
    return;
  }

  uint8_t buf[CBOR_BUF_SIZE];
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);

  CborEncoder map;
  size_t map_len = 3; // type, cmd, ok
  if (!success && error != nullptr) {
    map_len = 4; // + err
  }
  cbor_encoder_create_map(&encoder, &map, map_len);

  cbor_encode_text_stringz(&map, BLE_KEY_TYPE);
  cbor_encode_text_stringz(&map, BLE_VAL_TYPE_CMD_RESULT);

  cbor_encode_text_stringz(&map, BLE_KEY_CMD);
  cbor_encode_text_stringz(&map, ble_command_to_str(cmd));

  cbor_encode_text_stringz(&map, BLE_KEY_OK);
  cbor_encode_boolean(&map, success);

  if (!success && error != nullptr) {
    cbor_encode_text_stringz(&map, BLE_KEY_ERR);
    cbor_encode_text_stringz(&map, error);
  }

  cbor_encoder_close_container(&encoder, &map);

  if (cbor_encoder_get_extra_bytes_needed(&encoder) != 0) {
    AG_LOGW(TAG, "cmd_result encode overflow");
    return;
  }
  size_t len = cbor_encoder_get_buffer_size(&encoder, buf);
  // notify(data, len) leaves the Config stored value as the full snapshot.
  _config_char->notify(buf, len);
}

void BleService::notify_command_progress(BleCommand cmd) {
  if (!_connected.load() || _config_char == nullptr) {
    return;
  }

  uint8_t buf[CBOR_BUF_SIZE];
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);

  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, 2);

  cbor_encode_text_stringz(&map, BLE_KEY_TYPE);
  cbor_encode_text_stringz(&map, BLE_VAL_TYPE_CMD_PROGRESS);

  cbor_encode_text_stringz(&map, BLE_KEY_CMD);
  cbor_encode_text_stringz(&map, ble_command_to_str(cmd));

  cbor_encoder_close_container(&encoder, &map);

  if (cbor_encoder_get_extra_bytes_needed(&encoder) != 0) {
    AG_LOGW(TAG, "cmd_progress encode overflow");
    return;
  }
  size_t len = cbor_encoder_get_buffer_size(&encoder, buf);
  // notify(data, len) leaves the Config stored value as the full snapshot.
  _config_char->notify(buf, len);
}

// ---------------------------------------------------------------------------
// History: session list
// ---------------------------------------------------------------------------

void BleService::handle_history_list() {
  if (!is_authenticated()) {
    return;
  }
  if (_history_char == nullptr) {
    return;
  }

  // Read session list from storage (heap-allocated, no hard cap)
  uint16_t session_count = _storage.session_count();
  std::vector<uint32_t> session_ids(session_count);
  if (session_count > 0) {
    session_count = _storage.list_sessions(session_ids.data(), session_count);
  }

  // Paginate: send one CBOR notification per page
  uint16_t total_pages =
      session_count > 0 ? (session_count + SESSIONS_PER_PAGE - 1) / SESSIONS_PER_PAGE : 1;

  for (uint16_t page = 0; page < total_pages && _connected.load(); page++) {
    uint16_t start = page * SESSIONS_PER_PAGE;
    uint16_t page_count = std::min(static_cast<uint16_t>(SESSIONS_PER_PAGE),
                                   static_cast<uint16_t>(session_count - start));

    // Encode: {"type":"sessions","sessions":[...],"pg":N,"tpg":N,"cnt":N}
    uint8_t buf[CBOR_BUF_SIZE];
    CborEncoder encoder;
    cbor_encoder_init(&encoder, buf, sizeof(buf), 0);

    CborEncoder map;
    cbor_encoder_create_map(&encoder, &map, 5);

    cbor_encode_text_stringz(&map, BLE_KEY_TYPE);
    cbor_encode_text_stringz(&map, BLE_VAL_TYPE_SESSIONS);

    cbor_encode_text_stringz(&map, BLE_KEY_SESSIONS);
    CborEncoder arr;
    cbor_encoder_create_array(&map, &arr, page_count);

    for (uint16_t i = 0; i < page_count; i++) {
      uint16_t idx = start + i;
      CborEncoder sess_map;
      char name[BleHistoryDecodeResult::MAX_NAME_BYTES + 1];
      const bool named =
          _storage.read_route_name(session_ids[idx], name, sizeof(name)) && name[0] != '\0';
      cbor_encoder_create_map(&arr, &sess_map, named ? 4 : 3);
      if (named) {
        cbor_encode_text_stringz(&sess_map, BLE_KEY_NAME);
        cbor_encode_text_stringz(&sess_map, name);
      }

      cbor_encode_text_stringz(&sess_map, BLE_KEY_ID);
      cbor_encode_uint(&sess_map, session_ids[idx]);

      cbor_encode_text_stringz(&sess_map, BLE_KEY_PTS);
      uint32_t pts = _storage.get_session_point_count(session_ids[idx]);
      cbor_encode_uint(&sess_map, pts);

      cbor_encode_text_stringz(&sess_map, BLE_KEY_TS);
      time_t start_ts = _storage.get_session_start_time(session_ids[idx]);
      cbor_encode_uint(&sess_map, static_cast<uint64_t>(start_ts));

      cbor_encoder_close_container(&arr, &sess_map);
    }

    cbor_encoder_close_container(&map, &arr);

    cbor_encode_text_stringz(&map, BLE_KEY_PG);
    cbor_encode_uint(&map, static_cast<uint64_t>(page + 1));

    cbor_encode_text_stringz(&map, BLE_KEY_TPG);
    cbor_encode_uint(&map, static_cast<uint64_t>(total_pages));

    cbor_encode_text_stringz(&map, BLE_KEY_CNT);
    cbor_encode_uint(&map, static_cast<uint64_t>(session_count));

    cbor_encoder_close_container(&encoder, &map);

    if (cbor_encoder_get_extra_bytes_needed(&encoder) != 0) {
      AG_LOGW(TAG, "session list encode overflow");
      return;
    }
    size_t len = cbor_encoder_get_buffer_size(&encoder, buf);
    if (!send_history_cbor(buf, len)) {
      return;
    }
  }
}

// ---------------------------------------------------------------------------
// History: start download
// ---------------------------------------------------------------------------

void BleService::handle_history_start(uint32_t session_id) {
  if (!is_authenticated()) {
    return;
  }
  release_export();
  if (!_storage.route_file_exists(session_id)) {
    notify_history_error(BLE_VAL_ERR_SESSION_NOT_FOUND);
    return;
  }
  begin_export(session_id, _storage.get_session_point_count(session_id), false);
}

void BleService::handle_history_fill(const uint32_t *indices, size_t count) {
  if (!is_authenticated()) {
    return;
  }
  if (!export_active()) {
    notify_history_error(BLE_VAL_ERR_NO_ACTIVE_DOWNLOAD);
    return;
  }
  if ((count != 0 && indices == nullptr) || count > BleHistoryDecodeResult::MAX_FILL_POINTS) {
    notify_history_error("invalid_index");
    return;
  }
  if (_export_measurements) {
    for (size_t i = 0; i < count; ++i) {
      if (indices[i] >= _export_total) {
        notify_history_error("invalid_index");
        return;
      }
    }
  }

  uint32_t sent = 0;
  for (size_t i = 0; i < count && export_active() && _connected.load(); ++i) {
    uint8_t wire[ROUTE_POINT_WIRE_SIZE];
    size_t length = ROUTE_POINT_WIRE_SIZE;
    if (_export_measurements) {
      MeasurementLogRecord record{};
      if (!_storage.read_measurement(_export_session_id, indices[i], record)) {
        notify_history_error(BLE_VAL_ERR_FLASH_ERROR);
        release_export();
        return;
      }
      measurement_to_wire(record, wire);
      length = MEASUREMENT_WIRE_SIZE;
    } else {
      RoutePoint point{};
      if (_storage.read_route_points(_export_session_id, indices[i], &point, 1) == 0) {
        AG_LOGW(TAG, "fill: could not read point %" PRIu32, indices[i]);
        continue;
      }
      route_point_to_wire(point, wire);
    }
    if (!send_history_binary(static_cast<uint16_t>(indices[i]), wire, length)) {
      release_export();
      return;
    }
    ++sent;
  }
  send_history_done(sent);
}

void BleService::handle_history_end() {
  release_export();

  if (_history_char == nullptr) {
    return;
  }

  // Send "ended" CBOR response
  uint8_t buf[CBOR_BUF_SIZE];
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, 1);
  cbor_encode_text_stringz(&map, BLE_KEY_TYPE);
  cbor_encode_text_stringz(&map, BLE_VAL_TYPE_ENDED);
  cbor_encoder_close_container(&encoder, &map);
  size_t len = cbor_encoder_get_buffer_size(&encoder, buf);
  send_history_cbor(buf, len);
}

void BleService::handle_history_delete(uint32_t session_id) {
  if (!is_authenticated()) {
    return;
  }
  if (_history_char == nullptr) {
    return;
  }

  if (!_storage.route_file_exists(session_id)) {
    notify_history_error(BLE_VAL_ERR_SESSION_NOT_FOUND);
    return;
  }

  // End any active export for this session
  if (!_export_measurements && _export_active && _export_session_id == session_id) {
    release_export();
  }

  // Delete the route file
  if (!_storage.delete_route(session_id)) {
    notify_history_error(BLE_VAL_ERR_DELETE_FAILED);
    return;
  }

  notify_history_session(BLE_VAL_TYPE_DELETED, session_id);
}

void BleService::handle_history_set_name(uint32_t session_id, const char *name) {
  if (!is_authenticated() || _history_char == nullptr) {
    return;
  }
  if (!_storage.route_file_exists(session_id)) {
    notify_history_error(BLE_VAL_ERR_SESSION_NOT_FOUND);
    return;
  }
  if (!_storage.set_route_name(session_id, name)) {
    notify_history_error(BLE_VAL_ERR_FLASH_ERROR);
    return;
  }
  notify_history_session(BLE_VAL_TYPE_NAME_SET, session_id);
}

void BleService::notify_history_session(const char *type, uint32_t session_id) {
  uint8_t buf[CBOR_BUF_SIZE];
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, 2);
  cbor_encode_text_stringz(&map, BLE_KEY_TYPE);
  cbor_encode_text_stringz(&map, type);
  cbor_encode_text_stringz(&map, BLE_KEY_SESSION);
  cbor_encode_uint(&map, session_id);
  cbor_encoder_close_container(&encoder, &map);
  size_t len = cbor_encoder_get_buffer_size(&encoder, buf);
  send_history_cbor(buf, len);
}

void BleService::notify_history_error(const char *err) {
  if (_history_char == nullptr || err == nullptr) {
    return;
  }

  uint8_t buf[CBOR_BUF_SIZE];
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, 2);
  cbor_encode_text_stringz(&map, BLE_KEY_TYPE);
  cbor_encode_text_stringz(&map, BLE_VAL_TYPE_ERROR);
  cbor_encode_text_stringz(&map, BLE_KEY_ERR);
  cbor_encode_text_stringz(&map, err);
  cbor_encoder_close_container(&encoder, &map);
  size_t len = cbor_encoder_get_buffer_size(&encoder, buf);
  send_history_cbor(buf, len);
}

// ---------------------------------------------------------------------------
// History: notification helpers
// ---------------------------------------------------------------------------

bool BleService::send_history_cbor(const uint8_t *cbor_data, size_t cbor_len) {
  if (_history_char == nullptr || cbor_len == 0) {
    return false;
  }

  // Prepend tag byte 0x00
  uint8_t tagged[CBOR_BUF_SIZE + 1];
  tagged[0] = HISTORY_TAG_CBOR;
  size_t total = 1 + cbor_len;
  if (total > sizeof(tagged)) {
    AG_LOGW(TAG, "history CBOR too large: %u bytes", static_cast<unsigned>(total));
    return false;
  }
  memcpy(&tagged[1], cbor_data, cbor_len);

  if (!_history_char->set_value(tagged, total)) {
    return false;
  }

  while (is_authenticated()) {
    if (_history_char->notify()) {
      return true;
    }
    RTOS::delay_ms(NOTIFY_RETRY_DELAY_MS);
  }
  return false;
}

bool BleService::send_history_binary(uint16_t first_point_index, const uint8_t *data,
                                     size_t data_len) {
  if (_history_char == nullptr || data_len == 0) {
    return false;
  }

  // Build notification: [tag] [uint16_le index] [data...]
  uint8_t packet[MAX_NOTIFY_PAYLOAD];
  size_t total = BINARY_HEADER_SIZE + data_len;
  if (total > sizeof(packet)) {
    AG_LOGW(TAG, "history binary too large: %u bytes", static_cast<unsigned>(total));
    return false;
  }

  packet[0] = HISTORY_TAG_BINARY;
  // Little-endian uint16
  packet[1] = static_cast<uint8_t>(first_point_index & 0xFF);
  packet[2] = static_cast<uint8_t>((first_point_index >> 8) & 0xFF);
  memcpy(&packet[BINARY_HEADER_SIZE], data, data_len);

  if (!_history_char->set_value(packet, total)) {
    return false;
  }

  while (is_authenticated()) {
    if (_history_char->notify()) {
      return true;
    }
    RTOS::delay_ms(NOTIFY_RETRY_DELAY_MS);
  }
  return false;
}

// ---------------------------------------------------------------------------
// RoutePointWire conversion
// ---------------------------------------------------------------------------

void BleService::route_point_to_wire(const RoutePoint &point, uint8_t *out) {
  // 56 bytes, packed little-endian.
  // Use memcpy for type-punning safety (platform is little-endian on ESP32).

  size_t offset = 0;

  auto write_u32 = [&](uint32_t v) {
    memcpy(out + offset, &v, sizeof(v));
    offset += sizeof(v);
  };
  auto write_f64 = [&](double v) {
    memcpy(out + offset, &v, sizeof(v));
    offset += sizeof(v);
  };
  auto write_f32 = [&](float v) {
    memcpy(out + offset, &v, sizeof(v));
    offset += sizeof(v);
  };
  auto write_u8 = [&](uint8_t v) { out[offset++] = v; };

  // timestamp (4)
  write_u32(static_cast<uint32_t>(point.timestamp));

  // GPS position
  if (is_latitude_valid(point.gps.position.latitude)) {
    write_f64(point.gps.position.latitude);
  } else {
    write_f64(GPS_LATITUDE_INVALID);
  }

  if (is_longitude_valid(point.gps.position.longitude)) {
    write_f64(point.gps.position.longitude);
  } else {
    write_f64(GPS_LONGITUDE_INVALID);
  }

  // altitude (4)
  if (is_altitude_valid(point.gps.altitude_m)) {
    write_f32(point.gps.altitude_m);
  } else {
    write_f32(GPS_ALTITUDE_INVALID);
  }

  // gps_fix (1)
  write_u8(static_cast<uint8_t>(point.gps.fix.fix_type));

  history_sensors_to_wire(point.sensors, point.battery_percentage, out + offset);
}

void BleService::history_sensors_to_wire(const MeasuresAGo &sensors, float battery_percentage,
                                         uint8_t *out) {
  size_t offset = 0;
  auto write_f32 = [&](float v) {
    memcpy(out + offset, &v, sizeof(v));
    offset += sizeof(v);
  };
  auto write_i16 = [&](int16_t v) {
    memcpy(out + offset, &v, sizeof(v));
    offset += sizeof(v);
  };
  auto write_u8 = [&](uint8_t v) { out[offset++] = v; };

  // Sensor data — use sentinel values for invalid fields
  const auto &th = sensors.temp_hum_a;
  write_f32(th.is_temp_valid() ? th.temperature : MeasuresInvalid::TEMPERATURE);
  write_f32(th.is_hum_valid() ? th.humidity : MeasuresInvalid::HUMIDITY);

  const auto &pm = sensors.pm_a;
  write_f32(pm.is_pm_01_valid() ? pm.pm_01 : MeasuresInvalid::PM);
  write_f32(pm.is_pm_25_valid() ? pm.pm_25 : MeasuresInvalid::PM);
  write_f32(pm.is_pm_10_valid() ? pm.pm_10 : MeasuresInvalid::PM);

  const auto &co2 = sensors.co2;
  write_i16(co2.is_valid() ? static_cast<int16_t>(co2.co2) : static_cast<int16_t>(-1));

  const auto &tvoc_nox = sensors.tvoc_nox;
  write_i16(tvoc_nox.is_tvoc_index_valid() ? static_cast<int16_t>(tvoc_nox.tvoc_index)
                                           : static_cast<int16_t>(-1));
  write_i16(tvoc_nox.is_nox_index_valid() ? static_cast<int16_t>(tvoc_nox.nox_index)
                                          : static_cast<int16_t>(-1));

  // pressure (4)
  const auto &pres = sensors.pressure;
  write_f32(pres.is_pressure_valid() ? pres.pressure : MeasuresInvalid::PRESSURE);

  // battery_percentage (1) — 0–100 valid, 255 = invalid
  write_u8(battery_percentage >= 0.0f ? static_cast<uint8_t>(battery_percentage)
                                      : static_cast<uint8_t>(255));
}

// ---------------------------------------------------------------------------
// CBOR encoding: Measures
// ---------------------------------------------------------------------------

size_t BleService::encode_measures(uint8_t *buf, size_t buf_size, const MeasuresAGo &m,
                                   const GpsData &gps, time_t ts) {
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, buf_size, 0);

  // Count fields to determine map size (ts is always present)
  size_t field_count = 1; // "ts"

  const auto &th = m.temp_hum_a;
  if (th.is_temp_valid())
    field_count++;
  if (th.is_hum_valid())
    field_count++;

  const auto &pm = m.pm_a;
  if (pm.is_pm_01_valid())
    field_count++;
  if (pm.is_pm_25_valid())
    field_count++;
  if (pm.is_pm_10_valid())
    field_count++;

  if (m.co2.is_valid())
    field_count++;
  if (m.tvoc_nox.is_tvoc_index_valid())
    field_count++;
  if (m.tvoc_nox.is_nox_index_valid())
    field_count++;

  if (m.pressure.is_pressure_valid())
    field_count++;

  // GPS fields are only included when tracking (indicated by fix type check).
  // The caller (orchestrator) calls notify_measures() on every SensorDataReady;
  // we check fix availability as a defensive guard.
  // GPS fields: lat, lon, alt, fix, sat — always included as a group when tracking.
  bool include_gps = is_fix_valid(gps.fix);
  if (include_gps) {
    // lat, lon conditionally based on validity
    if (is_latitude_valid(gps.position.latitude))
      field_count++;
    if (is_longitude_valid(gps.position.longitude))
      field_count++;
    if (is_altitude_valid(gps.altitude_m))
      field_count++;
    field_count++; // "fix" (always when GPS included)
    field_count++; // "sat" (always when GPS included)
  }

  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, field_count);

  // Sensor fields — omit invalid
  if (th.is_temp_valid()) {
    cbor_encode_text_stringz(&map, BLE_KEY_TEMP);
    cbor_encode_float(&map, th.temperature);
  }
  if (th.is_hum_valid()) {
    cbor_encode_text_stringz(&map, BLE_KEY_HUM);
    cbor_encode_float(&map, th.humidity);
  }

  if (pm.is_pm_01_valid()) {
    cbor_encode_text_stringz(&map, BLE_KEY_PM1);
    cbor_encode_float(&map, pm.pm_01);
  }
  if (pm.is_pm_25_valid()) {
    cbor_encode_text_stringz(&map, BLE_KEY_PM25);
    cbor_encode_float(&map, pm.pm_25);
  }
  if (pm.is_pm_10_valid()) {
    cbor_encode_text_stringz(&map, BLE_KEY_PM10);
    cbor_encode_float(&map, pm.pm_10);
  }

  if (m.co2.is_valid()) {
    cbor_encode_text_stringz(&map, BLE_KEY_CO2);
    cbor_encode_uint(&map, static_cast<uint64_t>(m.co2.co2));
  }

  if (m.tvoc_nox.is_tvoc_index_valid()) {
    cbor_encode_text_stringz(&map, BLE_KEY_TVOC);
    cbor_encode_uint(&map, static_cast<uint64_t>(m.tvoc_nox.tvoc_index));
  }
  if (m.tvoc_nox.is_nox_index_valid()) {
    cbor_encode_text_stringz(&map, BLE_KEY_NOX);
    cbor_encode_uint(&map, static_cast<uint64_t>(m.tvoc_nox.nox_index));
  }

  if (m.pressure.is_pressure_valid()) {
    cbor_encode_text_stringz(&map, BLE_KEY_PRES);
    cbor_encode_float(&map, m.pressure.pressure);
  }

  // GPS fields (only when tracking / fix valid)
  if (include_gps) {
    if (is_latitude_valid(gps.position.latitude)) {
      cbor_encode_text_stringz(&map, BLE_KEY_LAT);
      cbor_encode_double(&map, gps.position.latitude);
    }
    if (is_longitude_valid(gps.position.longitude)) {
      cbor_encode_text_stringz(&map, BLE_KEY_LON);
      cbor_encode_double(&map, gps.position.longitude);
    }
    if (is_altitude_valid(gps.altitude_m)) {
      cbor_encode_text_stringz(&map, BLE_KEY_ALT);
      cbor_encode_float(&map, gps.altitude_m);
    }
    cbor_encode_text_stringz(&map, BLE_KEY_FIX);
    cbor_encode_uint(&map, static_cast<uint64_t>(gps.fix.fix_type));

    cbor_encode_text_stringz(&map, BLE_KEY_SAT);
    cbor_encode_uint(&map, static_cast<uint64_t>(is_satellite_count_valid(gps.fix.satellite_count)
                                                     ? gps.fix.satellite_count
                                                     : 0));
  }

  // Timestamp is always present
  cbor_encode_text_stringz(&map, BLE_KEY_TS);
  cbor_encode_uint(&map, static_cast<uint64_t>(ts));

  cbor_encoder_close_container(&encoder, &map);

  return cbor_encoder_get_buffer_size(&encoder, buf);
}

// ---------------------------------------------------------------------------
// CBOR encoding: Status
// ---------------------------------------------------------------------------

static void encode_tracking_fields(CborEncoder &map, uint32_t session_id,
                                   TrackingState tracking_state, TrackingStopReason stop_reason,
                                   uint32_t remaining_minutes) {
  cbor_encode_text_stringz(&map, BLE_KEY_TRACKING);
  cbor_encode_boolean(&map, tracking_session_active(tracking_state));

  cbor_encode_text_stringz(&map, BLE_KEY_SESSION);
  cbor_encode_uint(&map, session_id);

  cbor_encode_text_stringz(&map, BLE_KEY_TRACKING_STATE);
  cbor_encode_uint(&map, static_cast<uint8_t>(tracking_state));
  cbor_encode_text_stringz(&map, BLE_KEY_STOP_REASON);
  cbor_encode_uint(&map, static_cast<uint8_t>(stop_reason));
  cbor_encode_text_stringz(&map, BLE_KEY_REMAINING_MIN);
  if (remaining_minutes == TRACKING_TIME_INVALID_S) {
    cbor_encode_null(&map);
  } else {
    cbor_encode_uint(&map, remaining_minutes);
  }
}

size_t BleService::encode_status(uint8_t *buf, size_t buf_size, const PowerSnapshot &power,
                                 const GpsData &gps, uint32_t session_id,
                                 TrackingState tracking_state, uint32_t remaining_minutes) {
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, buf_size, 0);

  // All 12 keys are always present. Firmware version is intentionally not
  // exposed here; it lives only in DIS Firmware Revision (0x2A26).
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, 12);

  cbor_encode_text_stringz(&map, BLE_KEY_GPS_FIX);
  cbor_encode_uint(&map, static_cast<uint64_t>(gps.fix.fix_type));

  cbor_encode_text_stringz(&map, BLE_KEY_GPS_SAT);
  cbor_encode_uint(&map, static_cast<uint64_t>(is_satellite_count_valid(gps.fix.satellite_count)
                                                   ? gps.fix.satellite_count
                                                   : 0));

  cbor_encode_text_stringz(&map, BLE_KEY_BAT_PCT);
  cbor_encode_uint(&map, static_cast<uint64_t>(power.battery_percentage >= 0.0f
                                                   ? static_cast<uint32_t>(power.battery_percentage)
                                                   : 0));

  cbor_encode_text_stringz(&map, BLE_KEY_BAT_V);
  cbor_encode_float(&map, power.battery_voltage >= 0.0f ? power.battery_voltage : 0.0f);

  cbor_encode_text_stringz(&map, BLE_KEY_CHARGING);
  cbor_encode_text_stringz(&map, charging_state_to_str(power.charging_status));

  encode_tracking_fields(map, session_id, tracking_state, _stop_reason, remaining_minutes);

  cbor_encode_text_stringz(&map, BLE_KEY_FLASH_KB);
  cbor_encode_uint(&map, _storage.total_capacity_kb());

  cbor_encode_text_stringz(&map, BLE_KEY_USED_KB);
  cbor_encode_uint(&map, _storage.used_kb());

  cbor_encoder_close_container(&encoder, &map);

  if (cbor_encoder_get_extra_bytes_needed(&encoder) != 0) {
    AG_LOGW(TAG, "status encode overflow");
    return 0;
  }
  return cbor_encoder_get_buffer_size(&encoder, buf);
}

size_t BleService::encode_status_transition(uint8_t *buf, size_t buf_size, uint32_t session_id,
                                            TrackingState tracking_state,
                                            uint32_t remaining_minutes) {
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, buf_size, 0);

  // Tracking delta includes the reason for the most recent stop.
  // No "type" — the Status characteristic carries only status notifications.
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, 5);

  encode_tracking_fields(map, session_id, tracking_state, _stop_reason, remaining_minutes);

  cbor_encoder_close_container(&encoder, &map);

  if (cbor_encoder_get_extra_bytes_needed(&encoder) != 0) {
    AG_LOGW(TAG, "status transition encode overflow");
    return 0;
  }
  return cbor_encoder_get_buffer_size(&encoder, buf);
}

size_t BleService::encode_status_charging(uint8_t *buf, size_t buf_size,
                                          const PowerSnapshot &power) {
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, buf_size, 0);

  // 3-key power delta; same clamping as encode_status().
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, 3);

  cbor_encode_text_stringz(&map, BLE_KEY_CHARGING);
  cbor_encode_text_stringz(&map, charging_state_to_str(power.charging_status));

  cbor_encode_text_stringz(&map, BLE_KEY_BAT_PCT);
  cbor_encode_uint(&map, static_cast<uint64_t>(power.battery_percentage >= 0.0f
                                                   ? static_cast<uint32_t>(power.battery_percentage)
                                                   : 0));

  cbor_encode_text_stringz(&map, BLE_KEY_BAT_V);
  cbor_encode_float(&map, power.battery_voltage >= 0.0f ? power.battery_voltage : 0.0f);

  cbor_encoder_close_container(&encoder, &map);

  if (cbor_encoder_get_extra_bytes_needed(&encoder) != 0) {
    AG_LOGW(TAG, "status charging encode overflow");
    return 0;
  }
  return cbor_encoder_get_buffer_size(&encoder, buf);
}

size_t BleService::encode_status_disc(uint8_t *buf, size_t buf_size, BleDiscReason reason) {
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, buf_size, 0);

  // Single-key disconnect notice; merged by key like the other Status deltas.
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, 1);

  cbor_encode_text_stringz(&map, BLE_KEY_DISC);
  cbor_encode_text_stringz(&map, disc_reason_to_str(reason));

  cbor_encoder_close_container(&encoder, &map);

  if (cbor_encoder_get_extra_bytes_needed(&encoder) != 0) {
    AG_LOGW(TAG, "status disc encode overflow");
    return 0;
  }
  return cbor_encoder_get_buffer_size(&encoder, buf);
}

// ---------------------------------------------------------------------------
// Config field registry
// ---------------------------------------------------------------------------
//
// A single table drives both the full snapshot (READ) and the delta (NOTIFY).
// Adding a config field is one row plus its two small helpers below. The
// enum-to-wire string mappers are file-scope here so the free encode helpers
// can reach them; BleService::gps_mode_to_str() delegates to the same mapper.

static const char *gps_mode_to_wire(GpsMode mode) {
  switch (mode) {
  case GpsMode::AlwaysOff:
    return BLE_VAL_GPS_OFF;
  case GpsMode::OnWhenTracking:
    return BLE_VAL_GPS_TRACKING;
  default:
    return BLE_VAL_GPS_TRACKING;
  }
}

struct ConfigField {
  const char *key;
  void (*encode_value)(CborEncoder &map, const GoSettings &s);
  bool (*differs)(const GoSettings &a, const GoSettings &b);
};

// Per-field encode helpers — write only the value (the caller writes the key).
static void enc_idle_int(CborEncoder &m, const GoSettings &s) {
  cbor_encode_uint(&m, static_cast<uint64_t>(s.idle_interval_seconds));
}
static void enc_wifi(CborEncoder &m, const GoSettings &s) {
  cbor_encode_boolean(&m, s.wifi_enabled);
}
static void enc_tracking_int(CborEncoder &m, const GoSettings &s) {
  cbor_encode_uint(&m, static_cast<uint64_t>(s.tracking_interval_seconds));
}
static void enc_temp_f(CborEncoder &m, const GoSettings &s) {
  cbor_encode_boolean(&m, s.use_fahrenheit);
}
static void enc_alt_ft(CborEncoder &m, const GoSettings &s) { cbor_encode_boolean(&m, s.use_feet); }
static void enc_pm_aqi(CborEncoder &m, const GoSettings &s) {
  cbor_encode_boolean(&m, s.pm_use_usaqi);
}
static void enc_pinned_chart(CborEncoder &m, const GoSettings &s) {
  cbor_encode_uint(&m, static_cast<uint64_t>(s.pinned_chart));
}
static void enc_gps_mode(CborEncoder &m, const GoSettings &s) {
  cbor_encode_text_stringz(&m, gps_mode_to_wire(s.gps_mode));
}
static void enc_auto_lock(CborEncoder &m, const GoSettings &s) {
  cbor_encode_uint(&m, static_cast<uint64_t>(s.auto_lock_seconds));
}

static void enc_bled(CborEncoder &m, const GoSettings &s) {
  cbor_encode_uint(&m, static_cast<uint64_t>(s.back_led_brightness));
}
static void enc_bledi(CborEncoder &m, const GoSettings &s) {
  cbor_encode_text_stringz(&m, s.back_led_indicator == BackLedIndicator::Co2
                                   ? BLE_VAL_BACK_LED_INDICATOR_CO2
                                   : BLE_VAL_BACK_LED_INDICATOR_AQI);
}
static void enc_tled(CborEncoder &m, const GoSettings &s) {
  cbor_encode_uint(&m, static_cast<uint64_t>(s.touch_led_intensity));
}
static void enc_buz(CborEncoder &m, const GoSettings &s) {
  cbor_encode_boolean(&m, s.buzzer_enabled);
}
static void enc_abc(CborEncoder &m, const GoSettings &s) {
  cbor_encode_int(&m, static_cast<int64_t>(s.co2_abc_days));
}
static void enc_tlo(CborEncoder &m, const GoSettings &s) {
  cbor_encode_uint(&m, static_cast<uint64_t>(s.tvoc_learning_offset));
}
static void enc_nlo(CborEncoder &m, const GoSettings &s) {
  cbor_encode_uint(&m, static_cast<uint64_t>(s.nox_learning_offset));
}
static void enc_pm25_correction(CborEncoder &m, const GoSettings &s) {
  encode_pm25_correction(m, s.corrections.pm25);
}
static void enc_temp_correction(CborEncoder &m, const GoSettings &s) {
  encode_linear_correction(m, s.corrections.temperature);
}
static void enc_hum_correction(CborEncoder &m, const GoSettings &s) {
  encode_linear_correction(m, s.corrections.humidity);
}

// Per-field difference predicates for delta encoding.
static bool dif_idle_int(const GoSettings &a, const GoSettings &b) {
  return a.idle_interval_seconds != b.idle_interval_seconds;
}
static bool dif_wifi(const GoSettings &a, const GoSettings &b) {
  return a.wifi_enabled != b.wifi_enabled;
}
static bool dif_tracking_int(const GoSettings &a, const GoSettings &b) {
  return a.tracking_interval_seconds != b.tracking_interval_seconds;
}
static bool dif_temp_f(const GoSettings &a, const GoSettings &b) {
  return a.use_fahrenheit != b.use_fahrenheit;
}
static bool dif_alt_ft(const GoSettings &a, const GoSettings &b) {
  return a.use_feet != b.use_feet;
}
static bool dif_pm_aqi(const GoSettings &a, const GoSettings &b) {
  return a.pm_use_usaqi != b.pm_use_usaqi;
}
static bool dif_pinned_chart(const GoSettings &a, const GoSettings &b) {
  return a.pinned_chart != b.pinned_chart;
}
static bool dif_gps_mode(const GoSettings &a, const GoSettings &b) {
  return a.gps_mode != b.gps_mode;
}
static bool dif_auto_lock(const GoSettings &a, const GoSettings &b) {
  return a.auto_lock_seconds != b.auto_lock_seconds;
}

static bool dif_bled(const GoSettings &a, const GoSettings &b) {
  return a.back_led_brightness != b.back_led_brightness;
}
static bool dif_bledi(const GoSettings &a, const GoSettings &b) {
  return a.back_led_indicator != b.back_led_indicator;
}
static bool dif_tled(const GoSettings &a, const GoSettings &b) {
  return a.touch_led_intensity != b.touch_led_intensity;
}
static bool dif_buz(const GoSettings &a, const GoSettings &b) {
  return a.buzzer_enabled != b.buzzer_enabled;
}
static bool dif_abc(const GoSettings &a, const GoSettings &b) {
  return a.co2_abc_days != b.co2_abc_days;
}
static bool dif_tlo(const GoSettings &a, const GoSettings &b) {
  return a.tvoc_learning_offset != b.tvoc_learning_offset;
}
static bool dif_nlo(const GoSettings &a, const GoSettings &b) {
  return a.nox_learning_offset != b.nox_learning_offset;
}
static bool dif_pm25_correction(const GoSettings &a, const GoSettings &b) {
  return a.corrections.pm25.algorithm != b.corrections.pm25.algorithm ||
         a.corrections.pm25.scaling_factor != b.corrections.pm25.scaling_factor ||
         a.corrections.pm25.intercept != b.corrections.pm25.intercept;
}
static bool dif_temp_correction(const GoSettings &a, const GoSettings &b) {
  return a.corrections.temperature.algorithm != b.corrections.temperature.algorithm ||
         a.corrections.temperature.scaling_factor != b.corrections.temperature.scaling_factor ||
         a.corrections.temperature.intercept != b.corrections.temperature.intercept;
}
static bool dif_hum_correction(const GoSettings &a, const GoSettings &b) {
  return a.corrections.humidity.algorithm != b.corrections.humidity.algorithm ||
         a.corrections.humidity.scaling_factor != b.corrections.humidity.scaling_factor ||
         a.corrections.humidity.intercept != b.corrections.humidity.intercept;
}

static const ConfigField CONFIG_FIELDS[] = {
    {"log_m",
     [](CborEncoder &m, const GoSettings &s) { cbor_encode_boolean(&m, s.log_measurements); },
     [](const GoSettings &a, const GoSettings &b) {
       return a.log_measurements != b.log_measurements;
     }},
    {BLE_KEY_TRACKING_INT, enc_tracking_int, dif_tracking_int},
    {BLE_KEY_IDLE_INT, enc_idle_int, dif_idle_int},
    {BLE_KEY_WIFI, enc_wifi, dif_wifi},
    {BLE_KEY_TEMP_F, enc_temp_f, dif_temp_f},
    {BLE_KEY_ALT_FT, enc_alt_ft, dif_alt_ft},
    {BLE_KEY_PM_AQI, enc_pm_aqi, dif_pm_aqi},
    {BLE_KEY_PINNED_CHART, enc_pinned_chart, dif_pinned_chart},
    {BLE_KEY_GPS_MODE, enc_gps_mode, dif_gps_mode},
    {BLE_KEY_AUTO_LOCK, enc_auto_lock, dif_auto_lock},
    {BLE_KEY_BACK_LED, enc_bled, dif_bled},
    {BLE_KEY_BACK_LED_INDICATOR, enc_bledi, dif_bledi},
    {BLE_KEY_TOUCH_LED, enc_tled, dif_tled},
    {BLE_KEY_BUZZER, enc_buz, dif_buz},
    {BLE_KEY_ABC_DAYS, enc_abc, dif_abc},
    {BLE_KEY_TVOC_LEARNING_OFFSET, enc_tlo, dif_tlo},
    {BLE_KEY_NOX_LEARNING_OFFSET, enc_nlo, dif_nlo},
    {BLE_KEY_PM25_CORRECTION, enc_pm25_correction, dif_pm25_correction},
    {BLE_KEY_TEMP_CORRECTION, enc_temp_correction, dif_temp_correction},
    {BLE_KEY_HUM_CORRECTION, enc_hum_correction, dif_hum_correction},
};
static constexpr size_t CONFIG_FIELD_COUNT = sizeof(CONFIG_FIELDS) / sizeof(CONFIG_FIELDS[0]);

// ---------------------------------------------------------------------------
// CBOR encoding: Config
// ---------------------------------------------------------------------------

size_t BleService::encode_config(uint8_t *buf, size_t buf_size, const GoSettings &settings) {
  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, buf_size, 0);

  // Full snapshot (READ): every field, no "type" discriminator.
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, CONFIG_FIELD_COUNT);
  for (const auto &f : CONFIG_FIELDS) {
    cbor_encode_text_stringz(&map, f.key);
    f.encode_value(map, settings);
  }
  cbor_encoder_close_container(&encoder, &map);

  if (cbor_encoder_get_extra_bytes_needed(&encoder) != 0) {
    AG_LOGW(TAG, "config snapshot encode overflow");
    return 0;
  }
  return cbor_encoder_get_buffer_size(&encoder, buf);
}

size_t BleService::encode_config_delta(uint8_t *buf, size_t buf_size, const GoSettings &prev,
                                       const GoSettings &cur) {
  size_t changed = 0;
  for (const auto &f : CONFIG_FIELDS) {
    if (f.differs(prev, cur)) {
      changed++;
    }
  }

  if (changed == 0) {
    return 0;
  }

  CborEncoder encoder;
  cbor_encoder_init(&encoder, buf, buf_size, 0);

  // Delta (NOTIFY): "type":"config" plus only the changed fields.
  CborEncoder map;
  cbor_encoder_create_map(&encoder, &map, changed + 1); // +1 for "type"

  cbor_encode_text_stringz(&map, BLE_KEY_TYPE);
  cbor_encode_text_stringz(&map, BLE_VAL_TYPE_CONFIG);

  for (const auto &f : CONFIG_FIELDS) {
    if (f.differs(prev, cur)) {
      cbor_encode_text_stringz(&map, f.key);
      f.encode_value(map, cur);
    }
  }
  cbor_encoder_close_container(&encoder, &map);

  if (cbor_encoder_get_extra_bytes_needed(&encoder) != 0) {
    AG_LOGW(TAG, "config delta encode overflow");
    return 0;
  }
  return cbor_encoder_get_buffer_size(&encoder, buf);
}

// ---------------------------------------------------------------------------
// String mapping helpers
// ---------------------------------------------------------------------------

const char *BleService::charging_state_to_str(BmsChargingState state) {
  switch (state) {
  case BmsChargingState::NotCharging:
    return BLE_VAL_CHARGE_NONE;
  case BmsChargingState::TrickleCharge:
    return BLE_VAL_CHARGE_TRICKLE;
  case BmsChargingState::PreCharge:
    return BLE_VAL_CHARGE_PRE;
  case BmsChargingState::FastCharge:
    return BLE_VAL_CHARGE_FAST;
  case BmsChargingState::TaperCharge:
    return BLE_VAL_CHARGE_TAPER;
  case BmsChargingState::TopOffTimerActiveCharging:
    return BLE_VAL_CHARGE_TOPOFF;
  case BmsChargingState::ChargeTerminationDone:
    return BLE_VAL_CHARGE_DONE;
  case BmsChargingState::Unknown:
  default:
    return BLE_VAL_CHARGE_UNKNOWN;
  }
}

const char *BleService::disc_reason_to_str(BleDiscReason reason) {
  switch (reason) {
  case BleDiscReason::IdleTimeout:
    return BLE_VAL_DISC_IDLE_TIMEOUT;
  case BleDiscReason::Overheat:
    return BLE_VAL_DISC_OVERHEAT;
  case BleDiscReason::LowBatt:
    return BLE_VAL_DISC_LOW_BATT;
  case BleDiscReason::User:
    return BLE_VAL_DISC_USER;
  case BleDiscReason::OpStationary:
    return BLE_VAL_DISC_OP_STATIONARY;
  case BleDiscReason::OpOffline:
    return BLE_VAL_DISC_OP_OFFLINE;
  }
  return BLE_VAL_DISC_USER;
}

const char *BleService::gps_mode_to_str(GpsMode mode) { return gps_mode_to_wire(mode); }

// ---------------------------------------------------------------------------
// CBOR decode helpers (called by orchestrator)
// ---------------------------------------------------------------------------

/// Reverse mapping: text string -> GpsMode.
static bool str_to_gps_mode(const char *s, GpsMode &mode) {
  if (strcmp(s, BLE_VAL_GPS_OFF) == 0) {
    mode = GpsMode::AlwaysOff;
    return true;
  }
  if (strcmp(s, BLE_VAL_GPS_TRACKING) == 0) {
    mode = GpsMode::OnWhenTracking;
    return true;
  }
  return false;
}

/// Reverse mapping: CBOR "cmd" string -> BleCommand enum.
static BleCommand str_to_ble_command(const char *s) {
  if (strcmp(s, BLE_VAL_CMD_REFRESH) == 0) {
    return BleCommand::Refresh;
  }
  if (strcmp(s, BLE_VAL_CMD_CO2_CAL) == 0) {
    return BleCommand::Co2Calibration;
  }
  if (strcmp(s, BLE_VAL_CMD_CLEAR_DATA) == 0) {
    return BleCommand::ClearData;
  }
  if (strcmp(s, BLE_VAL_CMD_FACTORY_RST) == 0) {
    return BleCommand::FactoryReset;
  }
  if (strcmp(s, BLE_VAL_CMD_TRACKING_DURATION) == 0) {
    return BleCommand::SetTrackingDuration;
  }
  if (strcmp(s, BLE_VAL_CMD_START_TRACKING) == 0) {
    return BleCommand::StartTracking;
  }
  if (strcmp(s, BLE_VAL_CMD_STOP_TRACKING) == 0) {
    return BleCommand::StopTracking;
  }
  if (strcmp(s, BLE_VAL_CMD_PAUSE_TRACKING) == 0) {
    return BleCommand::PauseTracking;
  }
  if (strcmp(s, BLE_VAL_CMD_RESUME_TRACKING) == 0) {
    return BleCommand::ResumeTracking;
  }
  if (strcmp(s, BLE_VAL_CMD_RELEASE_BLE) == 0) {
    return BleCommand::ReleaseBle;
  }
  if (strcmp(s, BLE_VAL_CMD_SET_AIDING) == 0) {
    return BleCommand::SetAiding;
  }
  return BleCommand::Unknown;
}

/// Forward mapping: BleCommand enum -> wire string for CBOR responses.
static const char *ble_command_to_str(BleCommand cmd) {
  switch (cmd) {
  case BleCommand::Refresh:
    return BLE_VAL_CMD_REFRESH;
  case BleCommand::Co2Calibration:
    return BLE_VAL_CMD_CO2_CAL;
  case BleCommand::ClearData:
    return BLE_VAL_CMD_CLEAR_DATA;
  case BleCommand::FactoryReset:
    return BLE_VAL_CMD_FACTORY_RST;
  case BleCommand::SetTrackingDuration:
    return BLE_VAL_CMD_TRACKING_DURATION;
  case BleCommand::StartTracking:
    return BLE_VAL_CMD_START_TRACKING;
  case BleCommand::StopTracking:
    return BLE_VAL_CMD_STOP_TRACKING;
  case BleCommand::PauseTracking:
    return BLE_VAL_CMD_PAUSE_TRACKING;
  case BleCommand::ResumeTracking:
    return BLE_VAL_CMD_RESUME_TRACKING;
  case BleCommand::ReleaseBle:
    return BLE_VAL_CMD_RELEASE_BLE;
  case BleCommand::SetAiding:
    return BLE_VAL_CMD_SET_AIDING;
  case BleCommand::Set:
    return BLE_VAL_CMD_SET;
  case BleCommand::Unknown:
    return BLE_VAL_CMD_UNKNOWN;
  }
  return BLE_VAL_CMD_UNKNOWN;
}

static bool is_duration_argument_valid(const BleConfigDecodeResult &result, bool duration_present) {
  if (result.op != BleConfigOp::Command) {
    return !duration_present;
  }

  switch (result.cmd) {
  case BleCommand::StartTracking:
    return !duration_present || result.duration_minutes != 0;
  case BleCommand::SetTrackingDuration:
    return duration_present;
  default:
    return !duration_present;
  }
}

BleConfigDecodeResult BleService::decode_config_write(const uint8_t *buf, size_t len,
                                                      GoSettings &settings) {
  BleConfigDecodeResult result{};
  if (buf == nullptr || len == 0) {
    return result;
  }

  CborParser parser;
  CborValue root;
  if (cbor_parser_init(buf, len, 0, &parser, &root) != CborNoError) {
    return result;
  }
  if (!cbor_value_is_map(&root)) {
    return result;
  }

  CborValue it;
  if (cbor_value_enter_container(&root, &it) != CborNoError) {
    return result;
  }

  char op_str[16] = {};
  bool duration_present = false;

  // Aiding keys are command arguments, not config. Detected via an explicit
  // parser flag (value inspection is lossy) and rejected under op:"set".
  bool saw_aiding_key = false;

  // Key comparison helper
  auto key_is = [&it](const char *name) -> bool {
    bool match = false;
    cbor_value_text_string_equals(&it, name, &match);
    return match;
  };

  while (!cbor_value_at_end(&it)) {
    if (!cbor_value_is_text_string(&it)) {
      // Skip non-string key + its value
      cbor_value_advance(&it);
      if (!cbor_value_at_end(&it)) {
        cbor_value_advance(&it);
      }
      continue;
    }

    bool handled = false;

    // --- "op" field ---
    if (key_is(BLE_KEY_OP)) {
      cbor_value_advance(&it);
      if (cbor_value_is_text_string(&it)) {
        size_t slen = sizeof(op_str) - 1;
        cbor_value_copy_text_string(&it, op_str, &slen, nullptr);
        op_str[slen] = '\0';
      }
      handled = true;
    }
    // --- "cmd" field ---
    else if (key_is(BLE_KEY_CMD)) {
      cbor_value_advance(&it);
      if (cbor_value_is_text_string(&it)) {
        char cmd_str[32] = {};
        size_t slen = sizeof(cmd_str) - 1;
        cbor_value_copy_text_string(&it, cmd_str, &slen, nullptr);
        cmd_str[slen] = '\0';
        result.cmd = str_to_ble_command(cmd_str);
      }
      handled = true;
    }
    // --- uint config fields ---
    else if (key_is(BLE_KEY_TRACKING_INT)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::TrackingInterval);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError &&
          v >= TRACKING_INTERVAL_SECONDS_MIN && v <= TRACKING_INTERVAL_SECONDS_MAX) {
        settings.tracking_interval_seconds = static_cast<int>(v);
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_IDLE_INT)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::IdleInterval);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError &&
          v >= IDLE_INTERVAL_SECONDS_MIN && v <= IDLE_INTERVAL_SECONDS_MAX) {
        settings.idle_interval_seconds = static_cast<int>(v);
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is("log_m")) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::LogMeasurements);
      result.recognized_config_key_count++;
      cbor_value_advance(&it);
      bool value = false;
      if (cbor_value_is_boolean(&it) && cbor_value_get_boolean(&it, &value) == CborNoError) {
        settings.log_measurements = value;
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_WIFI)) {
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      bool v = false;
      if (cbor_value_is_boolean(&it) && cbor_value_get_boolean(&it, &v) == CborNoError) {
        settings.wifi_enabled = v;
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    }
    // Deprecated keys — skip value, do not modify settings
    else if (key_is(BLE_KEY_PM_INT) || key_is(BLE_KEY_OTHER_INT) || key_is(BLE_KEY_DISP_INT)) {
      cbor_value_advance(&it);
      handled = true;
    } else if (key_is(BLE_KEY_PINNED_CHART)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::PinnedChart);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError &&
          v <= static_cast<uint64_t>(Metric::Altitude)) {
        settings.pinned_chart = static_cast<Metric>(v);
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_AUTO_LOCK)) {
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError) {
        settings.auto_lock_seconds = static_cast<uint32_t>(v);
      }
      handled = true;
    } else if (key_is(BLE_KEY_BACK_LED)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::BackLedBrightness);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError &&
          v <= static_cast<uint64_t>(LedBrightness::Bright)) {
        settings.back_led_brightness = static_cast<LedBrightness>(v);
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_TOUCH_LED)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::TouchLedIntensity);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError &&
          v <= static_cast<uint64_t>(TouchLedIntensity::Bright)) {
        settings.touch_led_intensity = static_cast<TouchLedIntensity>(v);
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_ABC_DAYS)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::Co2AbcDays);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      int64_t v = 0;
      if (cbor_value_is_integer(&it) && cbor_value_get_int64(&it, &v) == CborNoError &&
          (v == CO2_ABC_DAYS_DISABLED || (v >= CO2_ABC_DAYS_MIN && v <= CO2_ABC_DAYS_MAX))) {
        settings.co2_abc_days = static_cast<int>(v);
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_TVOC_LEARNING_OFFSET)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::TvocLearningOffset);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError &&
          v >= LEARNING_OFFSET_HOURS_MIN && v <= LEARNING_OFFSET_HOURS_MAX) {
        settings.tvoc_learning_offset = static_cast<int>(v);
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_NOX_LEARNING_OFFSET)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::NoxLearningOffset);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError &&
          v >= LEARNING_OFFSET_HOURS_MIN && v <= LEARNING_OFFSET_HOURS_MAX) {
        settings.nox_learning_offset = static_cast<int>(v);
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_PM25_CORRECTION)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::Pm25Correction);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      bool unknown = false;
      bool invalid = false;
      const bool consumed = decode_pm25_correction(it, settings.corrections.pm25, unknown, invalid);
      result.has_unknown_keys |= unknown;
      result.has_invalid_config_values |= invalid;
      handled = true;
      if (consumed) {
        continue;
      }
    } else if (key_is(BLE_KEY_TEMP_CORRECTION)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::TemperatureCorrection);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      bool unknown = false;
      bool invalid = false;
      const bool consumed =
          decode_linear_correction(it, settings.corrections.temperature, unknown, invalid);
      result.has_unknown_keys |= unknown;
      result.has_invalid_config_values |= invalid;
      handled = true;
      if (consumed) {
        continue;
      }
    } else if (key_is(BLE_KEY_HUM_CORRECTION)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::HumidityCorrection);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      bool unknown = false;
      bool invalid = false;
      const bool consumed =
          decode_linear_correction(it, settings.corrections.humidity, unknown, invalid);
      result.has_unknown_keys |= unknown;
      result.has_invalid_config_values |= invalid;
      handled = true;
      if (consumed) {
        continue;
      }
    }
    // --- bool config fields ---
    else if (key_is(BLE_KEY_TEMP_F)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::TemperatureUnit);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      bool v = false;
      if (cbor_value_is_boolean(&it) && cbor_value_get_boolean(&it, &v) == CborNoError) {
        settings.use_fahrenheit = v;
      }
      handled = true;
    } else if (key_is(BLE_KEY_ALT_FT)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::AltitudeUnit);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      bool v = false;
      if (cbor_value_is_boolean(&it) && cbor_value_get_boolean(&it, &v) == CborNoError) {
        settings.use_feet = v;
      }
      handled = true;
    } else if (key_is(BLE_KEY_PM_AQI)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::PmStandard);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      bool v = false;
      if (cbor_value_is_boolean(&it) && cbor_value_get_boolean(&it, &v) == CborNoError) {
        settings.pm_use_usaqi = v;
      }
      handled = true;
    } else if (key_is(BLE_KEY_BUZZER)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::BuzzerEnabled);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      bool v = false;
      if (cbor_value_is_boolean(&it) && cbor_value_get_boolean(&it, &v) == CborNoError) {
        settings.buzzer_enabled = v;
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    }
    // --- text config fields ---
    else if (key_is(BLE_KEY_BACK_LED_INDICATOR)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::BackLedIndicator);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      bool is_aqi = false;
      bool is_co2 = false;
      if (cbor_value_is_text_string(&it) &&
          cbor_value_text_string_equals(&it, BLE_VAL_BACK_LED_INDICATOR_AQI, &is_aqi) ==
              CborNoError &&
          cbor_value_text_string_equals(&it, BLE_VAL_BACK_LED_INDICATOR_CO2, &is_co2) ==
              CborNoError &&
          (is_aqi || is_co2)) {
        settings.back_led_indicator = is_co2 ? BackLedIndicator::Co2 : BackLedIndicator::Aqi;
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_GPS_MODE)) {
      result.requested_fields |= static_cast<uint32_t>(GoConfigField::GpsMode);
      cbor_value_advance(&it);
      result.recognized_config_key_count++;
      char text[16] = {};
      if (cbor_value_is_text_string(&it)) {
        size_t slen = sizeof(text) - 1;
        if (cbor_value_copy_text_string(&it, text, &slen, nullptr) == CborNoError) {
          text[slen] = '\0';
          result.has_invalid_config_values |= !str_to_gps_mode(text, settings.gps_mode);
        } else {
          result.has_invalid_config_values = true;
        }
      } else {
        result.has_invalid_config_values = true;
      }
      handled = true;
    } else if (key_is(BLE_KEY_DURATION_MIN)) {
      cbor_value_advance(&it);
      uint64_t minutes = 0;
      if (duration_present || !cbor_value_is_unsigned_integer(&it) ||
          cbor_value_get_uint64(&it, &minutes) != CborNoError ||
          minutes > TRACKING_DURATION_MAX_MINUTES) {
        result.has_invalid_config_values = true;
      } else {
        result.duration_minutes = static_cast<uint16_t>(minutes);
      }
      duration_present = true;
      handled = true;
    }
    // --- Aiding command payload fields ---
    else if (key_is(BLE_KEY_LAT)) {
      cbor_value_advance(&it);
      saw_aiding_key = true;
      double v = 0;
      if (cbor_value_is_double(&it) && cbor_value_get_double(&it, &v) == CborNoError) {
        result.aiding.latitude = v;
      } else if (cbor_value_is_float(&it)) {
        float fv = 0;
        if (cbor_value_get_float(&it, &fv) == CborNoError) {
          result.aiding.latitude = static_cast<double>(fv);
        }
      }
      handled = true;
    } else if (key_is(BLE_KEY_LON)) {
      cbor_value_advance(&it);
      saw_aiding_key = true;
      double v = 0;
      if (cbor_value_is_double(&it) && cbor_value_get_double(&it, &v) == CborNoError) {
        result.aiding.longitude = v;
      } else if (cbor_value_is_float(&it)) {
        float fv = 0;
        if (cbor_value_get_float(&it, &fv) == CborNoError) {
          result.aiding.longitude = static_cast<double>(fv);
        }
      }
      handled = true;
    } else if (key_is(BLE_KEY_ALT)) {
      cbor_value_advance(&it);
      saw_aiding_key = true;
      float v = 0;
      if (cbor_value_is_double(&it)) {
        double dv = 0;
        if (cbor_value_get_double(&it, &dv) == CborNoError) {
          v = static_cast<float>(dv);
        }
        result.aiding.altitude_m = v;
      } else if (cbor_value_is_float(&it)) {
        cbor_value_get_float(&it, &v);
        result.aiding.altitude_m = v;
      }
      handled = true;
    } else if (key_is(BLE_KEY_POS_ACC)) {
      cbor_value_advance(&it);
      saw_aiding_key = true;
      float v = 0;
      if (cbor_value_is_double(&it)) {
        double dv = 0;
        if (cbor_value_get_double(&it, &dv) == CborNoError) {
          v = static_cast<float>(dv);
        }
        result.aiding.pos_acc_m = v;
      } else if (cbor_value_is_float(&it)) {
        cbor_value_get_float(&it, &v);
        result.aiding.pos_acc_m = v;
      }
      handled = true;
    } else if (key_is(BLE_KEY_EPOCH)) {
      cbor_value_advance(&it);
      saw_aiding_key = true;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError) {
        result.aiding.epoch_s = static_cast<int64_t>(v);
      }
      handled = true;
    } else if (key_is(BLE_KEY_TIME_ACC)) {
      cbor_value_advance(&it);
      saw_aiding_key = true;
      uint64_t v = 0;
      if (cbor_value_is_unsigned_integer(&it) && cbor_value_get_uint64(&it, &v) == CborNoError) {
        result.aiding.time_acc_ms = static_cast<uint32_t>(v);
      }
      handled = true;
    }

    if (!handled) {
      // Unknown config key — flag it and skip the value
      result.has_unknown_keys = true;
      cbor_value_advance(&it);
    }

    // Advance past value to next key
    if (!cbor_value_at_end(&it)) {
      cbor_value_advance(&it);
    }
  }

  // Determine operation type
  if (strcmp(op_str, BLE_VAL_OP_SET) == 0) {
    result.op = BleConfigOp::Set;
  } else if (strcmp(op_str, BLE_VAL_OP_CMD) == 0) {
    result.op = BleConfigOp::Command;
  }

  if (!is_duration_argument_valid(result, duration_present)) {
    result.has_invalid_config_values = true;
  }

  // Aiding keys are valid only under op:"cmd" (set_aiding). Under op:"set"
  // they are meaningless — treat as an unknown config key. Resolved post-loop
  // because op is known only after the parse loop completes.
  if (result.op == BleConfigOp::Set && saw_aiding_key) {
    result.has_unknown_keys = true;
  }

  return result;
}

BleHistoryDecodeResult BleService::decode_history_write(const uint8_t *buf, size_t len) {
  BleHistoryDecodeResult result{};
  if (buf == nullptr || len == 0) {
    return result;
  }
  CborParser parser;
  CborValue root, it;
  if (cbor_parser_init(buf, len, 0, &parser, &root) != CborNoError || !cbor_value_is_map(&root) ||
      cbor_value_enter_container(&root, &it) != CborNoError) {
    return {};
  }
  bool valid_name = false;
  char op_text[16];
  std::string_view op;
  while (!cbor_value_at_end(&it)) {
    char key_text[32];
    size_t size = sizeof(key_text);
    if (!cbor_value_is_text_string(&it) ||
        cbor_value_copy_text_string(&it, key_text, &size, &it) != CborNoError) {
      return {};
    }
    const std::string_view key(key_text, size);
    if (key == BLE_KEY_OP) {
      size = sizeof(op_text);
      if (!cbor_value_is_text_string(&it) ||
          cbor_value_copy_text_string(&it, op_text, &size, nullptr) != CborNoError) {
        return {};
      }
      op = {op_text, size};
    } else if (key == BLE_KEY_NAME) {
      valid_name = decode_route_name(it, result.name);
    } else if (key == "kind") {
      bool matches = false;
      if (!cbor_value_is_text_string(&it) ||
          cbor_value_text_string_equals(&it, "measurements", &matches) != CborNoError || !matches) {
        return {};
      }
      result.measurement_log = true;
    } else if (key == "after" || key == BLE_KEY_SESSION) {
      uint64_t value = 0;
      if (!cbor_value_is_unsigned_integer(&it) ||
          cbor_value_get_uint64(&it, &value) != CborNoError || value > UINT32_MAX) {
        return {};
      }
      if (key == "after") {
        result.after = static_cast<uint32_t>(value);
      } else {
        result.session_id = static_cast<uint32_t>(value);
      }
    } else if (key == BLE_KEY_PTS) {
      CborValue arr;
      if (!cbor_value_is_array(&it) || cbor_value_enter_container(&it, &arr) != CborNoError) {
        return {};
      }
      while (!cbor_value_at_end(&arr)) {
        uint64_t value = 0;
        if (!cbor_value_is_unsigned_integer(&arr) ||
            cbor_value_get_uint64(&arr, &value) != CborNoError || value > UINT32_MAX) {
          return {};
        }
        if (result.point_count < BleHistoryDecodeResult::MAX_FILL_POINTS) {
          result.point_indices[result.point_count++] = static_cast<uint32_t>(value);
        }
        if (cbor_value_advance(&arr) != CborNoError) {
          return {};
        }
      }
      if (cbor_value_leave_container(&it, &arr) != CborNoError) {
        return {};
      }
      continue; // leave_container already advances to the next map key.
    }
    if (cbor_value_advance(&it) != CborNoError) {
      return {};
    }
  }
  if (cbor_value_leave_container(&root, &it) != CborNoError) {
    return {};
  }
  if (op == BLE_VAL_OP_LIST) {
    result.op = BleHistoryOp::List;
  } else if (op == BLE_VAL_OP_START) {
    result.op = BleHistoryOp::Start;
  } else if (op == BLE_VAL_OP_FILL) {
    result.op = BleHistoryOp::Fill;
  } else if (op == BLE_VAL_OP_END) {
    result.op = BleHistoryOp::End;
  } else if (op == BLE_VAL_OP_DELETE) {
    result.op = BleHistoryOp::Delete;
  } else if (op == BLE_VAL_OP_SET_NAME) {
    result.op = valid_name && result.session_id != 0 && !result.measurement_log
                    ? BleHistoryOp::SetName
                    : BleHistoryOp::InvalidName;
  }
  return result;
}

void BleService::release_export() {
  _export_active = false;
  _export_session_id = 0;
  _storage.release_measurement_log();
}

void BleService::begin_export(uint32_t id, uint32_t count, bool measurements) {
  if (_history_char == nullptr || !is_authenticated() || count > UINT16_MAX) {
    release_export();
    notify_history_error("unsupported_export");
    return;
  }
  _export_session_id = id;
  _export_total = count;
  _export_measurements = measurements;
  _export_active = true;
  uint8_t buf[CBOR_BUF_SIZE];
  CborEncoder encoder, map;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  cbor_encoder_create_map(&encoder, &map, measurements ? 6 : 4);
  cbor_encode_text_stringz(&map, "type");
  cbor_encode_text_stringz(&map, "started");
  cbor_encode_text_stringz(&map, "session");
  cbor_encode_uint(&map, id);
  cbor_encode_text_stringz(&map, "total");
  cbor_encode_uint(&map, count);
  cbor_encode_text_stringz(&map, "pt_size");
  cbor_encode_uint(&map, measurements ? MEASUREMENT_WIRE_SIZE : ROUTE_POINT_WIRE_SIZE);
  if (measurements) {
    cbor_encode_text_stringz(&map, "kind");
    cbor_encode_text_stringz(&map, "measurements");
    cbor_encode_text_stringz(&map, "version");
    cbor_encode_uint(&map, 1);
  }
  cbor_encoder_close_container(&encoder, &map);
  if (!send_history_cbor(buf, cbor_encoder_get_buffer_size(&encoder, buf))) {
    release_export();
    return;
  }

  uint32_t sent = 0;
  RoutePoint batch[HISTORY_READ_BATCH];
  for (uint32_t offset = 0; offset < count && export_active() && _connected.load();) {
    const uint16_t to_read =
        static_cast<uint16_t>(std::min(static_cast<uint32_t>(HISTORY_READ_BATCH), count - offset));
    uint8_t wire[HISTORY_READ_BATCH * ROUTE_POINT_WIRE_SIZE];
    uint16_t read = 0;
    size_t record_size = ROUTE_POINT_WIRE_SIZE;
    if (measurements) {
      record_size = MEASUREMENT_WIRE_SIZE;
      for (; read < to_read; ++read) {
        MeasurementLogRecord record{};
        if (!_storage.read_measurement(id, offset + read, record)) {
          notify_history_error(BLE_VAL_ERR_FLASH_ERROR);
          release_export();
          return;
        }
        measurement_to_wire(record, wire + read * record_size);
      }
    } else {
      read = _storage.read_route_points(id, offset, batch, to_read);
      if (read == 0) {
        notify_history_error(BLE_VAL_ERR_FLASH_ERROR);
        release_export();
        return;
      }
      for (uint16_t i = 0; i < read; ++i) {
        route_point_to_wire(batch[i], wire + i * record_size);
      }
    }
    if (!send_history_binary(static_cast<uint16_t>(offset), wire, read * record_size)) {
      release_export();
      return;
    }
    offset += read;
    sent += read;
  }
  send_history_done(sent);
}

void BleService::send_history_done(uint32_t sent) {
  if (!export_active() || !is_authenticated()) {
    release_export();
    return;
  }
  uint8_t buf[64];
  CborEncoder encoder, map;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  cbor_encoder_create_map(&encoder, &map, 2);
  cbor_encode_text_stringz(&map, BLE_KEY_TYPE);
  cbor_encode_text_stringz(&map, BLE_VAL_TYPE_DONE);
  cbor_encode_text_stringz(&map, BLE_KEY_SENT);
  cbor_encode_uint(&map, sent);
  cbor_encoder_close_container(&encoder, &map);
  if (!send_history_cbor(buf, cbor_encoder_get_buffer_size(&encoder, buf))) {
    release_export();
  }
}

void BleService::measurement_to_wire(const MeasurementLogRecord &record, uint8_t *out) {
  // Version 1: LE int64 UTC (0 unknown), followed by the shared sensor payload.
  const uint64_t utc = static_cast<uint64_t>(record.timestamp);
  for (size_t i = 0; i < sizeof(utc); ++i) {
    out[i] = static_cast<uint8_t>(utc >> (8 * i));
  }
  history_sensors_to_wire(record.sensors, record.battery_percentage, out + sizeof(utc));
}

void BleService::handle_measurement_start(uint32_t sequence) {
  if (!is_authenticated()) {
    return;
  }
  release_export();
  MeasurementLogInfo snapshot{};
  if (!_storage.protect_measurement_log(sequence, snapshot)) {
    notify_history_error(BLE_VAL_ERR_FLASH_ERROR);
    return;
  }
  begin_export(sequence, snapshot.count, true);
}

void BleService::handle_measurement_list(uint32_t after) {
  if (!is_authenticated()) {
    return;
  }
  MeasurementLogInfo info{};
  const bool found = _storage.next_measurement_log(after, info);
  uint8_t buf[CBOR_BUF_SIZE];
  CborEncoder encoder, map, list, entry;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  cbor_encoder_create_map(&encoder, &map, 4);
  cbor_encode_text_stringz(&map, "type");
  cbor_encode_text_stringz(&map, "list");
  cbor_encode_text_stringz(&map, "kind");
  cbor_encode_text_stringz(&map, "measurements");
  cbor_encode_text_stringz(&map, "next");
  cbor_encode_uint(&map, found ? info.sequence : 0);
  cbor_encode_text_stringz(&map, "logs");
  cbor_encoder_create_array(&map, &list, found ? 1 : 0);
  if (found) {
    cbor_encoder_create_map(&list, &entry, 5);
    cbor_encode_text_stringz(&entry, "session");
    cbor_encode_uint(&entry, info.sequence);
    cbor_encode_text_stringz(&entry, "count");
    cbor_encode_uint(&entry, info.count);
    cbor_encode_text_stringz(&entry, "first_ts");
    cbor_encode_int(&entry, info.first_timestamp);
    cbor_encode_text_stringz(&entry, "last_ts");
    cbor_encode_int(&entry, info.last_timestamp);
    cbor_encode_text_stringz(&entry, "version");
    cbor_encode_uint(&entry, 1);
    cbor_encoder_close_container(&list, &entry);
  }
  cbor_encoder_close_container(&map, &list);
  cbor_encoder_close_container(&encoder, &map);
  send_history_cbor(buf, cbor_encoder_get_buffer_size(&encoder, buf));
}

void BleService::handle_measurement_delete(uint32_t sequence) {
  if (!is_authenticated()) {
    return;
  }
  if (_export_measurements && export_active() && sequence == _export_session_id) {
    release_export();
  }
  if (!_storage.delete_measurement_log(sequence)) {
    notify_history_error("delete_failed");
    return;
  }
  uint8_t buf[64];
  CborEncoder encoder, map;
  cbor_encoder_init(&encoder, buf, sizeof(buf), 0);
  cbor_encoder_create_map(&encoder, &map, 2);
  cbor_encode_text_stringz(&map, "type");
  cbor_encode_text_stringz(&map, "deleted");
  cbor_encode_text_stringz(&map, "session");
  cbor_encode_uint(&map, sequence);
  cbor_encoder_close_container(&encoder, &map);
  send_history_cbor(buf, cbor_encoder_get_buffer_size(&encoder, buf));
}

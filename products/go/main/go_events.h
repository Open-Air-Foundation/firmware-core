#ifndef GO_EVENTS_H
#define GO_EVENTS_H

#include <cstdint>

#include "go_cloud_types.h"
#include "go_types.h"
#include "gps/gps_types.h"
#include "measures_types.h"
#include "go_wifi_types.h"
#include "serial_command/serial_command.h"

// --- Event type discriminator ---

enum class EventType : uint8_t {
  // --- Producer events ---
  SensorDataReady,      // payload: SensorEventData
  PmPreparationStarted, // no payload (PM warmup started)
  PmPrepared,           // no payload (PM warmup finished)
  PmSensorAsleep,       // no payload (PM sleep done; orchestrator may isolate now)
  SensorTestDone,       // payload: SensorTestResults sensor_test_results (bulk AQ self-test)
  GpsFixUpdate,         // payload: GpsData
  GpsTimeSynced,        // payload: ClockSyncSample
  InputPress,           // payload: InputEventData
  ShakeDetected,        // payload: uint32_t shake_detected_ms (monotonic uptime)

  // --- System events ---
  InactivityTimeout, // no payload
  MeasurementTimer,  // no payload
  WakeFromSleep,     // payload: WakeEventData

  // --- BLE events ---
  BleConnected,      // no payload
  BleDisconnected,   // no payload
  BleConfigWrite,    // no payload (data in BleService pending buffer)
  BleHistoryWrite,   // no payload (data in BleService pending buffer)
  BlePairingRequest, // payload: uint32_t ble_passkey
  BleAuthComplete,   // payload: bool ble_auth_ok (link encrypted/authenticated)

  // --- Wi-Fi events ---
  WifiConnected,               // payload: uint32_t wifi_ip (network byte order)
  WifiDisconnected,            // payload: uint8_t wifi_disconnect_reason
  WifiConnectionTimeout,       // no payload; whole initial/reconnect window expired
  WifiSuspendComplete,         // payload: bool wifi_suspend_ok
  ProvisioningStateChanged,    // payload: ProvisioningEventPayload prov
  BleProvisioningRequest,      // no payload (parsed request in WifiService)
  BleProvisioningScanComplete, // no payload; attached scan notifications have been queued

  // --- Cloud transport events ---
  PostMeasuresResult, // payload: uint8_t cloud_result (AgClientResult)
  FetchConfigResult,  // payload: FetchConfigEventPayload fetch_config
  WifiOtaAvailable,   // no payload
  CloudStopped,       // no payload (worker drained; reclaim before Wi-Fi cleanup)

  // --- Local API events ---
  LocalApiRequestReady, // payload: uint32_t local_api_epoch

  // --- USB serial command events ---
  SerialCommandRequest, // payload: SerialCommandRequest

  // --- Calibration events ---
  Co2CalibrationDone,        // payload: uint8_t co2_cal_result (Co2CalibrationResult)
  Co2AbcPeriodDone,          // payload: uint8_t co2_abc_result (Co2AbcPeriodResult)
  TvocNoxLearningOffsetDone, // payload: uint8_t (TvocNoxLearningOffsetResult)

  // --- UI action events ---
  UserStartTracking, // no payload
  UserPauseTracking,
  UserResumeTracking,
  UserStopTracking, // no payload
  UserToggleGps,    // payload: bool
  SettingsChanged,  // no payload
  ClearData,        // no payload
  SaveTag,          // payload: tag_index (uint8_t)
};

// --- Event payload structs ---

enum class MeasurementOrigin : uint8_t { Scheduled, Refresh };

struct SensorEventData {
  MeasuresAGo measures{};
  MeasurementOrigin origin = MeasurementOrigin::Scheduled;
};

struct InputEventData {
  InputSource source;
  InputType type;
};

/// Result of the bulk AQ hardware self-test (Peripheral Test). One bool per
/// Go sensor role: true = a field-valid reading was obtained, false = FAIL
/// (absent or bad reading — the two collapse into a single failure).
struct SensorTestResults {
  bool co2_pass = false;
  bool pm_pass = false;
  bool temp_hum_pass = false;
  bool tvoc_nox_pass = false;
  bool pressure_pass = false;

  bool all_pass() const {
    return co2_pass && pm_pass && temp_hum_pass && tvoc_nox_pass && pressure_pass;
  }
};

struct WakeEventData {
  WakeCause cause;
};

// --- Event struct ---
//
// Fixed-size struct with a type discriminator and a union of all possible
// payloads. Union size is dominated by GpsData (~68 bytes). Events with no
// payload only use the type field; the union is allocated but not accessed.
//
// Note: always initialize with braces (e.g. Event evt{}) rather than plain
// declaration, because GpsData default member initializers make the anonymous
// union's default constructor deleted.

struct Event {
  EventType type;

  union {
    SensorEventData sensor_data;             // SensorDataReady
    GpsData gps_data;                        // GpsFixUpdate (~68 bytes)
    ClockSyncSample clock_sync;              // GpsTimeSynced
    InputEventData input;                    // InputPress (2 bytes)
    uint32_t shake_detected_ms;              // ShakeDetected
    WakeEventData wake;                      // WakeFromSleep (1 byte)
    bool gps_enabled;                        // UserToggleGps (1 byte)
    bool ble_auth_ok;                        // BleAuthComplete (1 byte, link encrypted)
    uint8_t tag_index;                       // SaveTag (1 byte)
    uint32_t ble_passkey;                    // BlePairingRequest (4 bytes)
    uint8_t co2_cal_result;                  // Co2CalibrationDone (1 byte, Co2CalibrationResult)
    uint8_t co2_abc_result;                  // Co2AbcPeriodDone (1 byte, Co2AbcPeriodResult)
    uint8_t tvoc_nox_learning_offset_result; // TvocNoxLearningOffsetDone (1 byte)
    SensorTestResults sensor_test_results;   // SensorTestDone (5 bools)
    uint32_t wifi_ip;                        // WifiConnected (network byte order)
    uint8_t wifi_disconnect_reason;          // WifiDisconnected (WifiDisconnectReason)
    bool wifi_suspend_ok;                    // WifiSuspendComplete
    ProvisioningEventPayload prov;           // ProvisioningStateChanged
    CloudResultByte cloud_result;            // PostMeasuresResult (AgClientResult byte)
    FetchConfigEventPayload fetch_config;    // FetchConfigResult
    uint32_t local_api_epoch;                // LocalApiRequestReady
    SerialCommandRequest serial_command_request; // SerialCommandRequest
  };
};

// Queue memory footprint: EVENT_QUEUE_DEPTH * sizeof(Event) ~ 2.6 KB
static constexpr uint8_t EVENT_QUEUE_DEPTH = 16;

#endif // GO_EVENTS_H

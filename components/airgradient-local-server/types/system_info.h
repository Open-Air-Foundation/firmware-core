/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef AG_LOCAL_SERVER_SYSTEM_INFO_H
#define AG_LOCAL_SERVER_SYSTEM_INFO_H

#include <cstdint>
#include <optional>

// Device identity, link info, and uptime embedded in the GET /api/v1/measures
// payload. The Home Assistant integration reads `model` from here to drive its
// model-based field / action / range mapping.
//
// wifi_rssi is optional: std::nullopt when the link quality is unavailable,
// in which case the key is omitted from the measures payload.
// The last CO2 calibration: its state, its target, and when it ended.
enum class Co2CalibrationState : uint8_t { Running, Success, Failed, Unsupported };
struct Co2CalibrationInfo {
  Co2CalibrationState state = Co2CalibrationState::Running;
  int target_ppm = 0;           // "targetPpm": the reference concentration
  std::optional<int64_t> utc_s; // "time": when it ended, unix s (clock set)
};

struct SystemInfo {
  char serial_number[24] = {};                       // "serialNumber"
  char model[32] = {};                               // "model"
  char firmware[32] = {};                            // "firmware"
  std::optional<int> wifi_rssi;                      // "wifiRssi" (dBm; omitted when unavailable)
  std::optional<Co2CalibrationInfo> co2_calibration; // omitted before the first one
  uint32_t boot = 0; // "boot": saturated uptime in completed minutes
};

#endif // AG_LOCAL_SERVER_SYSTEM_INFO_H

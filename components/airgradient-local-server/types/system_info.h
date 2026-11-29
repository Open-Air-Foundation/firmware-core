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
// The CO2 sensor's own settings, decoded; read back, not set by the API.
struct Co2SensorInfo {
  uint8_t meter_control = 0;            // "meterControl"; on the S12 a set bit disables
  std::optional<float> pressure_hpa;    // "pressureHpa": the pressure it compensates for
  std::optional<int> co2_uncompensated; // "co2Uncompensated": ppm
  std::optional<int> abc_period_hours;  // "abcPeriodHours": 0 or 65535 is off
};

struct SystemInfo {
  char serial_number[24] = {};             // "serialNumber"
  char model[32] = {};                     // "model"
  char firmware[32] = {};                  // "firmware"
  std::optional<int> wifi_rssi;            // "wifiRssi" (dBm; omitted when unavailable)
  std::optional<Co2SensorInfo> co2_sensor; // "co2Sensor"; omitted until first read
  uint32_t boot = 0;                       // "boot": saturated uptime in completed minutes
};

#endif // AG_LOCAL_SERVER_SYSTEM_INFO_H

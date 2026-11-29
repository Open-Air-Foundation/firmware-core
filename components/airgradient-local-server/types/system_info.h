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
// The latest GPS fix (2D or 3D, with a position); each optional part is
// omitted from the payload when invalid.
struct LocationInfo {
  double latitude = 0.0;           // "latitude": degrees, + north (WGS84)
  double longitude = 0.0;          // "longitude": degrees, + east
  std::optional<float> altitude_m; // "gpsAltitude": m above mean sea level
  int fix = 0;                     // "gpsFix": 2 = 2D, 3 = 3D
  std::optional<int> satellites;   // "satellites": in use
  std::optional<float> hdop;       // "hdop"
  std::optional<int64_t> utc_s;    // "gpsTime": the fix's UTC time, unix s
};

struct SystemInfo {
  char serial_number[24] = {};          // "serialNumber"
  char model[32] = {};                  // "model"
  char firmware[32] = {};               // "firmware"
  std::optional<int> wifi_rssi;         // "wifiRssi" (dBm; omitted when unavailable)
  std::optional<LocationInfo> location; // the GPS fix; omitted without one
  uint32_t boot = 0;                    // "boot": saturated uptime in completed minutes
};

#endif // AG_LOCAL_SERVER_SYSTEM_INFO_H

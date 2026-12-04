/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef AG_WIFI_TYPES_H
#define AG_WIFI_TYPES_H

#include <cstddef>
#include <cstdint>
#include <functional>

// -- Sentinels --

inline constexpr int8_t WIFI_RSSI_INVALID = 0;
inline constexpr uint32_t WIFI_IP_INVALID = 0;

// Maximum number of scan results returned by a single scan call. The HAL
// drops anything beyond this even if the radio reports more APs.
inline constexpr uint16_t WIFI_SCAN_MAX_RESULTS = 32;

// Default DHCP acquisition timeout if not overridden via Kconfig.
inline constexpr uint32_t WIFI_DEFAULT_DHCP_TIMEOUT_MS = 15000;

// Maximum number of saved Wi-Fi networks (SSID/password pairs) the
// WifiManager credential store retains. Fixed compile-time cap.
inline constexpr uint8_t WIFI_MAX_SAVED_NETWORKS = 3;

inline constexpr uint16_t WIFI_MDNS_MAX_HOSTNAME_LENGTH = 63;
inline constexpr uint8_t WIFI_MDNS_MAX_SERVICE_LENGTH = 15;
inline constexpr uint8_t WIFI_MDNS_MAX_PROTOCOL_LENGTH = 7;

// NVS namespace for the saved-network store. Component-owned: products wire
// a ConfigStore on this namespace, they do not choose the value.
inline constexpr const char *WIFI_CREDS_NVS_NAMESPACE = "wifi_creds";

// -- Enums --

enum class WifiMode : uint8_t {
  Off,
  Sta,
  Ap,
  ApSta,
};

enum class WifiStaState : uint8_t {
  Disconnected,
  Connecting,
  Connected, // L2 associated, no IP yet
  GotIp,     // L3 ready, full connectivity
};

enum class WifiAuthMode : uint8_t {
  open,
  wep,
  wpa_psk,
  wpa2_psk,
  wpa_wpa2_psk,
  wpa3_psk,
  wpa2_wpa3_psk,
  wapi_psk,
  owe,
  unknown,
};

inline const char *wifi_auth_mode_to_string(WifiAuthMode m) {
  switch (m) {
  case WifiAuthMode::open:
    return "open";
  case WifiAuthMode::wep:
    return "wep";
  case WifiAuthMode::wpa_psk:
    return "wpa_psk";
  case WifiAuthMode::wpa2_psk:
    return "wpa2_psk";
  case WifiAuthMode::wpa_wpa2_psk:
    return "wpa_wpa2_psk";
  case WifiAuthMode::wpa3_psk:
    return "wpa3_psk";
  case WifiAuthMode::wpa2_wpa3_psk:
    return "wpa2_wpa3_psk";
  case WifiAuthMode::wapi_psk:
    return "wapi_psk";
  case WifiAuthMode::owe:
    return "owe";
  case WifiAuthMode::unknown:
  default:
    return "unknown";
  }
}

enum class WifiDisconnectReason : uint8_t {
  unknown,
  auth_failed,
  no_ap_found,
  assoc_failed,
  ap_disconnected,
  connection_lost,
  handshake_failed,
  dhcp_failed,
  requested_by_user,
};

inline const char *wifi_disconnect_reason_to_string(WifiDisconnectReason r) {
  switch (r) {
  case WifiDisconnectReason::unknown:
    return "unknown";
  case WifiDisconnectReason::auth_failed:
    return "auth_failed";
  case WifiDisconnectReason::no_ap_found:
    return "no_ap_found";
  case WifiDisconnectReason::assoc_failed:
    return "assoc_failed";
  case WifiDisconnectReason::ap_disconnected:
    return "ap_disconnected";
  case WifiDisconnectReason::connection_lost:
    return "connection_lost";
  case WifiDisconnectReason::handshake_failed:
    return "handshake_failed";
  case WifiDisconnectReason::dhcp_failed:
    return "dhcp_failed";
  case WifiDisconnectReason::requested_by_user:
    return "requested_by_user";
  }
  return "unknown";
}

enum class WifiPowerSave : uint8_t {
  None,
  MinModem,
  MaxModem,
};

// Persisted values: keep assignments stable.
enum class WifiBand : uint8_t {
  Unknown = 0,
  Ghz2_4 = 1,
  Ghz5 = 2,
};

enum class WifiMdnsLifecycle : uint8_t {
  StaIpAuto,
  Manual,
};

enum class WifiStatus : uint8_t {
  Ok,
  Failed,
  InvalidState,
  InvalidArgument,
  AlreadyInProgress,
  /// Returned when an auto-connect (empty SSID) is requested but no
  /// networks are saved in the credential store. See WifiStaConfig::ssid.
  NotFound,
};

// -- Data Structs --

struct WifiSavedNetwork {
  char ssid[33] = {};
  WifiBand last_band = WifiBand::Unknown;
};

struct WifiScanEntry {
  char ssid[33] = {};
  uint8_t bssid[6] = {};
  int8_t rssi = WIFI_RSSI_INVALID;
  WifiAuthMode auth_mode = WifiAuthMode::unknown;
  uint8_t channel = 0;
};

enum class WifiScanBand : uint8_t {
  Both,
  Ghz2_4,
  Ghz5,
};

struct WifiScanConfig {
  uint16_t max_results = 20;
  bool show_hidden = false;
  // Applies only to this explicit scan, not connection/reconnection scans.
  WifiScanBand band = WifiScanBand::Both;
};

struct WifiStaConfig {
  /// Empty string = auto-connect: resolve the best saved network by
  /// scanning, intersecting visible APs with the saved list, and ranking
  /// by RSSI. NotFound is returned if no networks are saved.
  char ssid[33] = {};
  char password[64] = {};      // ignored when ssid is empty
  uint8_t max_retry_count = 5; // 0 = no auto-retry
  uint32_t initial_retry_interval_ms = 1000;
  uint32_t max_retry_interval_ms = 30000; // backoff cap
};

struct WifiApConfig {
  char ssid[33] = {};     // required, caller provides
  char password[64] = {}; // empty = open; non-empty = WPA2-PSK
  uint8_t channel = 1;
  uint8_t max_connections = 4;
};

struct WifiStaticIpConfig {
  uint32_t ip = 0; // network byte order
  uint32_t netmask = 0;
  uint32_t gateway = 0;
  uint32_t dns_primary = 0; // 0 = no override
  uint32_t dns_secondary = 0;
};

struct WifiMdnsServiceRecord {
  const char *service_type = nullptr; // e.g., "_http._tcp"
  uint16_t port = 0;
  const char *const *txt_keys = nullptr; // parallel arrays
  const char *const *txt_values = nullptr;
  uint8_t txt_count = 0;
};

struct WifiMdnsConfig {
  const char *hostname = nullptr; // e.g., "airgradient-ab12"
  const WifiMdnsServiceRecord *services = nullptr;
  uint8_t service_count = 0;
};

struct WifiMdnsProfile {
  WifiMdnsConfig config = {};
  WifiMdnsLifecycle lifecycle = WifiMdnsLifecycle::StaIpAuto;
};

struct WifiStatusSnapshot {
  WifiMode mode = WifiMode::Off;
  WifiStaState sta_state = WifiStaState::Disconnected;
  uint32_t ip = WIFI_IP_INVALID;
  int8_t rssi = WIFI_RSSI_INVALID;
  uint8_t bssid[6] = {};
  uint8_t channel = 0;
  char ssid[33] = {};
  uint8_t ap_client_count = 0;
  WifiBand band = WifiBand::Unknown;
};

// -- Callbacks --

/// Invoked when the STA associates with an AP (L2 link up).
/// Query WifiManager::status_snapshot() for connection details.
using WifiConnectedCallback = std::function<void()>;

/// Invoked when the STA disconnects after retry exhaustion or explicit
/// disconnect(). reason indicates why the connection was lost.
using WifiDisconnectedCallback = std::function<void(WifiDisconnectReason reason)>;

/// Invoked when the STA acquires an IP address via DHCP or static config.
/// ip is in network byte order.
using WifiGotIpCallback = std::function<void(uint32_t ip)>;

/// Invoked when a scan completes. results points to an array of count
/// entries. The buffer is only valid for the duration of the callback —
/// callers must copy what they need.
using WifiScanCompleteCallback = std::function<void(const WifiScanEntry *results, uint16_t count)>;

/// Invoked when a client connects to the soft-AP. mac is the client's
/// 6-byte MAC address.
using WifiApClientJoinedCallback = std::function<void(const uint8_t mac[6])>;

/// Invoked when a client disconnects from the soft-AP.
using WifiApClientLeftCallback = std::function<void(const uint8_t mac[6])>;

#endif // AG_WIFI_TYPES_H

/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef POC_WIFI_STA_H
#define POC_WIFI_STA_H

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

// Brings up airgradient-wifi (EspWifiHal + WifiManager, credentials in the
// "wifi_creds" NVS namespace) and auto-connects to the saved networks.
// When that list is empty, the station config the Arduino firmware left in
// esp_wifi's own NVS storage is imported into it first, once.
// NVS must already be initialised (nvs_flash_init) by the caller.
// Returns ESP_OK on got-IP, ESP_ERR_NOT_FOUND when no network is saved or
// importable, ESP_ERR_TIMEOUT when no IP arrives within timeout_ms (the
// manager keeps retrying), or ESP_FAIL when the driver cannot start.
esp_err_t wifi_sta_connect_stored(uint32_t timeout_ms);

// After wifi_sta_connect_stored() returned ESP_ERR_TIMEOUT: waits up to
// timeout_ms more for an IP. True once connected.
bool wifi_sta_wait_ip(uint32_t timeout_ms);

// True while the station has an IP.
bool wifi_sta_connected();

// Starts a new auto-connect attempt. WifiManager stops after a disconnect it
// does not retry (for example auth_failed); the product decides when to try
// again.
esp_err_t wifi_sta_reconnect();

// What the start-up import did, for logging after the connect:
// "source=esp_wifi ssid_len=N status=S", "skipped (saved networks
// present)" or "none found".
const char *wifi_sta_import_summary();

// Writes the WiFi station MAC as 12 lowercase hex characters (the serial used
// in AirGradient server URLs). len must be at least 13.
bool wifi_sta_mac_serial(char *out, size_t len);

#endif // POC_WIFI_STA_H

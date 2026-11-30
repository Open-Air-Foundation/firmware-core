/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "wifi_sta.h"

#include <cstdio>
#include <cstring>

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

#include "drivers/esp_wifi_hal.h"
#include "nvs_config_store.h"
#include "services/wifi_manager.h"
#include "types/wifi_types.h"

static constexpr const char *TAG = "poc_wifi";

namespace {

constexpr EventBits_t kGotIpBit = BIT0;
EventGroupHandle_t s_events = nullptr;

EspWifiHal *s_hal = nullptr;
NvsConfigStore *s_creds = nullptr;
WifiManager *s_wifi = nullptr;

// Station config esp_wifi loaded from its own NVS storage at esp_wifi_init()
// (where the Arduino firmware keeps it). False when there is none.
bool read_esp_wifi_station_config(char (&ssid)[33], char (&password)[65]) {
  wifi_config_t stored = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &stored) != ESP_OK) {
    return false;
  }
  std::memcpy(ssid, stored.sta.ssid, sizeof(stored.sta.ssid));
  std::memcpy(password, stored.sta.password, sizeof(stored.sta.password));
  return ssid[0] != '\0';
}

char s_import_summary[64] = "not run";

// Copies the credentials the previous firmware left in NVS into the
// WifiManager list, once: only while that list is empty.
void import_previous_station_config() {
  if (s_wifi->has_saved_networks()) {
    ESP_LOGI(TAG, "saved networks present, no import");
    snprintf(s_import_summary, sizeof(s_import_summary), "skipped (saved networks present)");
    return;
  }
  char ssid[33] = {};
  char password[65] = {};
  const char *source = "esp_wifi";
  if (!read_esp_wifi_station_config(ssid, password)) {
    ESP_LOGW(TAG, "import: no station config in esp_wifi storage");
    snprintf(s_import_summary, sizeof(s_import_summary), "none found");
    return;
  }
  const WifiStatus st = s_wifi->add_network(ssid, password);
  ESP_LOGI(TAG, "import: source=%s ssid_len=%u status=%d", source,
           static_cast<unsigned>(std::strlen(ssid)), static_cast<int>(st));
  snprintf(s_import_summary, sizeof(s_import_summary), "source=%s ssid_len=%u status=%d",
           source, static_cast<unsigned>(std::strlen(ssid)), static_cast<int>(st));
  std::memset(password, 0, sizeof(password));
}

} // namespace

esp_err_t wifi_sta_connect_stored(uint32_t timeout_ms) {
  s_events = xEventGroupCreate();
  if (s_events == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  s_hal = new EspWifiHal();
  s_creds = new NvsConfigStore(WIFI_CREDS_NVS_NAMESPACE);
  s_wifi = new WifiManager(*s_hal, *s_creds);

  if (s_hal->init() != WifiStatus::Ok) {
    ESP_LOGE(TAG, "EspWifiHal init failed");
    return ESP_FAIL;
  }
  import_previous_station_config();

  s_wifi->set_on_got_ip([](uint32_t ip) {
    ESP_LOGI(TAG, "got ip=%u.%u.%u.%u", static_cast<unsigned>(ip & 0xff),
             static_cast<unsigned>((ip >> 8) & 0xff), static_cast<unsigned>((ip >> 16) & 0xff),
             static_cast<unsigned>((ip >> 24) & 0xff));
    xEventGroupSetBits(s_events, kGotIpBit);
  });
  s_wifi->set_on_disconnected([](WifiDisconnectReason reason) {
    ESP_LOGW(TAG, "disconnected reason=%d", static_cast<int>(reason));
    xEventGroupClearBits(s_events, kGotIpBit);
  });

  s_wifi->set_mode(WifiMode::Sta);
  WifiStaConfig sta{}; // empty ssid: auto-connect from the saved networks
  const WifiStatus st = s_wifi->connect(sta);
  if (st == WifiStatus::NotFound) {
    return ESP_ERR_NOT_FOUND;
  }
  if (st != WifiStatus::Ok) {
    ESP_LOGE(TAG, "connect failed: %d", static_cast<int>(st));
    return ESP_FAIL;
  }
  return wifi_sta_wait_ip(timeout_ms) ? ESP_OK : ESP_ERR_TIMEOUT;
}

bool wifi_sta_connected() {
  return s_events != nullptr && (xEventGroupGetBits(s_events) & kGotIpBit) != 0;
}

esp_err_t wifi_sta_reconnect() {
  if (s_wifi == nullptr) {
    return ESP_ERR_INVALID_STATE;
  }
  WifiStaConfig sta{};
  const WifiStatus st = s_wifi->connect(sta);
  ESP_LOGI(TAG, "reconnect: status=%d", static_cast<int>(st));
  return st == WifiStatus::Ok ? ESP_OK : ESP_FAIL;
}

bool wifi_sta_wait_ip(uint32_t timeout_ms) {
  if (s_events == nullptr) {
    return false;
  }
  const EventBits_t bits =
      xEventGroupWaitBits(s_events, kGotIpBit, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms));
  return (bits & kGotIpBit) != 0;
}

const char *wifi_sta_import_summary() { return s_import_summary; }

bool wifi_sta_mac_serial(char *out, size_t len) {
  uint8_t mac[6] = {};
  if (out == nullptr || len < 13 || esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) {
    return false;
  }
  snprintf(out, len, "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4],
           mac[5]);
  return true;
}

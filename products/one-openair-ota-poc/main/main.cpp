/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <cstdio>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "sdkconfig.h"

#include "backends/esp/esp_ota_image_writer.h"
#include "backends/wifi/wifi_http_ota_source.h"
#include "services/ota_updater.h"
#include "types/ota_types.h"

#include "arduino_config.h"
#include "ext_watchdog.h"
#include "poc_sensors.h"
#include "poc_config.h"
#include "wifi_sta.h"

static constexpr const char *TAG = "poc";

namespace {

void log_boot_info() {
  const esp_app_desc_t *app = esp_app_get_description();
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *boot = esp_ota_get_boot_partition();
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  if (running != nullptr) {
    esp_ota_get_state_partition(running, &state);
  }
  ESP_LOGI(TAG, "poc version=%s running=%s@0x%06lx boot=%s state=%d reset=%d idf=%s",
           app->version, running ? running->label : "?",
           running ? (unsigned long)running->address : 0UL, boot ? boot->label : "?",
           (int)state, (int)esp_reset_reason(), app->idf_ver);
}

// The field bootloader has app rollback enabled: an image staged by OTA boots
// in ESP_OTA_IMG_PENDING_VERIFY and is rolled back on the next reset unless it
// is marked valid. Called once WiFi works.
void confirm_running_image() {
  const esp_partition_t *running = esp_ota_get_running_partition();
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  if (running == nullptr || esp_ota_get_state_partition(running, &state) != ESP_OK ||
      state != ESP_OTA_IMG_PENDING_VERIFY) {
    return;
  }
  const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
  ESP_LOGI(TAG, "image marked valid: %s", esp_err_to_name(err));
}

// Opens the existing NVS. On failure the error is returned and NVS is left as
// it is: erasing it would delete the WiFi credentials.
esp_err_t open_nvs() {
  const esp_err_t err = nvs_flash_init();
  ESP_LOGI(TAG, "nvs=%s", esp_err_to_name(err));
  return err;
}

// Reads the Arduino config from SPIFFS and logs what was found.
ArduinoConfigInfo check_arduino_config() {
  const ArduinoConfigInfo info = read_arduino_config();
  ESP_LOGI(TAG, "spiffs=%s config_bytes=%ld parsed=%d model=%s httpDomain=%s",
           esp_err_to_name(info.mount), info.bytes, info.parsed ? 1 : 0, info.model,
           info.http_domain);
  return info;
}

// Waits for WiFi without a limit once the first connect timed out; the station
// keeps reconnecting in the background.
void wait_for_wifi() {
  uint32_t waited_ms = 0;
  while (!wifi_sta_wait_ip(poc::kWifiWaitLogIntervalMs)) {
    waited_ms += poc::kWifiWaitLogIntervalMs;
    ESP_LOGW(TAG, "waiting for WiFi");
    if (waited_ms >= poc::kWifiReconnectIntervalMs) {
      waited_ms = 0;
      wifi_sta_reconnect();
    }
  }
}

uint32_t delay_after(OtaStatus status) {
  if (status == OtaStatus::InvalidImage || status == OtaStatus::FlashError) {
    return poc::kOtaRetryAfterRejectMs;
  }
  return poc::kOtaCheckIntervalMs;
}

const char *ota_status_name(OtaStatus s) {
  switch (s) {
  case OtaStatus::Ok:
    return "Ok";
  case OtaStatus::UpToDate:
    return "UpToDate";
  case OtaStatus::Declined:
    return "Declined";
  case OtaStatus::TransportError:
    return "TransportError";
  case OtaStatus::ServerError:
    return "ServerError";
  case OtaStatus::FlashError:
    return "FlashError";
  case OtaStatus::InvalidImage:
    return "InvalidImage";
  case OtaStatus::InvalidArgument:
    return "InvalidArgument";
  case OtaStatus::Aborted:
    return "Aborted";
  }
  return "?";
}

// One OTA pull from domain. On Ok the new image is staged as the boot
// partition.
OtaStatus run_ota_once(const char *serial, const char *domain) {
  const OtaRequest request{serial, esp_app_get_description()->version, domain};
  WifiHttpOtaSource source(request);
  EspOtaImageWriter writer;
  OtaUpdater updater(source, writer);
  updater.set_on_progress([](const OtaProgress &p) {
    ESP_LOGI(TAG, "ota progress %u%% (%u/%u B)", p.percent, (unsigned)p.bytes_written,
             (unsigned)p.total_size);
  });
  const OtaStatus status = updater.run();
  ESP_LOGI(TAG, "ota status=%s written=%u", ota_status_name(status),
           (unsigned)writer.bytes_written());
  return status;
}

[[noreturn]] void idle_forever(const char *reason) {
  while (true) {
    ESP_LOGW(TAG, "idle: %s", reason);
    vTaskDelay(pdMS_TO_TICKS(poc::kIdleLogIntervalMs));
  }
}

} // namespace

extern "C" void app_main(void) {
  ext_watchdog_start();
  log_boot_info();

  if (open_nvs() != ESP_OK) {
    idle_forever("NVS unavailable, not erased");
  }
  const ArduinoConfigInfo config = check_arduino_config();
#if CONFIG_POC_ONE_OPENAIR_HW || CONFIG_POC_GEN10_HW
  poc_sensors_start();
#endif

  const esp_err_t wifi = wifi_sta_connect_stored(poc::kWifiConnectTimeoutMs);
  ESP_LOGI(TAG, "wifi result=%s", esp_err_to_name(wifi));
  ESP_LOGI(TAG, "wifi import: %s", wifi_sta_import_summary());
  if (wifi == ESP_ERR_TIMEOUT) {
    wait_for_wifi();
    ESP_LOGI(TAG, "wifi result=ESP_OK (late)");
  } else if (wifi != ESP_OK) {
    idle_forever("no WiFi");
  }
  confirm_running_image();

  char serial[13] = {};
  if (!wifi_sta_mac_serial(serial, sizeof(serial))) {
    idle_forever("no MAC");
  }
  // The Arduino config's httpDomain, when set, overrides the build-time default.
  const bool from_config = config.http_domain[0] != '\0';
  const char *domain = from_config ? config.http_domain : CONFIG_POC_OTA_HTTP_DOMAIN;
  ESP_LOGI(TAG, "ota domain=%s (%s) serial=%s", domain, from_config ? "config" : "default",
           serial);

  while (true) {
    const OtaStatus status = run_ota_once(serial, domain);
    if (status == OtaStatus::Ok) {
      ESP_LOGI(TAG, "update staged, restarting");
      vTaskDelay(pdMS_TO_TICKS(poc::kRestartDelayMs));
      esp_restart();
    }
    vTaskDelay(pdMS_TO_TICKS(delay_after(status)));
  }
}

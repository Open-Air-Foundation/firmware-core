/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "arduino_config.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "cJSON.h"
#include "esp_spiffs.h"

#include "poc_config.h"

namespace {

void copy_string_field(const cJSON *root, const char *key, char *out, size_t out_size) {
  const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
  if (cJSON_IsString(item) && item->valuestring != nullptr) {
    snprintf(out, out_size, "%s", item->valuestring);
  }
}

} // namespace

ArduinoConfigInfo read_arduino_config() {
  ArduinoConfigInfo info;

  esp_vfs_spiffs_conf_t conf = {};
  conf.base_path = poc::kSpiffsBasePath;
  conf.partition_label = nullptr;
  conf.max_files = 2;
  conf.format_if_mount_failed = false;
  info.mount = esp_vfs_spiffs_register(&conf);
  if (info.mount != ESP_OK) {
    return info;
  }

  FILE *f = fopen(poc::kArduinoConfigPath, "r");
  if (f != nullptr) {
    if (fseek(f, 0, SEEK_END) == 0) {
      info.bytes = ftell(f);
    }
    if (info.bytes > 0 && info.bytes <= poc::kArduinoConfigMaxBytes && fseek(f, 0, SEEK_SET) == 0) {
      char *text = static_cast<char *>(calloc(1, info.bytes + 1));
      if (text != nullptr) {
        const size_t n = fread(text, 1, info.bytes, f);
        cJSON *root = cJSON_ParseWithLength(text, n);
        if (cJSON_IsObject(root)) {
          info.parsed = true;
          copy_string_field(root, "model", info.model, sizeof(info.model));
          copy_string_field(root, "httpDomain", info.http_domain, sizeof(info.http_domain));
        }
        cJSON_Delete(root);
        free(text);
      }
    }
    fclose(f);
  }

  esp_vfs_spiffs_unregister(nullptr);
  return info;
}

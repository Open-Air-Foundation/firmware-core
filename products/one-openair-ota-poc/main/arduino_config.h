/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef POC_ARDUINO_CONFIG_H
#define POC_ARDUINO_CONFIG_H

#include "esp_err.h"

// What the PoC reads from the Arduino firmware's SPIFFS config file
// (/AgConfigure_Configuration.json, a JSON object).
struct ArduinoConfigInfo {
  esp_err_t mount = ESP_FAIL;  // esp_vfs_spiffs_register result
  long bytes = -1;             // file size, -1 when the file cannot be opened
  bool parsed = false;         // file is a JSON object
  char model[32] = {};         // "model", empty when absent
  char http_domain[256] = {};  // "httpDomain", empty when absent
};

// Mounts the SPIFFS partition (never formats it), reads the config file and
// unmounts again. Nothing is written.
ArduinoConfigInfo read_arduino_config();

#endif // POC_ARDUINO_CONFIG_H

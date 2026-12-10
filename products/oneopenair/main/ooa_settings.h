/**
 * AirGradient OneOpenAir — Persistent product settings
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_SETTINGS_H
#define OOA_SETTINGS_H

#include "config_store.h"
#include "ooa_types.h"

#include <string>

struct Settings {
  std::string country = "TH";
  bool use_fahrenheit = false;
  bool pm_use_us_aqi = false;
  int display_brightness_percent = 100;
  bool display_compensated_values = false;
  LedBarMode led_bar_mode = LedBarMode::Co2;
  int led_bar_brightness_percent = 100;

  int co2_abc_days = 8; // Zero disables automatic baseline calibration.
  int tvoc_learning_offset_hours = 12;
  int nox_learning_offset_hours = 12;
  bool extended_pm_measures = false;

  bool offline_mode = false;
  bool disable_cloud_connection = false;
  bool post_data_to_airgradient = true;
  ConfigurationControl configuration_control = ConfigurationControl::Both;
  std::string http_domain;
  std::string mqtt_broker_url;

  bool equals(const Settings &other) const;
  void print() const;
};

// Restore available fields over defaults. ERROR indicates at least one read failed.
ConfigStoreResult load_settings(ConfigStore &store, Settings &settings);
// Validate before writing individual keys. Commit once after all writes succeed.
bool save_settings(ConfigStore &store, const Settings &settings);

#endif // OOA_SETTINGS_H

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

struct SettingsData {
  std::string country = "TH";
  TemperatureUnit temperature_unit = TemperatureUnit::Celsius;
  PmStandard pm_standard = PmStandard::ugm3;
  int display_brightness = 100;
  bool display_compensated_values = false;
  LedMode led_mode = LedMode::Co2;
  int led_bar_brightness = 100;

  int co2_abc_days = 8;          // Zero disables automatic baseline calibration.
  int tvoc_learning_offset = 12; // Hours.
  int nox_learning_offset = 12;  // Hours.
  bool extended_pm_measures = false;

  bool offline_mode = false;
  bool cloud_connection = true;
  bool post_data_to_cloud = true;
  ConfigurationControl configuration_control = ConfigurationControl::Both;
  std::string http_domain;
  std::string mqtt_broker_url;

  bool operator==(const SettingsData &) const = default;
};

enum class SettingsSource { Local, Cloud };
enum class SettingsUpdateResult { Applied, Unchanged, Forbidden, Invalid, StorageError };

// Boot and runtime configuration are accessed from the same task.
class Settings {
public:
  explicit Settings(ConfigStore &store);
  Settings(const Settings &) = delete;
  Settings &operator=(const Settings &) = delete;

  // Restore available fields over defaults during startup.
  ConfigStoreResult load();
  // Write all default values, including keys already at their defaults in memory.
  SettingsUpdateResult reset();
  const SettingsData &data() const;
  bool equals(const SettingsData &target) const;
  void print() const;

  // Start with a copy of data() and edit the desired values. Only differences are written.
  SettingsUpdateResult update(SettingsSource source, const SettingsData &target);

  // Device interaction and provisioning write these independently of configuration ownership.
  SettingsUpdateResult set_offline_mode(bool enabled);
  SettingsUpdateResult set_cloud_connection(bool enabled);

private:
  SettingsUpdateResult persist(const SettingsData &target, bool write_all = false);

  ConfigStore &_store;
  SettingsData _data;
};

#endif // OOA_SETTINGS_H

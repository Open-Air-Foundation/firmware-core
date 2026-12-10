/**
 * AirGradient OneOpenAir — Settings persistence
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_settings.h"

#include "ag_log.h"

namespace {

constexpr char TAG[] = "OneOpenAirSettings";

constexpr char KEY_COUNTRY[] = "ctry";
constexpr char KEY_TEMPERATURE_UNIT[] = "tu";
constexpr char KEY_PM_STANDARD[] = "pms";
constexpr char KEY_DISPLAY_BRIGHTNESS[] = "db";
constexpr char KEY_COMPENSATED_VALUES[] = "dcv";
constexpr char KEY_LED_MODE[] = "lm";
constexpr char KEY_LED_BRIGHTNESS[] = "lbb";
constexpr char KEY_ABC_DAYS[] = "cad";
constexpr char KEY_TVOC_OFFSET[] = "tlo";
constexpr char KEY_NOX_OFFSET[] = "nlo";
constexpr char KEY_EXTENDED_PM[] = "epm";
constexpr char KEY_OFFLINE[] = "offl";
constexpr char KEY_CLOUD_CONNECTION[] = "ce";
constexpr char KEY_POST_DATA_TO_CLOUD[] = "pdc";
constexpr char KEY_CONFIG_CONTROL[] = "cc";
constexpr char KEY_HTTP_DOMAIN[] = "hd";
constexpr char KEY_MQTT_BROKER[] = "mbu";

constexpr int MAX_BRIGHTNESS = 100;
constexpr int MAX_ABC_DAYS = 200; // S8 register limit is 4800 hours.
constexpr int MAX_LEARNING_HOURS = 1000;
constexpr size_t MAX_ENDPOINT_LENGTH = 255;

bool in_range(int value, int min, int max) { return value >= min && value <= max; }

bool valid_endpoint(const std::string &value) {
  return value.size() <= MAX_ENDPOINT_LENGTH && value.find('\0') == std::string::npos;
}

const char *endpoint_for_log(const std::string &value) {
  // Endpoints can include credentials in userinfo or a query string.
  if (value.find_first_of("@?#") != std::string::npos) {
    return "<redacted>";
  }
  return value.c_str();
}

bool valid_country(const std::string &value) {
  const auto is_letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
  return value.size() == 2 && is_letter(value[0]) && is_letter(value[1]);
}

bool valid_temperature_unit(int value) {
  return value == static_cast<int>(TemperatureUnit::Celsius) ||
         value == static_cast<int>(TemperatureUnit::Fahrenheit);
}

bool valid_pm_standard(int value) {
  return value == static_cast<int>(PmStandard::ugm3) ||
         value == static_cast<int>(PmStandard::UsAqi);
}

bool valid_settings(const SettingsData &settings) {
  if (!valid_country(settings.country)) {
    return false;
  }
  if (!valid_temperature_unit(static_cast<int>(settings.temperature_unit))) {
    return false;
  }
  if (!valid_pm_standard(static_cast<int>(settings.pm_standard))) {
    return false;
  }
  if (!in_range(settings.display_brightness, 0, MAX_BRIGHTNESS) ||
      !in_range(settings.led_bar_brightness, 0, MAX_BRIGHTNESS)) {
    return false;
  }
  if (!in_range(static_cast<int>(settings.led_mode), static_cast<int>(LedMode::Co2),
                static_cast<int>(LedMode::Off))) {
    return false;
  }

  if (!in_range(settings.co2_abc_days, 0, MAX_ABC_DAYS)) {
    return false;
  }
  if (!in_range(settings.tvoc_learning_offset, 1, MAX_LEARNING_HOURS) ||
      !in_range(settings.nox_learning_offset, 1, MAX_LEARNING_HOURS)) {
    return false;
  }

  if (!in_range(static_cast<int>(settings.configuration_control),
                static_cast<int>(ConfigurationControl::Cloud),
                static_cast<int>(ConfigurationControl::Both))) {
    return false;
  }
  if (!valid_endpoint(settings.http_domain)) {
    return false;
  }
  if (!valid_endpoint(settings.mqtt_broker_url)) {
    return false;
  }
  return true;
}

// Continue restoring other keys after an error, but report it to the caller at the end.
bool record_read(ConfigStoreResult &status, ConfigStoreResult read) {
  if (read == ConfigStoreResult::ERROR) {
    status = ConfigStoreResult::ERROR;
  } else if (read == ConfigStoreResult::OK && status == ConfigStoreResult::NOT_FOUND) {
    status = ConfigStoreResult::OK;
  }
  return read == ConfigStoreResult::OK;
}

bool write_string_setting(ConfigStore &store, const char *key, const std::string &previous,
                          const std::string &value, bool write_all) {
  if (!write_all && previous == value) {
    return true;
  }
  return store.set_string(key, value) == ConfigStoreResult::OK;
}

bool write_int_setting(ConfigStore &store, const char *key, int previous, int value,
                       bool write_all) {
  if (!write_all && previous == value) {
    return true;
  }
  return store.set_int(key, value) == ConfigStoreResult::OK;
}

bool write_bool_setting(ConfigStore &store, const char *key, bool previous, bool value,
                        bool write_all) {
  if (!write_all && previous == value) {
    return true;
  }
  return store.set_bool(key, value) == ConfigStoreResult::OK;
}

bool save_presentation(ConfigStore &store, const SettingsData &settings,
                       const SettingsData &previous, bool write_all) {
  if (!write_string_setting(store, KEY_COUNTRY, previous.country, settings.country, write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_TEMPERATURE_UNIT, static_cast<int>(previous.temperature_unit),
                         static_cast<int>(settings.temperature_unit), write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_PM_STANDARD, static_cast<int>(previous.pm_standard),
                         static_cast<int>(settings.pm_standard), write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_DISPLAY_BRIGHTNESS, previous.display_brightness,
                         settings.display_brightness, write_all)) {
    return false;
  }
  if (!write_bool_setting(store, KEY_COMPENSATED_VALUES, previous.display_compensated_values,
                          settings.display_compensated_values, write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_LED_MODE, static_cast<int>(previous.led_mode),
                         static_cast<int>(settings.led_mode), write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_LED_BRIGHTNESS, previous.led_bar_brightness,
                         settings.led_bar_brightness, write_all)) {
    return false;
  }
  return true;
}

bool save_sensor_settings(ConfigStore &store, const SettingsData &settings,
                          const SettingsData &previous, bool write_all) {
  if (!write_int_setting(store, KEY_ABC_DAYS, previous.co2_abc_days, settings.co2_abc_days,
                         write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_TVOC_OFFSET, previous.tvoc_learning_offset,
                         settings.tvoc_learning_offset, write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_NOX_OFFSET, previous.nox_learning_offset,
                         settings.nox_learning_offset, write_all)) {
    return false;
  }
  if (!write_bool_setting(store, KEY_EXTENDED_PM, previous.extended_pm_measures,
                          settings.extended_pm_measures, write_all)) {
    return false;
  }
  return true;
}

bool save_connectivity(ConfigStore &store, const SettingsData &settings,
                       const SettingsData &previous, bool write_all) {
  if (!write_bool_setting(store, KEY_OFFLINE, previous.offline_mode, settings.offline_mode,
                          write_all)) {
    return false;
  }
  if (!write_bool_setting(store, KEY_CLOUD_CONNECTION, previous.cloud_connection,
                          settings.cloud_connection, write_all)) {
    return false;
  }
  if (!write_bool_setting(store, KEY_POST_DATA_TO_CLOUD, previous.post_data_to_cloud,
                          settings.post_data_to_cloud, write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_CONFIG_CONTROL,
                         static_cast<int>(previous.configuration_control),
                         static_cast<int>(settings.configuration_control), write_all)) {
    return false;
  }
  if (!write_string_setting(store, KEY_HTTP_DOMAIN, previous.http_domain, settings.http_domain,
                            write_all)) {
    return false;
  }
  if (!write_string_setting(store, KEY_MQTT_BROKER, previous.mqtt_broker_url,
                            settings.mqtt_broker_url, write_all)) {
    return false;
  }
  return true;
}

bool write_settings(ConfigStore &store, const SettingsData &settings, const SettingsData &previous,
                    bool write_all) {
  if (!save_presentation(store, settings, previous, write_all)) {
    return false;
  }
  if (!save_sensor_settings(store, settings, previous, write_all)) {
    return false;
  }
  if (!save_connectivity(store, settings, previous, write_all)) {
    return false;
  }
  if (store.commit() != ConfigStoreResult::OK) {
    return false;
  }
  return true;
}

bool update_allowed(SettingsSource source, const SettingsData &current,
                    const SettingsData &target) {
  if (target.offline_mode != current.offline_mode ||
      target.cloud_connection != current.cloud_connection) {
    return false;
  }

  switch (source) {
  case SettingsSource::Cloud:
    if (current.configuration_control == ConfigurationControl::Local) {
      return false;
    }
    if (target.configuration_control != current.configuration_control ||
        target.http_domain != current.http_domain ||
        target.post_data_to_cloud != current.post_data_to_cloud) {
      return false;
    }
    return true;
  case SettingsSource::Local:
    if (current.configuration_control == ConfigurationControl::Cloud) {
      // A local update can reclaim control in the same request.
      return target.configuration_control == ConfigurationControl::Local ||
             target.configuration_control == ConfigurationControl::Both;
    }
    return true;
  }
  return false;
}

} // namespace

Settings::Settings(ConfigStore &store) : _store(store) {}

const SettingsData &Settings::data() const { return _data; }

bool Settings::equals(const SettingsData &target) const {
  if (_data.country != target.country || _data.temperature_unit != target.temperature_unit ||
      _data.pm_standard != target.pm_standard) {
    return false;
  }
  if (_data.display_brightness != target.display_brightness ||
      _data.display_compensated_values != target.display_compensated_values) {
    return false;
  }
  if (_data.led_mode != target.led_mode || _data.led_bar_brightness != target.led_bar_brightness) {
    return false;
  }
  if (_data.co2_abc_days != target.co2_abc_days ||
      _data.extended_pm_measures != target.extended_pm_measures) {
    return false;
  }
  if (_data.tvoc_learning_offset != target.tvoc_learning_offset ||
      _data.nox_learning_offset != target.nox_learning_offset) {
    return false;
  }
  if (_data.offline_mode != target.offline_mode ||
      _data.cloud_connection != target.cloud_connection ||
      _data.post_data_to_cloud != target.post_data_to_cloud ||
      _data.configuration_control != target.configuration_control) {
    return false;
  }
  if (_data.http_domain != target.http_domain || _data.mqtt_broker_url != target.mqtt_broker_url) {
    return false;
  }
  return true;
}

void Settings::print() const {
  AG_LOGI(TAG,
          "country=%s temperature_unit=%d pm_standard=%d display_brightness=%d "
          "display_compensated_values=%d led_mode=%d led_bar_brightness=%d",
          _data.country.c_str(), static_cast<int>(_data.temperature_unit),
          static_cast<int>(_data.pm_standard), _data.display_brightness,
          _data.display_compensated_values, static_cast<int>(_data.led_mode),
          _data.led_bar_brightness);
  AG_LOGI(TAG,
          "co2_abc_days=%d tvoc_learning_offset=%d nox_learning_offset=%d "
          "extended_pm_measures=%d",
          _data.co2_abc_days, _data.tvoc_learning_offset, _data.nox_learning_offset,
          _data.extended_pm_measures);
  AG_LOGI(TAG,
          "offline_mode=%d cloud_connection=%d post_data_to_cloud=%d "
          "configuration_control=%d http_domain=%s mqtt_broker_url=%s",
          _data.offline_mode, _data.cloud_connection, _data.post_data_to_cloud,
          static_cast<int>(_data.configuration_control), endpoint_for_log(_data.http_domain),
          endpoint_for_log(_data.mqtt_broker_url));
}

ConfigStoreResult Settings::load() {
  _data = SettingsData{};
  auto status = ConfigStoreResult::NOT_FOUND;
  std::string text;
  bool flag;
  int value;

  if (record_read(status, _store.get_string(KEY_COUNTRY, text)) && valid_country(text)) {
    _data.country = text;
  }
  if (record_read(status, _store.get_int(KEY_TEMPERATURE_UNIT, value)) &&
      valid_temperature_unit(value)) {
    _data.temperature_unit = static_cast<TemperatureUnit>(value);
  }
  if (record_read(status, _store.get_int(KEY_PM_STANDARD, value)) && valid_pm_standard(value)) {
    _data.pm_standard = static_cast<PmStandard>(value);
  }
  if (record_read(status, _store.get_int(KEY_DISPLAY_BRIGHTNESS, value)) &&
      in_range(value, 0, MAX_BRIGHTNESS)) {
    _data.display_brightness = value;
  }
  if (record_read(status, _store.get_bool(KEY_COMPENSATED_VALUES, flag))) {
    _data.display_compensated_values = flag;
  }
  if (record_read(status, _store.get_int(KEY_LED_MODE, value)) &&
      in_range(value, static_cast<int>(LedMode::Co2), static_cast<int>(LedMode::Off))) {
    _data.led_mode = static_cast<LedMode>(value);
  }
  if (record_read(status, _store.get_int(KEY_LED_BRIGHTNESS, value)) &&
      in_range(value, 0, MAX_BRIGHTNESS)) {
    _data.led_bar_brightness = value;
  }

  if (record_read(status, _store.get_int(KEY_ABC_DAYS, value)) &&
      in_range(value, 0, MAX_ABC_DAYS)) {
    _data.co2_abc_days = value;
  }
  if (record_read(status, _store.get_int(KEY_TVOC_OFFSET, value)) &&
      in_range(value, 1, MAX_LEARNING_HOURS)) {
    _data.tvoc_learning_offset = value;
  }
  if (record_read(status, _store.get_int(KEY_NOX_OFFSET, value)) &&
      in_range(value, 1, MAX_LEARNING_HOURS)) {
    _data.nox_learning_offset = value;
  }
  if (record_read(status, _store.get_bool(KEY_EXTENDED_PM, flag))) {
    _data.extended_pm_measures = flag;
  }

  if (record_read(status, _store.get_bool(KEY_OFFLINE, flag))) {
    _data.offline_mode = flag;
  }
  if (record_read(status, _store.get_bool(KEY_CLOUD_CONNECTION, flag))) {
    _data.cloud_connection = flag;
  }
  if (record_read(status, _store.get_bool(KEY_POST_DATA_TO_CLOUD, flag))) {
    _data.post_data_to_cloud = flag;
  }
  if (record_read(status, _store.get_int(KEY_CONFIG_CONTROL, value)) &&
      in_range(value, static_cast<int>(ConfigurationControl::Cloud),
               static_cast<int>(ConfigurationControl::Both))) {
    _data.configuration_control = static_cast<ConfigurationControl>(value);
  }
  if (record_read(status, _store.get_string(KEY_HTTP_DOMAIN, text)) && valid_endpoint(text)) {
    _data.http_domain = text;
  }
  if (record_read(status, _store.get_string(KEY_MQTT_BROKER, text)) && valid_endpoint(text)) {
    _data.mqtt_broker_url = text;
  }

  print();
  return status;
}

SettingsUpdateResult Settings::reset() { return persist(SettingsData{}, /*write_all=*/true); }

SettingsUpdateResult Settings::update(SettingsSource source, const SettingsData &target) {
  if (equals(target)) {
    return SettingsUpdateResult::Unchanged;
  }
  if (!update_allowed(source, _data, target)) {
    return SettingsUpdateResult::Forbidden;
  }
  if (!valid_settings(target)) {
    return SettingsUpdateResult::Invalid;
  }
  return persist(target);
}

SettingsUpdateResult Settings::set_offline_mode(bool enabled) {
  if (_data.offline_mode == enabled) {
    return SettingsUpdateResult::Unchanged;
  }
  SettingsData next = _data;
  next.offline_mode = enabled;
  return persist(next);
}

SettingsUpdateResult Settings::set_cloud_connection(bool enabled) {
  if (_data.cloud_connection == enabled) {
    return SettingsUpdateResult::Unchanged;
  }
  SettingsData next = _data;
  next.cloud_connection = enabled;
  return persist(next);
}

SettingsUpdateResult Settings::persist(const SettingsData &target, bool write_all) {
  if (!write_settings(_store, target, _data, write_all)) {
    // A key write can take effect before a later write or the commit fails.
    if (!write_settings(_store, _data, target, /*write_all=*/false)) {
      AG_LOGE(TAG, "Could not restore saved settings after a failed update");
    }
    return SettingsUpdateResult::StorageError;
  }
  _data = target;
  return SettingsUpdateResult::Applied;
}

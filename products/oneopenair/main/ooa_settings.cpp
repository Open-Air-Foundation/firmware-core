/**
 * AirGradient OneOpenAir — Settings persistence
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_settings.h"

#include "ag_log.h"

namespace {

constexpr char TAG[] = "OneOpenAirSettings";

constexpr char KEY_COUNTRY[] = "country";
constexpr char KEY_FAHRENHEIT[] = "uf";
constexpr char KEY_US_AQI[] = "pmu";
constexpr char KEY_DISPLAY_BRIGHTNESS[] = "display_bright";
constexpr char KEY_COMPENSATED_VALUES[] = "disp_comp";
constexpr char KEY_LED_MODE[] = "led_mode";
constexpr char KEY_LED_BRIGHTNESS[] = "led_bright";
constexpr char KEY_ABC_DAYS[] = "cad";
constexpr char KEY_TVOC_OFFSET[] = "tlo";
constexpr char KEY_NOX_OFFSET[] = "nlo";
constexpr char KEY_EXTENDED_PM[] = "ext_pm";
constexpr char KEY_OFFLINE[] = "offline";
constexpr char KEY_DISABLE_CLOUD[] = "dc";
constexpr char KEY_POST_DATA[] = "post_data";
constexpr char KEY_CONFIG_CONTROL[] = "cc";
constexpr char KEY_HTTP_DOMAIN[] = "http_domain";
constexpr char KEY_MQTT_BROKER[] = "mqtt_broker";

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

bool valid_settings(const SettingsData &settings) {
  if (!valid_country(settings.country)) {
    return false;
  }
  if (!in_range(settings.display_brightness_percent, 0, MAX_BRIGHTNESS) ||
      !in_range(settings.led_bar_brightness_percent, 0, MAX_BRIGHTNESS)) {
    return false;
  }
  if (!in_range(static_cast<int>(settings.led_bar_mode), static_cast<int>(LedBarMode::Co2),
                static_cast<int>(LedBarMode::Off))) {
    return false;
  }

  if (!in_range(settings.co2_abc_days, 0, MAX_ABC_DAYS)) {
    return false;
  }
  if (!in_range(settings.tvoc_learning_offset_hours, 1, MAX_LEARNING_HOURS) ||
      !in_range(settings.nox_learning_offset_hours, 1, MAX_LEARNING_HOURS)) {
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
  if (!write_bool_setting(store, KEY_FAHRENHEIT, previous.use_fahrenheit, settings.use_fahrenheit,
                          write_all)) {
    return false;
  }
  if (!write_bool_setting(store, KEY_US_AQI, previous.pm_use_us_aqi, settings.pm_use_us_aqi,
                          write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_DISPLAY_BRIGHTNESS, previous.display_brightness_percent,
                         settings.display_brightness_percent, write_all)) {
    return false;
  }
  if (!write_bool_setting(store, KEY_COMPENSATED_VALUES, previous.display_compensated_values,
                          settings.display_compensated_values, write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_LED_MODE, static_cast<int>(previous.led_bar_mode),
                         static_cast<int>(settings.led_bar_mode), write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_LED_BRIGHTNESS, previous.led_bar_brightness_percent,
                         settings.led_bar_brightness_percent, write_all)) {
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
  if (!write_int_setting(store, KEY_TVOC_OFFSET, previous.tvoc_learning_offset_hours,
                         settings.tvoc_learning_offset_hours, write_all)) {
    return false;
  }
  if (!write_int_setting(store, KEY_NOX_OFFSET, previous.nox_learning_offset_hours,
                         settings.nox_learning_offset_hours, write_all)) {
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
  if (!write_bool_setting(store, KEY_DISABLE_CLOUD, previous.disable_cloud_connection,
                          settings.disable_cloud_connection, write_all)) {
    return false;
  }
  if (!write_bool_setting(store, KEY_POST_DATA, previous.post_data_to_airgradient,
                          settings.post_data_to_airgradient, write_all)) {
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
      target.disable_cloud_connection != current.disable_cloud_connection) {
    return false;
  }

  switch (source) {
  case SettingsSource::Cloud:
    if (current.configuration_control == ConfigurationControl::Local) {
      return false;
    }
    if (target.configuration_control != current.configuration_control ||
        target.http_domain != current.http_domain ||
        target.post_data_to_airgradient != current.post_data_to_airgradient) {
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
  if (_data.country != target.country || _data.use_fahrenheit != target.use_fahrenheit ||
      _data.pm_use_us_aqi != target.pm_use_us_aqi) {
    return false;
  }
  if (_data.display_brightness_percent != target.display_brightness_percent ||
      _data.display_compensated_values != target.display_compensated_values) {
    return false;
  }
  if (_data.led_bar_mode != target.led_bar_mode ||
      _data.led_bar_brightness_percent != target.led_bar_brightness_percent) {
    return false;
  }
  if (_data.co2_abc_days != target.co2_abc_days ||
      _data.extended_pm_measures != target.extended_pm_measures) {
    return false;
  }
  if (_data.tvoc_learning_offset_hours != target.tvoc_learning_offset_hours ||
      _data.nox_learning_offset_hours != target.nox_learning_offset_hours) {
    return false;
  }
  if (_data.offline_mode != target.offline_mode ||
      _data.disable_cloud_connection != target.disable_cloud_connection ||
      _data.post_data_to_airgradient != target.post_data_to_airgradient ||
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
          "country=%s use_fahrenheit=%d pm_use_us_aqi=%d display_brightness_percent=%d "
          "display_compensated_values=%d led_bar_mode=%d led_bar_brightness_percent=%d",
          _data.country.c_str(), _data.use_fahrenheit, _data.pm_use_us_aqi,
          _data.display_brightness_percent, _data.display_compensated_values,
          static_cast<int>(_data.led_bar_mode), _data.led_bar_brightness_percent);
  AG_LOGI(TAG,
          "co2_abc_days=%d tvoc_learning_offset_hours=%d nox_learning_offset_hours=%d "
          "extended_pm_measures=%d",
          _data.co2_abc_days, _data.tvoc_learning_offset_hours, _data.nox_learning_offset_hours,
          _data.extended_pm_measures);
  AG_LOGI(TAG,
          "offline_mode=%d disable_cloud_connection=%d post_data_to_airgradient=%d "
          "configuration_control=%d http_domain=%s mqtt_broker_url=%s",
          _data.offline_mode, _data.disable_cloud_connection, _data.post_data_to_airgradient,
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
  if (record_read(status, _store.get_bool(KEY_FAHRENHEIT, flag))) {
    _data.use_fahrenheit = flag;
  }
  if (record_read(status, _store.get_bool(KEY_US_AQI, flag))) {
    _data.pm_use_us_aqi = flag;
  }
  if (record_read(status, _store.get_int(KEY_DISPLAY_BRIGHTNESS, value)) &&
      in_range(value, 0, MAX_BRIGHTNESS)) {
    _data.display_brightness_percent = value;
  }
  if (record_read(status, _store.get_bool(KEY_COMPENSATED_VALUES, flag))) {
    _data.display_compensated_values = flag;
  }
  if (record_read(status, _store.get_int(KEY_LED_MODE, value)) &&
      in_range(value, static_cast<int>(LedBarMode::Co2), static_cast<int>(LedBarMode::Off))) {
    _data.led_bar_mode = static_cast<LedBarMode>(value);
  }
  if (record_read(status, _store.get_int(KEY_LED_BRIGHTNESS, value)) &&
      in_range(value, 0, MAX_BRIGHTNESS)) {
    _data.led_bar_brightness_percent = value;
  }

  if (record_read(status, _store.get_int(KEY_ABC_DAYS, value)) &&
      in_range(value, 0, MAX_ABC_DAYS)) {
    _data.co2_abc_days = value;
  }
  if (record_read(status, _store.get_int(KEY_TVOC_OFFSET, value)) &&
      in_range(value, 1, MAX_LEARNING_HOURS)) {
    _data.tvoc_learning_offset_hours = value;
  }
  if (record_read(status, _store.get_int(KEY_NOX_OFFSET, value)) &&
      in_range(value, 1, MAX_LEARNING_HOURS)) {
    _data.nox_learning_offset_hours = value;
  }
  if (record_read(status, _store.get_bool(KEY_EXTENDED_PM, flag))) {
    _data.extended_pm_measures = flag;
  }

  if (record_read(status, _store.get_bool(KEY_OFFLINE, flag))) {
    _data.offline_mode = flag;
  }
  if (record_read(status, _store.get_bool(KEY_DISABLE_CLOUD, flag))) {
    _data.disable_cloud_connection = flag;
  }
  if (record_read(status, _store.get_bool(KEY_POST_DATA, flag))) {
    _data.post_data_to_airgradient = flag;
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

SettingsUpdateResult Settings::set_cloud_connection_disabled(bool disabled) {
  if (_data.disable_cloud_connection == disabled) {
    return SettingsUpdateResult::Unchanged;
  }
  SettingsData next = _data;
  next.disable_cloud_connection = disabled;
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

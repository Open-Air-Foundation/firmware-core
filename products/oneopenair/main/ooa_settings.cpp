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

bool valid_settings(const Settings &settings) {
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

bool save_presentation(ConfigStore &store, const Settings &settings) {
  if (store.set_string(KEY_COUNTRY, settings.country) != ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_bool(KEY_FAHRENHEIT, settings.use_fahrenheit) != ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_bool(KEY_US_AQI, settings.pm_use_us_aqi) != ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_int(KEY_DISPLAY_BRIGHTNESS, settings.display_brightness_percent) !=
      ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_bool(KEY_COMPENSATED_VALUES, settings.display_compensated_values) !=
      ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_int(KEY_LED_MODE, static_cast<int>(settings.led_bar_mode)) !=
      ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_int(KEY_LED_BRIGHTNESS, settings.led_bar_brightness_percent) !=
      ConfigStoreResult::OK) {
    return false;
  }
  return true;
}

bool save_sensor_settings(ConfigStore &store, const Settings &settings) {
  if (store.set_int(KEY_ABC_DAYS, settings.co2_abc_days) != ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_int(KEY_TVOC_OFFSET, settings.tvoc_learning_offset_hours) !=
      ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_int(KEY_NOX_OFFSET, settings.nox_learning_offset_hours) != ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_bool(KEY_EXTENDED_PM, settings.extended_pm_measures) != ConfigStoreResult::OK) {
    return false;
  }
  return true;
}

bool save_connectivity(ConfigStore &store, const Settings &settings) {
  if (store.set_bool(KEY_OFFLINE, settings.offline_mode) != ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_bool(KEY_DISABLE_CLOUD, settings.disable_cloud_connection) !=
      ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_bool(KEY_POST_DATA, settings.post_data_to_airgradient) != ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_int(KEY_CONFIG_CONTROL, static_cast<int>(settings.configuration_control)) !=
      ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_string(KEY_HTTP_DOMAIN, settings.http_domain) != ConfigStoreResult::OK) {
    return false;
  }
  if (store.set_string(KEY_MQTT_BROKER, settings.mqtt_broker_url) != ConfigStoreResult::OK) {
    return false;
  }
  return true;
}

} // namespace

bool Settings::equals(const Settings &other) const {
  if (country != other.country || use_fahrenheit != other.use_fahrenheit ||
      pm_use_us_aqi != other.pm_use_us_aqi) {
    return false;
  }
  if (display_brightness_percent != other.display_brightness_percent ||
      display_compensated_values != other.display_compensated_values) {
    return false;
  }
  if (led_bar_mode != other.led_bar_mode ||
      led_bar_brightness_percent != other.led_bar_brightness_percent) {
    return false;
  }
  if (co2_abc_days != other.co2_abc_days || extended_pm_measures != other.extended_pm_measures) {
    return false;
  }
  if (tvoc_learning_offset_hours != other.tvoc_learning_offset_hours ||
      nox_learning_offset_hours != other.nox_learning_offset_hours) {
    return false;
  }
  if (offline_mode != other.offline_mode ||
      disable_cloud_connection != other.disable_cloud_connection ||
      post_data_to_airgradient != other.post_data_to_airgradient ||
      configuration_control != other.configuration_control) {
    return false;
  }
  if (http_domain != other.http_domain || mqtt_broker_url != other.mqtt_broker_url) {
    return false;
  }
  return true;
}

void Settings::print() const {
  AG_LOGI(TAG,
          "country=%s use_fahrenheit=%d pm_use_us_aqi=%d display_brightness_percent=%d "
          "display_compensated_values=%d led_bar_mode=%d led_bar_brightness_percent=%d",
          country.c_str(), use_fahrenheit, pm_use_us_aqi, display_brightness_percent,
          display_compensated_values, static_cast<int>(led_bar_mode), led_bar_brightness_percent);
  AG_LOGI(TAG,
          "co2_abc_days=%d tvoc_learning_offset_hours=%d nox_learning_offset_hours=%d "
          "extended_pm_measures=%d",
          co2_abc_days, tvoc_learning_offset_hours, nox_learning_offset_hours,
          extended_pm_measures);
  AG_LOGI(TAG,
          "offline_mode=%d disable_cloud_connection=%d post_data_to_airgradient=%d "
          "configuration_control=%d http_domain=%s mqtt_broker_url=%s",
          offline_mode, disable_cloud_connection, post_data_to_airgradient,
          static_cast<int>(configuration_control), endpoint_for_log(http_domain),
          endpoint_for_log(mqtt_broker_url));
}

ConfigStoreResult load_settings(ConfigStore &store, Settings &settings) {
  settings = Settings{};
  auto status = ConfigStoreResult::NOT_FOUND;
  std::string text;
  bool flag;
  int value;

  if (record_read(status, store.get_string(KEY_COUNTRY, text)) && valid_country(text)) {
    settings.country = text;
  }
  if (record_read(status, store.get_bool(KEY_FAHRENHEIT, flag))) {
    settings.use_fahrenheit = flag;
  }
  if (record_read(status, store.get_bool(KEY_US_AQI, flag))) {
    settings.pm_use_us_aqi = flag;
  }
  if (record_read(status, store.get_int(KEY_DISPLAY_BRIGHTNESS, value)) &&
      in_range(value, 0, MAX_BRIGHTNESS)) {
    settings.display_brightness_percent = value;
  }
  if (record_read(status, store.get_bool(KEY_COMPENSATED_VALUES, flag))) {
    settings.display_compensated_values = flag;
  }
  if (record_read(status, store.get_int(KEY_LED_MODE, value)) &&
      in_range(value, static_cast<int>(LedBarMode::Co2), static_cast<int>(LedBarMode::Off))) {
    settings.led_bar_mode = static_cast<LedBarMode>(value);
  }
  if (record_read(status, store.get_int(KEY_LED_BRIGHTNESS, value)) &&
      in_range(value, 0, MAX_BRIGHTNESS)) {
    settings.led_bar_brightness_percent = value;
  }

  if (record_read(status, store.get_int(KEY_ABC_DAYS, value)) && in_range(value, 0, MAX_ABC_DAYS)) {
    settings.co2_abc_days = value;
  }
  if (record_read(status, store.get_int(KEY_TVOC_OFFSET, value)) &&
      in_range(value, 1, MAX_LEARNING_HOURS)) {
    settings.tvoc_learning_offset_hours = value;
  }
  if (record_read(status, store.get_int(KEY_NOX_OFFSET, value)) &&
      in_range(value, 1, MAX_LEARNING_HOURS)) {
    settings.nox_learning_offset_hours = value;
  }
  if (record_read(status, store.get_bool(KEY_EXTENDED_PM, flag))) {
    settings.extended_pm_measures = flag;
  }

  if (record_read(status, store.get_bool(KEY_OFFLINE, flag))) {
    settings.offline_mode = flag;
  }
  if (record_read(status, store.get_bool(KEY_DISABLE_CLOUD, flag))) {
    settings.disable_cloud_connection = flag;
  }
  if (record_read(status, store.get_bool(KEY_POST_DATA, flag))) {
    settings.post_data_to_airgradient = flag;
  }
  if (record_read(status, store.get_int(KEY_CONFIG_CONTROL, value)) &&
      in_range(value, static_cast<int>(ConfigurationControl::Cloud),
               static_cast<int>(ConfigurationControl::Both))) {
    settings.configuration_control = static_cast<ConfigurationControl>(value);
  }
  if (record_read(status, store.get_string(KEY_HTTP_DOMAIN, text)) && valid_endpoint(text)) {
    settings.http_domain = text;
  }
  if (record_read(status, store.get_string(KEY_MQTT_BROKER, text)) && valid_endpoint(text)) {
    settings.mqtt_broker_url = text;
  }
  return status;
}

bool save_settings(ConfigStore &store, const Settings &settings) {
  if (!valid_settings(settings)) {
    return false;
  }
  if (!save_presentation(store, settings)) {
    return false;
  }
  if (!save_sensor_settings(store, settings)) {
    return false;
  }
  if (!save_connectivity(store, settings)) {
    return false;
  }
  if (store.commit() != ConfigStoreResult::OK) {
    return false;
  }
  return true;
}

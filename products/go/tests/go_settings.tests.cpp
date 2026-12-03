/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "go_settings.h"
#include "go_runtime_policy.h"

#include <cstddef>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <type_traits>
#include <variant>

#include <catch2/catch_test_macros.hpp>

// ============================================================================
// FakeConfigStore — in-memory ConfigStore for round-trip testing
// ============================================================================

class FakeConfigStore : public ConfigStore {
public:
  ConfigStoreResult get_int(const char *key, int &out) override {
    auto it = _ints.find(key);
    if (it == _ints.end()) {
      return ConfigStoreResult::NOT_FOUND;
    }
    out = it->second;
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult set_int(const char *key, int value) override {
    if (should_fail_write()) {
      return ConfigStoreResult::ERROR;
    }
    _ints[key] = value;
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult get_bool(const char *key, bool &out) override {
    auto it = _bools.find(key);
    if (it == _bools.end()) {
      return ConfigStoreResult::NOT_FOUND;
    }
    out = it->second;
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult set_bool(const char *key, bool value) override {
    if (should_fail_write()) {
      return ConfigStoreResult::ERROR;
    }
    _bools[key] = value;
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult get_string(const char *key, std::string &out) override {
    auto it = _strings.find(key);
    if (it == _strings.end()) {
      return ConfigStoreResult::NOT_FOUND;
    }
    out = it->second;
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult set_string(const char *key, const std::string &value) override {
    if (should_fail_write()) {
      return ConfigStoreResult::ERROR;
    }
    _strings[key] = value;
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult get_float(const char *key, float &out) override {
    auto it = _floats.find(key);
    if (it == _floats.end()) {
      return ConfigStoreResult::NOT_FOUND;
    }
    out = it->second;
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult set_float(const char *key, float value) override {
    if (should_fail_write()) {
      return ConfigStoreResult::ERROR;
    }
    _floats[key] = value;
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult get_blob(const char *key, void *out, size_t size) override {
    auto it = _blobs.find(key);
    if (it == _blobs.end()) {
      return ConfigStoreResult::NOT_FOUND;
    }
    if (it->second.size() != size) {
      return ConfigStoreResult::ERROR;
    }
    std::memcpy(out, it->second.data(), size);
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult set_blob(const char *key, const void *data, size_t size) override {
    if (should_fail_write()) {
      return ConfigStoreResult::ERROR;
    }
    _blobs[key] = std::string(static_cast<const char *>(data), size);
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult erase(const char *key) override {
    _ints.erase(key);
    _bools.erase(key);
    _strings.erase(key);
    _floats.erase(key);
    _blobs.erase(key);
    return ConfigStoreResult::OK;
  }

  ConfigStoreResult commit() override {
    if (_fail_writes) {
      return ConfigStoreResult::ERROR;
    }
    _committed = true;
    return ConfigStoreResult::OK;
  }

  bool committed() const { return _committed; }
  void set_fail_writes(bool fail) { _fail_writes = fail; }
  void set_fail_write_at(std::size_t write) { _fail_write_at = write; }
  std::size_t write_attempt_count() const { return _write_attempt_count; }
  bool has_int(const char *key) const { return _ints.count(key) > 0; }
  bool has_float(const char *key) const { return _floats.count(key) > 0; }

private:
  bool should_fail_write() {
    ++_write_attempt_count;
    return _fail_writes || (_fail_write_at != 0 && _write_attempt_count == _fail_write_at);
  }

  std::map<std::string, int> _ints;
  std::map<std::string, bool> _bools;
  std::map<std::string, std::string> _strings;
  std::map<std::string, float> _floats;
  std::map<std::string, std::string> _blobs;
  bool _committed = false;
  bool _fail_writes = false;
  std::size_t _fail_write_at = 0;
  std::size_t _write_attempt_count = 0;
};

static constexpr std::size_t GO_SETTINGS_WRITE_COUNT = 35;

// ============================================================================
// Defaults — load from empty store returns struct defaults
// ============================================================================

TEST_CASE("load from empty store returns struct defaults", "[settings]") {
  FakeConfigStore store;
  GoSettings s = load_go_settings(store);

  REQUIRE(s.tracking_interval_seconds == 10);
  REQUIRE(s.idle_interval_seconds == 300);
  REQUIRE(s.gps_mode == GpsMode::OnWhenTracking);
  REQUIRE(s.wifi_enabled == false);
  REQUIRE(s.use_fahrenheit == false);
  REQUIRE(s.use_feet == false);
  REQUIRE(s.pm_use_usaqi == false);
  REQUIRE(s.auto_lock_seconds == 10);
  REQUIRE(s.back_led_indicator == BackLedIndicator::Aqi);
  REQUIRE(s.disable_cloud == false);
  REQUIRE(s.configuration_control == ConfigurationControl::Both);
  REQUIRE(s.co2_abc_days == CO2_ABC_DAYS_DEFAULT);
  REQUIRE(s.tvoc_learning_offset == LEARNING_OFFSET_HOURS_DEFAULT);
  REQUIRE(s.nox_learning_offset == LEARNING_OFFSET_HOURS_DEFAULT);
  REQUIRE(s.static_ip.ip == 0);
  REQUIRE(s.static_ip.netmask == 0);
  REQUIRE(s.static_ip.gateway == 0);
  REQUIRE(s.static_ip.dns_primary == 0);
  REQUIRE(s.static_ip.dns_secondary == 0);
  REQUIRE(s.onboarding_done == false);
  REQUIRE(s.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::None);
  REQUIRE(s.corrections.temperature.algorithm == LinearCorrectionAlgorithm::None);
  REQUIRE(s.corrections.humidity.algorithm == LinearCorrectionAlgorithm::None);
}

// ============================================================================
// Measurement intervals — independent preferences, migration, and validation
// ============================================================================

TEST_CASE("energy saving interval migrates independently of the normal interval",
          "[settings][interval]") {
  for (int mode : {0, 1, 2}) {
    FakeConfigStore store;
    REQUIRE(store.set_int("mi", 17) == ConfigStoreResult::OK);
    REQUIRE(store.set_int("opm", static_cast<int>(mode)) == ConfigStoreResult::OK);
    auto settings = load_go_settings(store);
    CHECK(settings.tracking_interval_seconds == 17);
    CHECK(settings.idle_interval_seconds == 300);
    CHECK(settings.active_measure_interval_seconds() == 300);
    REQUIRE(save_go_settings(store, settings));
    CHECK(load_go_settings(store).equals(settings));
  }
}

TEST_CASE("Idle interval preserves valid seconds across Wi-Fi changes", "[settings][interval]") {
  for (int interval : {300, 301, 420, 900, 3599, 3600}) {
    CAPTURE(interval);
    FakeConfigStore store;
    GoSettings settings;
    settings.tracking_interval_seconds = 17;
    settings.idle_interval_seconds = interval;
    for (bool wifi_enabled : {false, true}) {
      settings.wifi_enabled = wifi_enabled;
      REQUIRE(save_go_settings(store, settings));
      auto loaded = load_go_settings(store);
      CHECK(loaded.equals(settings));
      CHECK(loaded.active_measure_interval_seconds() == interval);
    }
    auto changed = settings;
    changed.idle_interval_seconds = interval == 300 ? 900 : 300;
    CHECK_FALSE(changed.equals(settings));
  }
}

TEST_CASE("Idle rejects out-of-range intervals and recovers invalid stored values",
          "[settings][interval]") {
  for (int interval : {-1, 0, 1, 3, 10, 17, 30, 60, 299, 3601}) {
    CAPTURE(interval);
    FakeConfigStore store;
    GoSettings settings;
    settings.idle_interval_seconds = interval;
    CHECK_FALSE(is_go_settings_valid(settings));
    CHECK_FALSE(save_go_settings(store, settings));
    CHECK(store.write_attempt_count() == 0);
    REQUIRE(store.set_int("es_mi", interval) == ConfigStoreResult::OK);
    REQUIRE(store.set_int("mi", 17) == ConfigStoreResult::OK);
    const int writes_before_load = store.write_attempt_count();
    const auto loaded = load_go_settings(store);
    CHECK(loaded.idle_interval_seconds == 300);
    CHECK(loaded.tracking_interval_seconds == 17);
    CHECK(store.write_attempt_count() == writes_before_load);
    REQUIRE(save_go_settings(store, loaded));
    int persisted = 0;
    REQUIRE(store.get_int("es_mi", persisted) == ConfigStoreResult::OK);
    CHECK(persisted == 300);
  }
}

// ============================================================================
// First-boot onboarding flag — absent key defaults false; round-trips
// ============================================================================

TEST_CASE("onboarding_done absent key loads as false", "[settings][onboarding]") {
  FakeConfigStore store;
  REQUIRE(load_go_settings(store).onboarding_done == false);
}

TEST_CASE("onboarding_done round-trips true", "[settings][onboarding]") {
  FakeConfigStore store;

  GoSettings original;
  original.onboarding_done = true;
  REQUIRE(save_go_settings(store, original));

  REQUIRE(load_go_settings(store).onboarding_done == true);
}

TEST_CASE("onboarding_done round-trips false", "[settings][onboarding]") {
  FakeConfigStore store;

  // Persist true first, then re-save false to confirm it overwrites.
  GoSettings on;
  on.onboarding_done = true;
  REQUIRE(save_go_settings(store, on));

  GoSettings off;
  off.onboarding_done = false;
  REQUIRE(save_go_settings(store, off));

  REQUIRE(load_go_settings(store).onboarding_done == false);
}

// ============================================================================
// Round-trip — save then load preserves every field
// ============================================================================

TEST_CASE("save then load round-trips all fields", "[settings]") {
  FakeConfigStore store;

  GoSettings original;
  original.tracking_interval_seconds = 60;
  original.gps_mode = GpsMode::AlwaysOff;
  original.wifi_enabled = false;
  original.use_fahrenheit = true;
  original.use_feet = true;
  original.pm_use_usaqi = true;
  original.auto_lock_seconds = 30;
  original.configuration_control = ConfigurationControl::Local;
  original.co2_abc_days = 200;
  original.tvoc_learning_offset = 24;
  original.nox_learning_offset = 48;

  REQUIRE(save_go_settings(store, original));
  REQUIRE(store.committed());

  GoSettings loaded = load_go_settings(store);

  REQUIRE(loaded.tracking_interval_seconds == original.tracking_interval_seconds);
  REQUIRE(loaded.gps_mode == original.gps_mode);
  REQUIRE(loaded.wifi_enabled == original.wifi_enabled);
  REQUIRE(loaded.use_fahrenheit == original.use_fahrenheit);
  REQUIRE(loaded.use_feet == original.use_feet);
  REQUIRE(loaded.pm_use_usaqi == original.pm_use_usaqi);
  REQUIRE(loaded.auto_lock_seconds == original.auto_lock_seconds);
  REQUIRE(loaded.configuration_control == original.configuration_control);
  REQUIRE(loaded.co2_abc_days == original.co2_abc_days);
  REQUIRE(loaded.tvoc_learning_offset == original.tvoc_learning_offset);
  REQUIRE(loaded.nox_learning_offset == original.nox_learning_offset);
}

TEST_CASE("Go settings equality includes altitude unit", "[settings]") {
  GoSettings meters;
  GoSettings feet;
  feet.use_feet = true;

  REQUIRE_FALSE(meters.equals(feet));
  REQUIRE_FALSE(feet.equals(meters));
}

TEST_CASE("shared Go config fields and update model", "[settings][config]") {
  STATIC_REQUIRE(std::is_trivially_copyable<GoConfigUpdate>::value);
  REQUIRE(static_cast<uint32_t>(GoConfigField::PmStandard) == (1U << 0));
  REQUIRE(static_cast<uint32_t>(GoConfigField::TemperatureUnit) == (1U << 1));
  REQUIRE(static_cast<uint32_t>(GoConfigField::CloudConnection) == (1U << 2));
  REQUIRE(static_cast<uint32_t>(GoConfigField::ConfigurationControl) == (1U << 3));
  REQUIRE(static_cast<uint32_t>(GoConfigField::Pm25Correction) == (1U << 4));
  REQUIRE(static_cast<uint32_t>(GoConfigField::TemperatureCorrection) == (1U << 5));
  REQUIRE(static_cast<uint32_t>(GoConfigField::HumidityCorrection) == (1U << 6));
  REQUIRE(static_cast<uint32_t>(GoConfigField::Co2AbcDays) == (1U << 7));
  REQUIRE(static_cast<uint32_t>(GoConfigField::TvocLearningOffset) == (1U << 8));
  REQUIRE(static_cast<uint32_t>(GoConfigField::NoxLearningOffset) == (1U << 9));
  REQUIRE(static_cast<uint32_t>(GoConfigField::IdleInterval) == (1U << 19));
  REQUIRE(static_cast<uint32_t>(GoConfigField::TrackingInterval) == (1U << 20));
  REQUIRE(static_cast<uint32_t>(GoConfigField::AltitudeUnit) == (1U << 11));
  REQUIRE(static_cast<uint32_t>(GoConfigField::GpsMode) == (1U << 12));
  REQUIRE(static_cast<uint32_t>(GoConfigField::BackLedBrightness) == (1U << 14));
  REQUIRE(static_cast<uint32_t>(GoConfigField::TouchLedIntensity) == (1U << 15));
  REQUIRE(static_cast<uint32_t>(GoConfigField::BuzzerEnabled) == (1U << 16));
  REQUIRE(static_cast<uint32_t>(GoConfigField::BackLedIndicator) == (1U << 18));

  const uint32_t mask = static_cast<uint32_t>(GoConfigField::CloudConnection) |
                        static_cast<uint32_t>(GoConfigField::HumidityCorrection);
  REQUIRE(has_go_config_field(mask, GoConfigField::CloudConnection));
  REQUIRE(has_go_config_field(mask, GoConfigField::HumidityCorrection));
  REQUIRE_FALSE(has_go_config_field(mask, GoConfigField::TemperatureUnit));

  const GoConfigUpdate update{};
  REQUIRE_FALSE(update.use_feet);
  REQUIRE(update.back_led_indicator == BackLedIndicator::Aqi);
}

TEST_CASE("shared Go config validation covers interface-managed fields", "[settings][config]") {
  REQUIRE(is_tracking_interval_seconds_valid(TRACKING_INTERVAL_SECONDS_MIN));
  REQUIRE(is_tracking_interval_seconds_valid(TRACKING_INTERVAL_SECONDS_MAX));
  REQUIRE_FALSE(is_tracking_interval_seconds_valid(TRACKING_INTERVAL_SECONDS_MIN - 1));
  REQUIRE_FALSE(is_tracking_interval_seconds_valid(TRACKING_INTERVAL_SECONDS_MAX + 1));

  REQUIRE(is_gps_mode_valid(static_cast<int>(GpsMode::AlwaysOff)));
  REQUIRE(is_gps_mode_valid(static_cast<int>(GpsMode::OnWhenTracking)));
  REQUIRE_FALSE(is_gps_mode_valid(2));
  REQUIRE_FALSE(is_gps_mode_valid(-1));
  REQUIRE_FALSE(is_gps_mode_valid(3));

  REQUIRE(is_led_brightness_valid(static_cast<int>(LedBrightness::Off)));
  REQUIRE(is_led_brightness_valid(static_cast<int>(LedBrightness::Bright)));
  REQUIRE_FALSE(is_led_brightness_valid(-1));
  REQUIRE_FALSE(is_led_brightness_valid(4));

  REQUIRE(is_touch_led_intensity_valid(static_cast<int>(TouchLedIntensity::Off)));
  REQUIRE(is_touch_led_intensity_valid(static_cast<int>(TouchLedIntensity::Bright)));
  REQUIRE_FALSE(is_touch_led_intensity_valid(-1));
  REQUIRE_FALSE(is_touch_led_intensity_valid(3));
}

TEST_CASE("round-trip preserves each ConfigurationControl value", "[settings][config]") {
  FakeConfigStore store;
  GoSettings settings;

  SECTION("Cloud") {
    settings.configuration_control = ConfigurationControl::Cloud;
    REQUIRE(save_go_settings(store, settings));
    REQUIRE(load_go_settings(store).configuration_control == ConfigurationControl::Cloud);
  }

  SECTION("Local") {
    settings.configuration_control = ConfigurationControl::Local;
    REQUIRE(save_go_settings(store, settings));
    REQUIRE(load_go_settings(store).configuration_control == ConfigurationControl::Local);
  }

  SECTION("Both") {
    settings.configuration_control = ConfigurationControl::Both;
    REQUIRE(save_go_settings(store, settings));
    REQUIRE(load_go_settings(store).configuration_control == ConfigurationControl::Both);
  }
}

TEST_CASE("CO2 ABC days validate configured bounds", "[settings][config]") {
  GoSettings settings{};
  settings.co2_abc_days = CO2_ABC_DAYS_DISABLED;
  REQUIRE(is_go_settings_valid(settings));
  settings.co2_abc_days = CO2_ABC_DAYS_MIN;
  REQUIRE(is_go_settings_valid(settings));
  settings.co2_abc_days = CO2_ABC_DAYS_MAX;
  REQUIRE(is_go_settings_valid(settings));
  settings.co2_abc_days = CO2_ABC_DAYS_DISABLED - 1;
  REQUIRE_FALSE(is_go_settings_valid(settings));
  settings.co2_abc_days = 0;
  REQUIRE_FALSE(is_go_settings_valid(settings));
  settings.co2_abc_days = CO2_ABC_DAYS_MAX + 1;
  REQUIRE_FALSE(is_go_settings_valid(settings));
}

TEST_CASE("learning offsets validate configured bounds", "[settings][config]") {
  GoSettings settings{};
  settings.tvoc_learning_offset = LEARNING_OFFSET_HOURS_MIN;
  settings.nox_learning_offset = LEARNING_OFFSET_HOURS_MAX;
  REQUIRE(is_go_settings_valid(settings));

  settings.tvoc_learning_offset = LEARNING_OFFSET_HOURS_MIN - 1;
  REQUIRE_FALSE(is_go_settings_valid(settings));
  settings.tvoc_learning_offset = LEARNING_OFFSET_HOURS_DEFAULT;
  settings.nox_learning_offset = LEARNING_OFFSET_HOURS_MAX + 1;
  REQUIRE_FALSE(is_go_settings_valid(settings));
}

TEST_CASE("configuration source control gates only remote writers", "[settings][config]") {
  GoConfigUpdate update{};
  update.update_mask = static_cast<uint32_t>(GoConfigField::PmStandard);

  REQUIRE(
      is_go_config_update_allowed(ConfigurationControl::Cloud, GoConfigSource::CloudFetch, update));
  REQUIRE_FALSE(is_go_config_update_allowed(ConfigurationControl::Cloud,
                                            GoConfigSource::LocalServer, update));
  REQUIRE_FALSE(
      is_go_config_update_allowed(ConfigurationControl::Local, GoConfigSource::CloudFetch, update));
  REQUIRE(is_go_config_update_allowed(ConfigurationControl::Local, GoConfigSource::LocalServer,
                                      update));
  REQUIRE(
      is_go_config_update_allowed(ConfigurationControl::Both, GoConfigSource::CloudFetch, update));
  REQUIRE(
      is_go_config_update_allowed(ConfigurationControl::Both, GoConfigSource::LocalServer, update));

  const GoConfigSource bypass_sources[] = {
      GoConfigSource::Ble,     GoConfigSource::Ui,     GoConfigSource::Provisioning,
      GoConfigSource::Factory, GoConfigSource::System,
  };
  const ConfigurationControl controls[] = {
      ConfigurationControl::Cloud,
      ConfigurationControl::Local,
      ConfigurationControl::Both,
  };
  for (ConfigurationControl control : controls) {
    for (GoConfigSource source : bypass_sources) {
      REQUIRE(is_go_config_update_allowed(control, source, update));
    }
  }
}

TEST_CASE("cloud control permits only an exact local recovery update", "[settings][config]") {
  GoConfigUpdate update{};
  const uint32_t control_mask = static_cast<uint32_t>(GoConfigField::ConfigurationControl);

  SECTION("Local is a recovery value") {
    update.update_mask = control_mask;
    update.configuration_control = ConfigurationControl::Local;
    REQUIRE(is_go_config_update_allowed(ConfigurationControl::Cloud, GoConfigSource::LocalServer,
                                        update));
  }

  SECTION("Both is a recovery value") {
    update.update_mask = control_mask;
    update.configuration_control = ConfigurationControl::Both;
    REQUIRE(is_go_config_update_allowed(ConfigurationControl::Cloud, GoConfigSource::LocalServer,
                                        update));
  }

  SECTION("Cloud is not a recovery value") {
    update.update_mask = control_mask;
    update.configuration_control = ConfigurationControl::Cloud;
    REQUIRE_FALSE(is_go_config_update_allowed(ConfigurationControl::Cloud,
                                              GoConfigSource::LocalServer, update));
  }

  SECTION("Invalid control is not a recovery value") {
    update.update_mask = control_mask;
    update.configuration_control = static_cast<ConfigurationControl>(99);
    REQUIRE_FALSE(is_go_config_update_allowed(ConfigurationControl::Cloud,
                                              GoConfigSource::LocalServer, update));
  }

  SECTION("Recovery cannot include another field") {
    update.update_mask = control_mask | static_cast<uint32_t>(GoConfigField::AltitudeUnit);
    update.configuration_control = ConfigurationControl::Both;
    REQUIRE_FALSE(is_go_config_update_allowed(ConfigurationControl::Cloud,
                                              GoConfigSource::LocalServer, update));
  }

  SECTION("Empty update is not recovery") {
    REQUIRE_FALSE(is_go_config_update_allowed(ConfigurationControl::Cloud,
                                              GoConfigSource::LocalServer, update));
  }
}

TEST_CASE("measurement corrections round-trip and ignore the retired PM EPA flag",
          "[settings][correction]") {
  FakeConfigStore store;
  GoSettings original;
  original.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::CustomViaPm25Raw;
  SECTION("custom PM") {}
  SECTION("factory PM") {
    original.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::FactoryCalibration;
  }
  original.corrections.pm25.scaling_factor = 1.08f;
  original.corrections.pm25.intercept = -0.2f;
  original.corrections.pm25.use_epa2021 = true;
  original.corrections.temperature.algorithm = LinearCorrectionAlgorithm::Custom;
  original.corrections.temperature.scaling_factor = 1.01f;
  original.corrections.temperature.intercept = -0.4f;
  original.corrections.humidity.algorithm = LinearCorrectionAlgorithm::Custom;
  original.corrections.humidity.scaling_factor = 0.98f;
  original.corrections.humidity.intercept = 1.5f;

  REQUIRE(save_go_settings(store, original));
  bool retired_use_epa2021 = false;
  REQUIRE(store.get_bool("mc_pe", retired_use_epa2021) == ConfigStoreResult::NOT_FOUND);
  REQUIRE(store.set_bool("mc_pe", true) == ConfigStoreResult::OK);
  const GoSettings loaded = load_go_settings(store);

  REQUIRE(loaded.corrections.pm25.algorithm == original.corrections.pm25.algorithm);
  REQUIRE(loaded.corrections.pm25.scaling_factor == original.corrections.pm25.scaling_factor);
  REQUIRE(loaded.corrections.pm25.intercept == original.corrections.pm25.intercept);
  REQUIRE_FALSE(loaded.corrections.pm25.use_epa2021);
  REQUIRE(loaded.corrections.temperature.scaling_factor ==
          original.corrections.temperature.scaling_factor);
  REQUIRE(loaded.corrections.temperature.intercept == original.corrections.temperature.intercept);
  REQUIRE(loaded.corrections.humidity.scaling_factor ==
          original.corrections.humidity.scaling_factor);
  REQUIRE(loaded.corrections.humidity.intercept == original.corrections.humidity.intercept);
}

TEST_CASE("unsupported persisted PM correction loads as none", "[settings][correction]") {
  FakeConfigStore store;
  int algorithm = static_cast<int>(Pm25CorrectionAlgorithm::Epa2021);
  SECTION("EPA is unsupported by Go") {}
  SECTION("unknown algorithm") { algorithm = 99; }
  SECTION("negative algorithm") { algorithm = -1; }
  SECTION("algorithm outside enum storage range") { algorithm = 258; }
  REQUIRE(store.set_int("mc_pa", algorithm) == ConfigStoreResult::OK);
  REQUIRE(store.set_float("mc_ps", 2.0f) == ConfigStoreResult::OK);
  REQUIRE(store.set_float("mc_pi", 1.0f) == ConfigStoreResult::OK);
  REQUIRE(store.set_bool("mc_pe", true) == ConfigStoreResult::OK);
  REQUIRE(store.set_int("mc_ha", static_cast<int>(LinearCorrectionAlgorithm::Custom)) ==
          ConfigStoreResult::OK);
  REQUIRE(store.set_float("mc_hs", 1.0f) == ConfigStoreResult::OK);
  REQUIRE(store.set_float("mc_hi", 2.0f) == ConfigStoreResult::OK);

  const GoSettings loaded = load_go_settings(store);
  REQUIRE(loaded.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::None);
  REQUIRE(loaded.corrections.pm25.scaling_factor == 1.0f);
  REQUIRE(loaded.corrections.pm25.intercept == 0.0f);
  REQUIRE_FALSE(loaded.corrections.pm25.use_epa2021);
  REQUIRE(loaded.corrections.humidity.algorithm == LinearCorrectionAlgorithm::Custom);
  REQUIRE(loaded.corrections.humidity.intercept == 2.0f);
  REQUIRE(is_go_settings_valid(loaded));
}

TEST_CASE("unsupported PM correction is rejected before saving", "[settings][correction]") {
  FakeConfigStore store;
  GoSettings settings;
  settings.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::Epa2021;
  SECTION("EPA is unsupported by Go") {}
  SECTION("unknown algorithm") {
    settings.corrections.pm25.algorithm = static_cast<Pm25CorrectionAlgorithm>(99);
  }
  CHECK_FALSE(is_go_settings_valid(settings));
  CHECK_FALSE(save_go_settings(store, settings));
  CHECK_FALSE(store.committed());
  int stored_algorithm = 0;
  CHECK(store.get_int("mc_pa", stored_algorithm) == ConfigStoreResult::NOT_FOUND);
}

TEST_CASE("incomplete custom correction falls back independently", "[settings][correction]") {
  FakeConfigStore store;
  REQUIRE(store.set_int("mc_pa", static_cast<int>(Pm25CorrectionAlgorithm::Epa2021)) ==
          ConfigStoreResult::OK);
  REQUIRE(store.set_int("mc_ta", static_cast<int>(LinearCorrectionAlgorithm::Custom)) ==
          ConfigStoreResult::OK);
  REQUIRE(store.set_float("mc_ts", 1.0f) == ConfigStoreResult::OK);
  REQUIRE(store.set_int("mc_ha", static_cast<int>(LinearCorrectionAlgorithm::Custom)) ==
          ConfigStoreResult::OK);
  REQUIRE(store.set_float("mc_hs", 1.0f) == ConfigStoreResult::OK);
  REQUIRE(store.set_float("mc_hi", 0.0f) == ConfigStoreResult::OK);

  const GoSettings loaded = load_go_settings(store);
  REQUIRE(loaded.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::None);
  REQUIRE(loaded.corrections.temperature.algorithm == LinearCorrectionAlgorithm::None);
  REQUIRE(loaded.corrections.humidity.algorithm == LinearCorrectionAlgorithm::Custom);
}

TEST_CASE("incomplete or invalid factory PM calibration falls back independently",
          "[settings][correction]") {
  FakeConfigStore store;
  REQUIRE(store.set_int("mc_pa", static_cast<int>(Pm25CorrectionAlgorithm::FactoryCalibration)) ==
          ConfigStoreResult::OK);
  REQUIRE(store.set_int("mc_ha", static_cast<int>(LinearCorrectionAlgorithm::Custom)) ==
          ConfigStoreResult::OK);
  REQUIRE(store.set_float("mc_hs", 1.0f) == ConfigStoreResult::OK);
  REQUIRE(store.set_float("mc_hi", 2.0f) == ConfigStoreResult::OK);

  SECTION("missing scale") { REQUIRE(store.set_float("mc_pi", 0.0f) == ConfigStoreResult::OK); }
  SECTION("missing intercept") { REQUIRE(store.set_float("mc_ps", 1.0f) == ConfigStoreResult::OK); }
  SECTION("non-finite scale") {
    REQUIRE(store.set_float("mc_ps", std::numeric_limits<float>::infinity()) ==
            ConfigStoreResult::OK);
    REQUIRE(store.set_float("mc_pi", 0.0f) == ConfigStoreResult::OK);
  }
  SECTION("non-finite intercept") {
    REQUIRE(store.set_float("mc_ps", 1.0f) == ConfigStoreResult::OK);
    REQUIRE(store.set_float("mc_pi", std::numeric_limits<float>::quiet_NaN()) ==
            ConfigStoreResult::OK);
  }

  const GoSettings loaded = load_go_settings(store);
  CHECK(loaded.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::None);
  CHECK(loaded.corrections.pm25.scaling_factor == 1.0f);
  CHECK(loaded.corrections.pm25.intercept == 0.0f);
  CHECK(loaded.corrections.humidity.algorithm == LinearCorrectionAlgorithm::Custom);
  CHECK(loaded.corrections.humidity.intercept == 2.0f);
}

TEST_CASE("round-trip preserves disable_cloud and static_ip", "[settings][stationary]") {
  FakeConfigStore store;

  GoSettings original;
  original.disable_cloud = true;
  original.static_ip.ip = 0x0100A8C0;          // 192.168.0.1 (LE)
  original.static_ip.netmask = 0x00FFFFFF;     // 255.255.255.0
  original.static_ip.gateway = 0xFE00A8C0;     // 192.168.0.254
  original.static_ip.dns_primary = 0x08080808; // 8.8.8.8
  original.static_ip.dns_secondary = 0x04040808;

  REQUIRE(save_go_settings(store, original));

  GoSettings loaded = load_go_settings(store);
  REQUIRE(loaded.disable_cloud == true);
  REQUIRE(loaded.static_ip.ip == original.static_ip.ip);
  REQUIRE(loaded.static_ip.netmask == original.static_ip.netmask);
  REQUIRE(loaded.static_ip.gateway == original.static_ip.gateway);
  REQUIRE(loaded.static_ip.dns_primary == original.static_ip.dns_primary);
  REQUIRE(loaded.static_ip.dns_secondary == original.static_ip.dns_secondary);
}

TEST_CASE("invalid stored configuration_control falls back to Both",
          "[settings][config][validation]") {
  FakeConfigStore store;
  REQUIRE(store.set_int("cc", 99) == ConfigStoreResult::OK);

  REQUIRE(load_go_settings(store).configuration_control == ConfigurationControl::Both);
}

TEST_CASE("loaded Cloud control and disabled cloud are not normalized",
          "[settings][config][validation]") {
  FakeConfigStore store;
  REQUIRE(store.set_int("cc", static_cast<int>(ConfigurationControl::Cloud)) ==
          ConfigStoreResult::OK);
  REQUIRE(store.set_bool("dc", true) == ConfigStoreResult::OK);

  const GoSettings loaded = load_go_settings(store);
  REQUIRE(loaded.disable_cloud);
  REQUIRE(loaded.configuration_control == ConfigurationControl::Cloud);
}

TEST_CASE("static_ip == 0 round-trips as DHCP", "[settings][stationary]") {
  // Re-provisioning DHCP must clear any previously stored static IP.
  FakeConfigStore store;

  GoSettings with_ip;
  with_ip.static_ip.ip = 0x0100A8C0;
  with_ip.static_ip.netmask = 0x00FFFFFF;
  REQUIRE(save_go_settings(store, with_ip));

  GoSettings dhcp;
  REQUIRE(save_go_settings(store, dhcp));

  GoSettings loaded = load_go_settings(store);
  REQUIRE(loaded.static_ip.ip == 0);
  REQUIRE(loaded.static_ip.netmask == 0);
}

TEST_CASE("round-trip preserves each GpsMode value", "[settings]") {
  FakeConfigStore store;
  GoSettings s;

  SECTION("AlwaysOff") {
    s.gps_mode = GpsMode::AlwaysOff;
    REQUIRE(save_go_settings(store, s));
    REQUIRE(load_go_settings(store).gps_mode == GpsMode::AlwaysOff);
  }

  SECTION("OnWhenTracking") {
    s.gps_mode = GpsMode::OnWhenTracking;
    REQUIRE(save_go_settings(store, s));
    REQUIRE(load_go_settings(store).gps_mode == GpsMode::OnWhenTracking);
  }
}

TEST_CASE("save rejects invalid tracking_interval_seconds", "[settings][validation]") {
  FakeConfigStore store;
  GoSettings s;

  s.tracking_interval_seconds = 0;
  REQUIRE_FALSE(save_go_settings(store, s));

  s.tracking_interval_seconds = 3601;
  REQUIRE_FALSE(save_go_settings(store, s));
}

TEST_CASE("save rejects invalid gps_mode", "[settings][validation]") {
  FakeConfigStore store;
  GoSettings s;

  // Force an out-of-range enum value
  for (const int value : {2, 3}) {
    s.gps_mode = static_cast<GpsMode>(value);
    REQUIRE_FALSE(save_go_settings(store, s));
  }
}

TEST_CASE("all Auto Lock choices survive save and reload", "[settings][auto-lock]") {
  FakeConfigStore store;
  for (const int seconds : {0, 10, 30, 60}) {
    DYNAMIC_SECTION(seconds << " seconds") {
      GoSettings settings{};
      settings.auto_lock_seconds = seconds;
      REQUIRE(save_go_settings(store, settings));
      CHECK(load_go_settings(store).auto_lock_seconds == seconds);
    }
  }
}

TEST_CASE("save rejects invalid auto_lock_seconds", "[settings][validation]") {
  FakeConfigStore store;
  GoSettings s;

  s.auto_lock_seconds = 5;
  REQUIRE_FALSE(save_go_settings(store, s));

  s.auto_lock_seconds = 15;
  REQUIRE_FALSE(save_go_settings(store, s));

  s.auto_lock_seconds = -1;
  REQUIRE_FALSE(save_go_settings(store, s));
}

TEST_CASE("invalid configuration_control is rejected before writes",
          "[settings][config][validation]") {
  FakeConfigStore store;
  GoSettings settings;
  settings.configuration_control = static_cast<ConfigurationControl>(99);

  REQUIRE_FALSE(is_go_settings_valid(settings));
  REQUIRE_FALSE(save_go_settings(store, settings));
  REQUIRE(store.write_attempt_count() == 0);
  REQUIRE_FALSE(store.committed());
}

TEST_CASE("Cloud control with disabled cloud is rejected before writes",
          "[settings][config][validation]") {
  FakeConfigStore store;
  GoSettings settings;
  settings.configuration_control = ConfigurationControl::Cloud;
  settings.disable_cloud = true;

  REQUIRE_FALSE(is_go_settings_valid(settings));
  REQUIRE_FALSE(save_go_settings(store, settings));
  REQUIRE(store.write_attempt_count() == 0);
  REQUIRE_FALSE(store.committed());
}

// ============================================================================
// Load ignores invalid stored values and keeps defaults
// ============================================================================

TEST_CASE("load ignores invalid stored values", "[settings][validation]") {
  FakeConfigStore store;

  // Pre-populate with out-of-range values
  GoSettings valid;
  REQUIRE(save_go_settings(store, valid));

  // Overwrite specific keys with invalid values
  store.set_int("mi", 0);   // below range
  store.set_int("gpm", 99); // invalid enum
  store.set_int("opm", -1); // invalid enum
  store.set_int("als", 42); // not in allowed set

  GoSettings loaded = load_go_settings(store);

  // All should fall back to defaults
  REQUIRE(loaded.tracking_interval_seconds == 10);
  REQUIRE(loaded.gps_mode == GpsMode::OnWhenTracking);
  REQUIRE(loaded.wifi_enabled == false);
  REQUIRE(loaded.auto_lock_seconds == 10);
}

// ============================================================================
// Store write failure — save returns false, no commit
// ============================================================================

TEST_CASE("save returns false when store write fails", "[settings]") {
  FakeConfigStore store;
  store.set_fail_writes(true);

  GoSettings s;
  REQUIRE_FALSE(save_go_settings(store, s));
  REQUIRE_FALSE(store.committed());
}

TEST_CASE("save handles failure of every Go settings field write", "[settings]") {
  for (std::size_t write = 1; write <= GO_SETTINGS_WRITE_COUNT; ++write) {
    FakeConfigStore store;
    store.set_fail_write_at(write);

    REQUIRE_FALSE(save_go_settings(store, GoSettings{}));
    REQUIRE(store.write_attempt_count() == write);
    REQUIRE_FALSE(store.committed());
  }
}

TEST_CASE("save writes every Go settings NVS field", "[settings]") {
  FakeConfigStore store;

  REQUIRE(save_go_settings(store, GoSettings{}));
  REQUIRE(store.write_attempt_count() == GO_SETTINGS_WRITE_COUNT);
}

// ============================================================================
// Factory fuel-gauge learning state
// ============================================================================

TEST_CASE("is_factory_learning_stage_active: only Idle is inactive", "[settings][fg]") {
  REQUIRE_FALSE(is_factory_learning_stage_active(FgLearningStage::Idle));
  REQUIRE(is_factory_learning_stage_active(FgLearningStage::Charge));
  REQUIRE(is_factory_learning_stage_active(FgLearningStage::Rest));
  REQUIRE(is_factory_learning_stage_active(FgLearningStage::Discharge));
  REQUIRE(is_factory_learning_stage_active(FgLearningStage::CycleDone));
  REQUIRE(is_factory_learning_stage_active(FgLearningStage::Verify));
  REQUIRE(is_factory_learning_stage_active(FgLearningStage::Complete)); // sticky
  REQUIRE(is_factory_learning_stage_active(FgLearningStage::Failed));   // sticky
}

TEST_CASE("factory settings load from empty store returns defaults", "[settings][fg]") {
  FakeConfigStore store;
  FactorySettings fs;
  REQUIRE(load_factory_settings(store, fs));
  REQUIRE(fs.fg_learning_stage == FgLearningStage::Idle);
  REQUIRE(fs.fg_learning_cycle == 0);
  REQUIRE(fs.fg_learning_itpor_losses == 0);
}

TEST_CASE("factory settings round-trip", "[settings][fg]") {
  FakeConfigStore store;
  FactorySettings in;
  in.fg_learning_stage = FgLearningStage::Discharge;
  in.fg_learning_cycle = 2;
  in.fg_learning_itpor_losses = 1;
  REQUIRE(save_factory_settings(store, in));
  REQUIRE(store.committed());

  FactorySettings out;
  REQUIRE(load_factory_settings(store, out));
  REQUIRE(out.fg_learning_stage == FgLearningStage::Discharge);
  REQUIRE(out.fg_learning_cycle == 2);
  REQUIRE(out.fg_learning_itpor_losses == 1);
}

TEST_CASE("save_fg_learning_state writes just the run state", "[settings][fg]") {
  FakeConfigStore store;
  REQUIRE(save_fg_learning_state(store, FgLearningStage::CycleDone, 1, 0));

  FactorySettings out;
  REQUIRE(load_factory_settings(store, out));
  REQUIRE(out.fg_learning_stage == FgLearningStage::CycleDone);
  REQUIRE(out.fg_learning_cycle == 1);
}

TEST_CASE("save_go_settings does not touch factory keys", "[settings][fg]") {
  FakeConfigStore store;

  FactorySettings fs;
  fs.fg_learning_stage = FgLearningStage::Verify;
  fs.fg_learning_cycle = 2;
  REQUIRE(save_factory_settings(store, fs));

  // A user settings save must leave the factory state intact.
  GoSettings gs;
  REQUIRE(save_go_settings(store, gs));

  FactorySettings out;
  REQUIRE(load_factory_settings(store, out));
  REQUIRE(out.fg_learning_stage == FgLearningStage::Verify);
  REQUIRE(out.fg_learning_cycle == 2);
}

TEST_CASE("clear_factory_settings clears the run state", "[settings][fg]") {
  FakeConfigStore store;
  FactorySettings fs;
  fs.fg_learning_stage = FgLearningStage::Failed;
  fs.fg_learning_cycle = 2;
  REQUIRE(save_factory_settings(store, fs));

  REQUIRE(clear_factory_settings(store));

  FactorySettings out;
  REQUIRE(load_factory_settings(store, out));
  REQUIRE(out.fg_learning_stage == FgLearningStage::Idle);
  REQUIRE(out.fg_learning_cycle == 0);
}

TEST_CASE("factory settings load ignores out-of-range stage", "[settings][fg]") {
  FakeConfigStore store;
  store.set_int("fs_s", 99); // invalid enum
  FactorySettings out;
  REQUIRE(load_factory_settings(store, out));
  REQUIRE(out.fg_learning_stage == FgLearningStage::Idle);
}

TEST_CASE("Pending tracking start can be cleared and is excluded from user settings") {
  FakeConfigStore store;
  CHECK_FALSE(pending_tracking_start(store));
  REQUIRE(save_pending_tracking_start(store, true));
  REQUIRE(save_go_settings(store, GoSettings{}));
  REQUIRE(pending_tracking_start(store));
  CHECK(save_pending_tracking_start(store, false));
  CHECK_FALSE(pending_tracking_start(store));
}

TEST_CASE("Pending tracking recovery requires a successful clear before creating a session") {
  FakeConfigStore store;
  REQUIRE(save_pending_tracking_start(store, true));
  store.set_fail_writes(true);
  CHECK_FALSE(save_pending_tracking_start(store, false));
  CHECK(pending_tracking_start(store));
}

TEST_CASE("pinned chart persists every choice independently of measurement interval",
          "[settings][chart]") {
  FakeConfigStore store;
  CHECK(load_go_settings(store).pinned_chart == Metric::Pm25);
  for (int value = 0; value <= static_cast<int>(Metric::Altitude); ++value) {
    CAPTURE(value);
    GoSettings settings{};
    settings.tracking_interval_seconds = 60;
    settings.pinned_chart = static_cast<Metric>(value);
    REQUIRE(save_go_settings(store, settings));
    CHECK(load_go_settings(store).pinned_chart == settings.pinned_chart);
    CHECK(load_go_settings(store).equals(settings));
    auto changed = settings;
    changed.pinned_chart = value == 0 ? Metric::Pm25 : Metric::None;
    CHECK_FALSE(settings.equals(changed));
  }
}

TEST_CASE("pinned chart rejects invalid settings and recovers corrupt persisted values",
          "[settings][chart]") {
  for (int value : {-1, 9, 255}) {
    FakeConfigStore store;
    REQUIRE(store.set_int("pchart", value) == ConfigStoreResult::OK);
    CHECK(load_go_settings(store).pinned_chart == Metric::Pm25);
  }
  FakeConfigStore store;
  GoSettings settings{};
  settings.pinned_chart = static_cast<Metric>(255);
  CHECK_FALSE(is_go_settings_valid(settings));
  CHECK_FALSE(save_go_settings(store, settings));
  CHECK(store.write_attempt_count() == 0);
}

TEST_CASE("Home Assistant defaults Off regardless of legacy Wi-Fi power saving",
          "[settings][local-server]") {
  FakeConfigStore store;
  CHECK_FALSE(load_go_settings(store).local_server_enabled);
  for (bool legacy_enabled : {false, true}) {
    REQUIRE(store.set_bool("wps", legacy_enabled) == ConfigStoreResult::OK);
    CHECK_FALSE(load_go_settings(store).local_server_enabled);
  }
}

TEST_CASE("Local Server selection is persisted and participates in settings equality",
          "[settings][local-server]") {
  FakeConfigStore store;
  for (bool enabled : {false, true}) {
    GoSettings settings;
    settings.local_server_enabled = enabled;
    REQUIRE(save_go_settings(store, settings));
    const auto loaded = load_go_settings(store);
    CHECK(loaded.local_server_enabled == enabled);
    CHECK(loaded.equals(settings));
    settings.local_server_enabled = !enabled;
    CHECK_FALSE(loaded.equals(settings));
  }
}

TEST_CASE("back LED indicator persists independently of brightness", "[settings][led]") {
  for (const auto indicator : {BackLedIndicator::Aqi, BackLedIndicator::Co2}) {
    for (const auto brightness :
         {LedBrightness::Off, LedBrightness::Dim, LedBrightness::Mid, LedBrightness::Bright}) {
      FakeConfigStore store;
      GoSettings settings{};
      settings.back_led_indicator = indicator;
      settings.back_led_brightness = brightness;
      REQUIRE(save_go_settings(store, settings));
      const auto loaded = load_go_settings(store);
      CHECK(loaded.back_led_indicator == indicator);
      CHECK(loaded.back_led_brightness == brightness);
      CHECK(loaded.equals(settings));
      auto changed = settings;
      changed.back_led_indicator =
          indicator == BackLedIndicator::Aqi ? BackLedIndicator::Co2 : BackLedIndicator::Aqi;
      CHECK_FALSE(changed.equals(settings));
    }
  }
}

TEST_CASE("back LED indicator rejects invalid values and recovers corrupt storage",
          "[settings][led][validation]") {
  CHECK(is_back_led_indicator_valid(static_cast<int>(BackLedIndicator::Aqi)));
  CHECK(is_back_led_indicator_valid(static_cast<int>(BackLedIndicator::Co2)));
  for (const int invalid : {-1, 2, 255}) {
    CAPTURE(invalid);
    CHECK_FALSE(is_back_led_indicator_valid(invalid));
    FakeConfigStore store;
    GoSettings settings{};
    settings.back_led_indicator = static_cast<BackLedIndicator>(invalid);
    CHECK_FALSE(is_go_settings_valid(settings));
    CHECK_FALSE(save_go_settings(store, settings));
    CHECK(store.write_attempt_count() == 0);
    REQUIRE(store.set_int("bli", invalid) == ConfigStoreResult::OK);
    CHECK(load_go_settings(store).back_led_indicator == BackLedIndicator::Aqi);
  }
}

TEST_CASE("missing back LED indicator preserves existing brightness", "[settings][led]") {
  FakeConfigStore store;
  REQUIRE(store.set_int("blb", static_cast<int>(LedBrightness::Mid)) == ConfigStoreResult::OK);
  const auto settings = load_go_settings(store);
  CHECK(settings.back_led_indicator == BackLedIndicator::Aqi);
  CHECK(settings.back_led_brightness == LedBrightness::Mid);
}

TEST_CASE("mode migration preserves numeric intervals and ignores every legacy mode",
          "[settings][migration]") {
  for (int legacy_mode : {0, 1, 2, 99}) {
    FakeConfigStore store;
    REQUIRE(store.set_int("opm", legacy_mode) == ConfigStoreResult::OK);
    REQUIRE(store.set_int("mi", 17) == ConfigStoreResult::OK);
    REQUIRE(store.set_int("es_mi", 901) == ConfigStoreResult::OK);
    REQUIRE(store.set_int("gpm", static_cast<int>(GpsMode::AlwaysOff)) == ConfigStoreResult::OK);
    auto settings = load_go_settings(store);
    CHECK_FALSE(settings.wifi_enabled);
    CHECK_FALSE(settings.local_server_enabled);
    CHECK(settings.tracking_interval_seconds == 17);
    CHECK(settings.idle_interval_seconds == 901);
    CHECK(settings.gps_mode == GpsMode::AlwaysOff);
    settings.wifi_enabled = true;
    REQUIRE(save_go_settings(store, settings));
    CHECK(load_go_settings(store).wifi_enabled);
    int value = -1;
    REQUIRE(store.get_int("opm", value) == ConfigStoreResult::OK);
    CHECK(value == legacy_mode); // Retired key is never written.
    REQUIRE(store.get_int("mi", value) == ConfigStoreResult::OK);
    CHECK(value == 17);
    REQUIRE(store.get_int("es_mi", value) == ConfigStoreResult::OK);
    CHECK(value == 901);
  }
}

TEST_CASE("Wi-Fi disable preserves explicit Home Assistant preference", "[settings][migration]") {
  for (bool enabled : {false, true}) {
    FakeConfigStore store;
    REQUIRE(store.set_bool("lsrv", enabled) == ConfigStoreResult::OK);
    auto settings = load_go_settings(store);
    REQUIRE(settings.local_server_enabled == enabled);
    settings.wifi_enabled = true;
    REQUIRE(save_go_settings(store, settings));
    settings.wifi_enabled = false;
    REQUIRE(save_go_settings(store, settings));
    CHECK(load_go_settings(store).local_server_enabled == enabled);
  }
}

TEST_CASE("runtime policy separates cadence GPS sleep and correction selection",
          "[settings][policy]") {
  for (int interval : {300, 301, 3600}) {
    for (auto tracking : {TrackingState::Idle, TrackingState::Recording, TrackingState::Paused}) {
      for (bool wifi : {false, true}) {
        for (bool fallback : {false, true}) {
          for (auto gps : {GpsMode::AlwaysOff, GpsMode::OnWhenTracking}) {
            CAPTURE(interval, tracking, wifi, fallback, gps);
            GoSettings settings;
            settings.idle_interval_seconds = interval;
            settings.tracking_interval_seconds = 17;
            settings.wifi_enabled = wifi;
            settings.gps_mode = gps;
            settings.corrections.temperature.algorithm = LinearCorrectionAlgorithm::Custom;
            settings.corrections.humidity.algorithm = LinearCorrectionAlgorithm::Custom;
            settings.corrections.pm25.algorithm = Pm25CorrectionAlgorithm::CustomViaPm25Raw;
            const bool active = tracking != TrackingState::Idle;
            const bool sleeps = !active && (!wifi || fallback);
            const bool bypass = sleeps && interval >= 300;
            GoRuntimePolicy policy{settings, tracking, fallback};
            CHECK(policy.interval_seconds() == (active ? 17 : interval));
            CHECK(policy.sleep_allowed() == sleeps);
            CHECK(policy.bypass_temp_hum_corrections() == bypass);
            CHECK(policy.wifi_allowed() == (wifi && !active));
            CHECK(policy.gps_active() == (gps == GpsMode::OnWhenTracking && active));
            const auto corrections =
                effective_measurement_corrections(settings, tracking, fallback);
            CHECK(corrections.temperature.algorithm ==
                  (bypass ? LinearCorrectionAlgorithm::None : LinearCorrectionAlgorithm::Custom));
            CHECK(corrections.humidity.algorithm == corrections.temperature.algorithm);
            CHECK(corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw);
            CHECK(settings.corrections.temperature.algorithm == LinearCorrectionAlgorithm::Custom);
            CHECK(settings.corrections.humidity.algorithm == LinearCorrectionAlgorithm::Custom);
          }
        }
      }
    }
  }
}

TEST_CASE("Logging preference defaults off and persists independently", "[settings][logs]") {
  FakeConfigStore store;
  auto settings = load_go_settings(store);
  CHECK_FALSE(settings.log_measurements);
  GoSettings enabled = settings;
  enabled.log_measurements = true;
  CHECK_FALSE(settings.equals(enabled));
  REQUIRE(save_go_settings(store, enabled));
  CHECK(load_go_settings(store).equals(enabled));
  REQUIRE(store.erase("log_m") == ConfigStoreResult::OK);
  CHECK(load_go_settings(store).equals(settings));
}

TEST_CASE("Pending tracking duration belongs only to the one-shot start intent",
          "[settings][duration]") {
  FakeConfigStore store;
  TrackingStartSnapshot snapshot{};
  CHECK_FALSE(pending_tracking_snapshot(store, snapshot));
  snapshot.duration_minutes = 1440;
  REQUIRE(save_pending_tracking_start(store, true, snapshot));
  CHECK(pending_tracking_start(store));
  TrackingStartSnapshot restored{};
  REQUIRE(pending_tracking_snapshot(store, restored));
  CHECK(restored.duration_minutes == 1440);
  REQUIRE(save_pending_tracking_start(store, false));
  CHECK_FALSE(pending_tracking_start(store));
  CHECK_FALSE(pending_tracking_snapshot(store, restored));
  REQUIRE(save_pending_tracking_start(store, true));
  REQUIRE(pending_tracking_snapshot(store, restored));
  CHECK(restored.duration_minutes == 0);
  REQUIRE(save_pending_tracking_start(store, false));
  snapshot.duration_minutes = 1441;
  CHECK_FALSE(save_pending_tracking_start(store, true, snapshot));
  CHECK_FALSE(pending_tracking_start(store));
  REQUIRE(store.set_blob("trk_snap", &snapshot, sizeof(snapshot)) == ConfigStoreResult::OK);
  CHECK_FALSE(pending_tracking_snapshot(store, restored));
  CHECK(restored.duration_minutes == 0);
}

TEST_CASE("Tracking restart readings and duration round trip as one temporary blob",
          "[settings][gps_restart]") {
  FakeConfigStore store;
  const TrackingStartSnapshot readings{
      .co2_ppm = 654,
      .pm25_ugm3 = 12.5f,
      .temperature_c = -5.5f,
      .humidity_pct = 48.0f,
      .tvoc_index = MeasuresInvalid::TVOC,
      .nox_index = 2,
      .pressure_hpa = 1005.0f,
      .altitude_m = MeasuresInvalid::ALTITUDE,
      .duration_minutes = 30,
  };
  TrackingStartSnapshot restored{};
  CHECK_FALSE(pending_tracking_snapshot(store, restored));
  REQUIRE(save_pending_tracking_start(store, true, readings));
  CHECK(pending_tracking_start(store));
  REQUIRE(pending_tracking_snapshot(store, restored));
  CHECK(restored.co2_ppm == readings.co2_ppm);
  CHECK(restored.pm25_ugm3 == readings.pm25_ugm3);
  CHECK(restored.temperature_c == readings.temperature_c);
  CHECK(restored.humidity_pct == readings.humidity_pct);
  CHECK(restored.tvoc_index == readings.tvoc_index);
  CHECK(restored.nox_index == readings.nox_index);
  CHECK(restored.pressure_hpa == readings.pressure_hpa);
  CHECK(restored.altitude_m == readings.altitude_m);
  CHECK(restored.duration_minutes == 30);
  REQUIRE(save_pending_tracking_start(store, false));
  CHECK_FALSE(pending_tracking_start(store));
  CHECK_FALSE(pending_tracking_snapshot(store, restored));
}

TEST_CASE("Tracking restart rejects a snapshot with the wrong size", "[settings][gps_restart]") {
  FakeConfigStore store;
  const char bad_snapshot[] = "invalid";
  REQUIRE(store.set_blob("trk_snap", bad_snapshot, sizeof(bad_snapshot)) == ConfigStoreResult::OK);
  TrackingStartSnapshot restored{};
  CHECK_FALSE(pending_tracking_snapshot(store, restored));
}

TEST_CASE("Tracking restart does not set its latch when saving readings fails",
          "[settings][gps_restart]") {
  FakeConfigStore store;
  store.set_fail_write_at(1); // Snapshot fails before the latch is written.
  const TrackingStartSnapshot readings{};
  CHECK_FALSE(save_pending_tracking_start(store, true, readings));
  CHECK_FALSE(pending_tracking_start(store));
}

TEST_CASE("retired Always On GPS setting falls back to tracking without a load-time write",
          "[settings][migration][gps]") {
  FakeConfigStore store;
  constexpr int RETIRED_GPS_ALWAYS_ON = 2;
  REQUIRE(store.set_int("gpm", RETIRED_GPS_ALWAYS_ON) == ConfigStoreResult::OK);
  REQUIRE(store.set_int("mi", 17) == ConfigStoreResult::OK);
  REQUIRE(store.set_int("es_mi", 901) == ConfigStoreResult::OK);

  const auto settings = load_go_settings(store);
  CHECK(settings.gps_mode == GpsMode::OnWhenTracking);
  CHECK(settings.tracking_interval_seconds == 17);
  CHECK(settings.idle_interval_seconds == 901);
  int stored_mode = -1;
  REQUIRE(store.get_int("gpm", stored_mode) == ConfigStoreResult::OK);
  CHECK(stored_mode == RETIRED_GPS_ALWAYS_ON);

  REQUIRE(save_go_settings(store, settings));
  REQUIRE(store.get_int("gpm", stored_mode) == ConfigStoreResult::OK);
  CHECK(stored_mode == 1);
  CHECK(load_go_settings(store).gps_mode == GpsMode::OnWhenTracking);
}

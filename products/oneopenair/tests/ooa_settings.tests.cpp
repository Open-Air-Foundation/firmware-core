/**
 * AirGradient OneOpenAir — Settings tests
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>
#include <string_view>

#include "fake_config_store.h"
#include "ooa_settings.h"

namespace {

TEST_CASE("OneOpenAir compares and restores each settings field", "[oneopenair][settings]") {
  const Settings defaults;
  Settings changed;
  REQUIRE(changed.equals(defaults));

  SECTION("country") { changed.country = "DE"; }
  SECTION("temperature unit") { changed.use_fahrenheit = true; }
  SECTION("PM unit") { changed.pm_use_us_aqi = true; }
  SECTION("display brightness") { changed.display_brightness_percent = 42; }
  SECTION("compensated display values") { changed.display_compensated_values = true; }
  SECTION("LED mode") { changed.led_bar_mode = LedBarMode::Off; }
  SECTION("LED brightness") { changed.led_bar_brightness_percent = 0; }
  SECTION("CO2 ABC period") { changed.co2_abc_days = 0; }
  SECTION("TVOC learning offset") { changed.tvoc_learning_offset_hours = 1; }
  SECTION("NOx learning offset") { changed.nox_learning_offset_hours = 1000; }
  SECTION("extended PM measures") { changed.extended_pm_measures = true; }
  SECTION("offline mode") { changed.offline_mode = true; }
  SECTION("cloud connection") { changed.disable_cloud_connection = true; }
  SECTION("upload preference") { changed.post_data_to_airgradient = false; }
  SECTION("configuration control") { changed.configuration_control = ConfigurationControl::Local; }
  SECTION("HTTP domain") { changed.http_domain = "example.org"; }
  SECTION("MQTT broker") { changed.mqtt_broker_url = "mqtt://broker.local"; }

  CHECK_FALSE(changed.equals(defaults));
  CHECK_FALSE(defaults.equals(changed));
  const Settings copy = changed;
  CHECK(changed.equals(copy));
  FakeConfigStore empty_store;
  REQUIRE(load_settings(empty_store, changed) == ConfigStoreResult::NOT_FOUND);
  CHECK(changed.equals(defaults));
}

TEST_CASE("OneOpenAir restores Indoor defaults when settings are absent",
          "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings settings;
  settings.display_brightness_percent = 10;
  REQUIRE(load_settings(store, settings) == ConfigStoreResult::NOT_FOUND);
  CHECK(settings.country == "TH");
  CHECK_FALSE(settings.use_fahrenheit);
  CHECK_FALSE(settings.pm_use_us_aqi);
  CHECK(settings.display_brightness_percent == 100);
  CHECK_FALSE(settings.display_compensated_values);
  CHECK(settings.led_bar_mode == LedBarMode::Co2);
  CHECK(settings.led_bar_brightness_percent == 100);
  CHECK(settings.co2_abc_days == 8);
  CHECK(settings.tvoc_learning_offset_hours == 12);
  CHECK(settings.nox_learning_offset_hours == 12);
  CHECK_FALSE(settings.extended_pm_measures);
  CHECK_FALSE(settings.offline_mode);
  CHECK_FALSE(settings.disable_cloud_connection);
  CHECK(settings.post_data_to_airgradient);
  CHECK(settings.configuration_control == ConfigurationControl::Both);
  CHECK(settings.http_domain.empty());
  CHECK(settings.mqtt_broker_url.empty());
  CHECK(store.commit_count == 0);
}

TEST_CASE("OneOpenAir saves typed settings keys for the next boot", "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings saved;
  saved.country = "DE";
  saved.use_fahrenheit = true;
  saved.pm_use_us_aqi = true;
  saved.display_brightness_percent = 0;
  saved.display_compensated_values = true;
  saved.led_bar_mode = LedBarMode::Iaqs;
  saved.led_bar_brightness_percent = 65;
  saved.co2_abc_days = 0;
  saved.tvoc_learning_offset_hours = 1;
  saved.nox_learning_offset_hours = 1000;
  saved.extended_pm_measures = true;
  saved.offline_mode = true;
  saved.disable_cloud_connection = true;
  saved.post_data_to_airgradient = false;
  saved.configuration_control = ConfigurationControl::Local;
  saved.http_domain = "example.org";
  saved.mqtt_broker_url = "mqtt://broker.local";
  REQUIRE(save_settings(store, saved));
  REQUIRE(store.commit_count == 1);
  CHECK(store._ints.at("display_bright") == 0);
  CHECK(store._ints.at("led_mode") == 2);
  CHECK(store._ints.at("led_bright") == 65);
  CHECK(store._ints.at("cc") == 1);
  CHECK(store._bools.at("offline"));

  Settings restored;
  REQUIRE(load_settings(store, restored) == ConfigStoreResult::OK);
  CHECK(restored.country == saved.country);
  CHECK(restored.use_fahrenheit);
  CHECK(restored.pm_use_us_aqi);
  CHECK(restored.display_brightness_percent == 0);
  CHECK(restored.display_compensated_values);
  CHECK(restored.led_bar_mode == LedBarMode::Iaqs);
  CHECK(restored.led_bar_brightness_percent == 65);
  CHECK(restored.co2_abc_days == 0);
  CHECK(restored.tvoc_learning_offset_hours == 1);
  CHECK(restored.nox_learning_offset_hours == 1000);
  CHECK(restored.extended_pm_measures);
  CHECK(restored.offline_mode);
  CHECK(restored.disable_cloud_connection);
  CHECK_FALSE(restored.post_data_to_airgradient);
  CHECK(restored.configuration_control == ConfigurationControl::Local);
  CHECK(restored.http_domain == saved.http_domain);
  CHECK(restored.mqtt_broker_url == saved.mqtt_broker_url);
}

TEST_CASE("OneOpenAir defaults invalid fields independently on restore", "[oneopenair][settings]") {
  FakeConfigStore store;
  store.set_string("country", "wrong");
  store.set_bool("pmu", true);
  store.set_int("display_bright", 101);
  store.set_int("led_bright", 0);
  store.set_int("led_mode", 99);
  store.set_int("cad", -1);
  store.set_int("tlo", 0);
  store.set_int("nlo", 1001);
  store.set_bool("dc", true);
  store.set_int("cc", 0); // Cloud
  Settings s;
  REQUIRE(load_settings(store, s) == ConfigStoreResult::OK);
  CHECK(s.country == "TH");
  CHECK(s.pm_use_us_aqi);
  CHECK(s.display_brightness_percent == 100);
  CHECK(s.led_bar_brightness_percent == 0);
  CHECK(s.led_bar_mode == LedBarMode::Co2);
  CHECK(s.co2_abc_days == 8);
  CHECK(s.tvoc_learning_offset_hours == 12);
  CHECK(s.nox_learning_offset_hours == 12);
  CHECK_FALSE(s.offline_mode);
  CHECK(s.disable_cloud_connection);
  CHECK(s.configuration_control == ConfigurationControl::Cloud);
  CHECK(store.commit_count == 0);
}

TEST_CASE("Invalid OneOpenAir settings leave saved values intact", "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings s;
  s.display_brightness_percent = 77;
  REQUIRE(save_settings(store, s));
  SECTION("display brightness") { s.display_brightness_percent = -1; }
  SECTION("LED brightness") { s.led_bar_brightness_percent = 101; }
  SECTION("unsupported LED mode") { s.led_bar_mode = static_cast<LedBarMode>(-1); }
  SECTION("unsupported ownership") {
    s.configuration_control = static_cast<ConfigurationControl>(9);
  }
  SECTION("ABC period exceeds the S8 limit") { s.co2_abc_days = 201; }
  SECTION("gas offset exceeds the algorithm limit") { s.tvoc_learning_offset_hours = 1001; }
  SECTION("invalid country") { s.country = "1A"; }
  SECTION("invalid endpoint") { s.http_domain = std::string(256, 'x'); }
  CHECK_FALSE(save_settings(store, s));
  CHECK(store.commit_count == 1);
  Settings restored;
  REQUIRE(load_settings(store, restored) == ConfigStoreResult::OK);
  CHECK(restored.display_brightness_percent == 77);
}

TEST_CASE("OneOpenAir restores other keys when a settings read fails", "[oneopenair][settings]") {
  class FailedBrightnessRead : public FakeConfigStore {
    ConfigStoreResult get_int(const char *key, int &value) override {
      if (std::string_view(key) == "display_bright") {
        return ConfigStoreResult::ERROR;
      }
      return FakeConfigStore::get_int(key, value);
    }
  } store;
  store.set_string("country", "DE");
  store.set_int("led_bright", 42);
  Settings settings;
  REQUIRE(load_settings(store, settings) == ConfigStoreResult::ERROR);
  CHECK(settings.display_brightness_percent == 100);
  CHECK(settings.country == "DE");
  CHECK(settings.led_bar_brightness_percent == 42);
  CHECK(store.commit_count == 0);
}

TEST_CASE("OneOpenAir checks each settings write before committing and permits retry",
          "[oneopenair][settings]") {
  class FailedLedBrightnessWrite : public FakeConfigStore {
  public:
    bool fail_write = true;
    ConfigStoreResult set_int(const char *key, int value) override {
      if (fail_write && std::string_view(key) == "led_bright") {
        return ConfigStoreResult::ERROR;
      }
      return FakeConfigStore::set_int(key, value);
    }
  } store;
  Settings saved;
  saved.display_brightness_percent = 42;
  saved.led_bar_brightness_percent = 35;
  saved.offline_mode = true;
  REQUIRE_FALSE(save_settings(store, saved));
  CHECK(store.commit_count == 0);
  CHECK(store._bools.count("offline") == 0);

  store.fail_write = false;
  REQUIRE(save_settings(store, saved));
  CHECK(store.commit_count == 1);
  Settings restored;
  REQUIRE(load_settings(store, restored) == ConfigStoreResult::OK);
  CHECK(restored.display_brightness_percent == 42);
  CHECK(restored.led_bar_brightness_percent == 35);
  CHECK(restored.offline_mode);
}

TEST_CASE("OneOpenAir reports a failed settings commit", "[oneopenair][settings]") {
  FakeConfigStore store;
  store.commit_should_fail = true;
  CHECK_FALSE(save_settings(store, Settings{}));
  CHECK(store.commit_count == 1);
}

} // namespace

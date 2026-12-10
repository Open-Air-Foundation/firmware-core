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

TEST_CASE("OneOpenAir compares each settings field", "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings settings(store);
  SettingsData changed = settings.data();
  REQUIRE(settings.equals(changed));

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

  CHECK_FALSE(settings.equals(changed));
}

TEST_CASE("OneOpenAir restores Indoor defaults when settings are absent",
          "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings owner(store);
  store.set_int("display_bright", 10);
  REQUIRE(owner.load() == ConfigStoreResult::OK);
  REQUIRE(owner.data().display_brightness_percent == 10);
  store.erase("display_bright");
  REQUIRE(owner.load() == ConfigStoreResult::NOT_FOUND);
  const auto &settings = owner.data();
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
  Settings owner(store);
  SettingsData saved = owner.data();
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
  saved.post_data_to_airgradient = false;
  saved.configuration_control = ConfigurationControl::Local;
  saved.http_domain = "example.org";
  saved.mqtt_broker_url = "mqtt://broker.local";
  REQUIRE(owner.update(SettingsSource::Local, saved) == SettingsUpdateResult::Applied);
  REQUIRE(owner.set_offline_mode(true) == SettingsUpdateResult::Applied);
  REQUIRE(owner.set_cloud_connection_disabled(true) == SettingsUpdateResult::Applied);
  REQUIRE(store.commit_count == 3);
  CHECK(store._ints.at("display_bright") == 0);
  CHECK(store._ints.at("led_mode") == 2);
  CHECK(store._ints.at("led_bright") == 65);
  CHECK(store._ints.at("cc") == 1);
  CHECK(store._bools.at("offline"));

  Settings restarted(store);
  REQUIRE(restarted.load() == ConfigStoreResult::OK);
  const auto &restored = restarted.data();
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
  Settings owner(store);
  REQUIRE(owner.load() == ConfigStoreResult::OK);
  const auto &s = owner.data();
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
  Settings owner(store);
  SettingsData s = owner.data();
  s.display_brightness_percent = 77;
  REQUIRE(owner.update(SettingsSource::Local, s) == SettingsUpdateResult::Applied);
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
  CHECK(owner.update(SettingsSource::Local, s) == SettingsUpdateResult::Invalid);
  CHECK(store.commit_count == 1);
  Settings restarted(store);
  REQUIRE(restarted.load() == ConfigStoreResult::OK);
  const auto &restored = restarted.data();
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
  Settings owner(store);
  REQUIRE(owner.load() == ConfigStoreResult::ERROR);
  const auto &settings = owner.data();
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
  Settings owner(store);
  SettingsData saved = owner.data();
  saved.display_brightness_percent = 42;
  saved.led_bar_brightness_percent = 35;
  REQUIRE(owner.update(SettingsSource::Local, saved) == SettingsUpdateResult::StorageError);
  CHECK(store.commit_count == 0);
  CHECK(owner.equals(SettingsData{}));

  store.fail_write = false;
  REQUIRE(owner.update(SettingsSource::Local, saved) == SettingsUpdateResult::Applied);
  CHECK(store.commit_count == 1);
  Settings restarted(store);
  REQUIRE(restarted.load() == ConfigStoreResult::OK);
  const auto &restored = restarted.data();
  CHECK(restored.display_brightness_percent == 42);
  CHECK(restored.led_bar_brightness_percent == 35);
}

TEST_CASE("OneOpenAir reports a failed settings commit", "[oneopenair][settings]") {
  FakeConfigStore store;
  store.commit_should_fail = true;
  Settings settings(store);
  SettingsData update = settings.data();
  update.country = "DE";
  REQUIRE(settings.update(SettingsSource::Local, update) == SettingsUpdateResult::StorageError);
  CHECK(settings.data().country == "TH");
}

TEST_CASE("OneOpenAir enforces the source and field ownership for an entire update",
          "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings settings(store);
  const auto &active = settings.data();
  SettingsData update = settings.data();
  update.country = "DE";
  SettingsSource source = SettingsSource::Cloud;

  SECTION("local control blocks cloud updates") {
    store.set_int("cc", static_cast<int>(ConfigurationControl::Local));
    REQUIRE(settings.load() == ConfigStoreResult::OK);
    update.configuration_control = active.configuration_control;
  }
  SECTION("cloud control blocks ordinary local updates") {
    store.set_int("cc", static_cast<int>(ConfigurationControl::Cloud));
    REQUIRE(settings.load() == ConfigStoreResult::OK);
    update.configuration_control = active.configuration_control;
    source = SettingsSource::Local;
  }
  SECTION("cloud cannot change configuration control") {
    update.configuration_control = ConfigurationControl::Cloud;
  }
  SECTION("cloud cannot change the HTTP domain") { update.http_domain = "example.org"; }
  SECTION("cloud cannot change offline mode") { update.offline_mode = true; }
  SECTION("local configuration cannot change offline mode") {
    source = SettingsSource::Local;
    update.offline_mode = true;
  }
  SECTION("cloud cannot change the provisioning preference") {
    update.disable_cloud_connection = true;
  }
  SECTION("local configuration cannot change the provisioning preference") {
    source = SettingsSource::Local;
    update.disable_cloud_connection = true;
  }
  SECTION("cloud cannot set the upload preference") { update.post_data_to_airgradient = false; }
  const SettingsData before = active;
  const auto previous_ints = store._ints;
  CHECK(settings.update(source, update) == SettingsUpdateResult::Forbidden);
  CHECK(settings.equals(before));
  CHECK(store._strings.empty());
  CHECK(store._bools.empty());
  CHECK(store._ints == previous_ints);
  CHECK(store.commit_count == 0);
}

TEST_CASE("OneOpenAir can transfer and reclaim configuration control locally",
          "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings settings(store);
  const auto &active = settings.data();
  SettingsData handoff = settings.data();
  handoff.configuration_control = ConfigurationControl::Cloud;
  REQUIRE(settings.update(SettingsSource::Local, handoff) == SettingsUpdateResult::Applied);

  SettingsData shared = settings.data();
  shared.display_brightness_percent = 0;
  REQUIRE(settings.update(SettingsSource::Cloud, shared) == SettingsUpdateResult::Applied);

  SettingsData reclaim = settings.data();
  reclaim.configuration_control = ConfigurationControl::Local;
  SECTION("local takes exclusive control") {}
  SECTION("local restores shared control") {
    reclaim.configuration_control = ConfigurationControl::Both;
  }
  reclaim.http_domain = "example.org";
  reclaim.post_data_to_airgradient = false;
  REQUIRE(settings.update(SettingsSource::Local, reclaim) == SettingsUpdateResult::Applied);
  CHECK(active.configuration_control == reclaim.configuration_control);
  CHECK(active.http_domain == "example.org");
  CHECK_FALSE(active.post_data_to_airgradient);
  CHECK(active.display_brightness_percent == 0);
  Settings restarted(store);
  REQUIRE(restarted.load() == ConfigStoreResult::OK);
  CHECK(restarted.equals(active));
}

TEST_CASE("OneOpenAir persists only changed settings keys", "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings settings(store);
  const auto &active = settings.data();
  SettingsData update = settings.data();
  update.country = "DE";
  update.use_fahrenheit = true;
  update.pm_use_us_aqi = true;
  update.display_brightness_percent = 45;
  update.display_compensated_values = true;
  update.led_bar_mode = LedBarMode::Off;
  update.led_bar_brightness_percent = 0;
  update.co2_abc_days = 0;
  update.tvoc_learning_offset_hours = 1;
  update.nox_learning_offset_hours = 1000;
  update.extended_pm_measures = true;
  update.mqtt_broker_url = "mqtt://broker.local";
  SettingsSource source = SettingsSource::Local;
  SECTION("local writer") {}
  SECTION("cloud writer") { source = SettingsSource::Cloud; }
  REQUIRE(settings.update(source, update) == SettingsUpdateResult::Applied);
  CHECK(store._ints.size() == 6);
  CHECK(store._bools.size() == 4);
  CHECK(store._strings.size() == 2);
  CHECK(store.commit_count == 1);
  Settings restarted(store);
  REQUIRE(restarted.load() == ConfigStoreResult::OK);
  CHECK(restarted.equals(active));

  REQUIRE(settings.update(source, update) == SettingsUpdateResult::Unchanged);
  CHECK(store.commit_count == 1);

  SettingsData clear = settings.data();
  clear.use_fahrenheit = false;
  clear.mqtt_broker_url = "";
  REQUIRE(settings.update(source, clear) == SettingsUpdateResult::Applied);
  CHECK_FALSE(active.use_fahrenheit);
  CHECK(active.mqtt_broker_url.empty());
  CHECK(active.country == "DE");
}

TEST_CASE("An identical settings target always skips ownership checks and storage",
          "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings settings(store);
  SECTION("local control") { store.set_int("cc", static_cast<int>(ConfigurationControl::Local)); }
  SECTION("cloud control") { store.set_int("cc", static_cast<int>(ConfigurationControl::Cloud)); }
  REQUIRE(settings.load() == ConfigStoreResult::OK);
  store.commit_should_fail = true;
  const SettingsData target = settings.data();
  CHECK(settings.update(SettingsSource::Local, target) == SettingsUpdateResult::Unchanged);
  CHECK(settings.update(SettingsSource::Cloud, target) == SettingsUpdateResult::Unchanged);
  CHECK(store.commit_count == 0);
}

TEST_CASE("Cloud can change brightness while retaining local and device settings",
          "[oneopenair][settings]") {
  FakeConfigStore store;
  store.set_string("http_domain", "example.org");
  store.set_bool("post_data", false);
  store.set_bool("dc", true);
  Settings settings(store);
  REQUIRE(settings.load() == ConfigStoreResult::OK);
  SettingsData target = settings.data();
  target.display_brightness_percent = 0;
  REQUIRE(settings.update(SettingsSource::Cloud, target) == SettingsUpdateResult::Applied);
  CHECK(settings.equals(target));
  CHECK(store._ints.size() == 1);
  CHECK(store._ints.at("display_bright") == 0);
  CHECK(store.commit_count == 1);
}

TEST_CASE("OneOpenAir rejects an invalid settings update before writing",
          "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings settings(store);
  SettingsData update = settings.data();
  update.country = "DE";
  update.display_brightness_percent = 101;
  REQUIRE(settings.update(SettingsSource::Local, update) == SettingsUpdateResult::Invalid);
  CHECK(store._strings.empty());
  CHECK(store.commit_count == 0);
  CHECK(settings.equals(SettingsData{}));
}

TEST_CASE("OneOpenAir recovers from a settings write failure and accepts a retry",
          "[oneopenair][settings]") {
  class FailingStore : public FakeConfigStore {
  public:
    ConfigStoreResult set_int(const char *key, int value) override {
      if (fail_write) {
        fail_write = false;
        return ConfigStoreResult::ERROR;
      }
      return FakeConfigStore::set_int(key, value);
    }
    bool fail_write = true;
  } store;
  Settings settings(store);
  const auto &active = settings.data();
  SettingsData update = settings.data();
  update.country = "DE";
  update.display_brightness_percent = 30;
  REQUIRE(settings.update(SettingsSource::Local, update) == SettingsUpdateResult::StorageError);
  CHECK(settings.equals(SettingsData{}));
  Settings restarted(store);
  REQUIRE(restarted.load() == ConfigStoreResult::OK);
  CHECK(restarted.equals(active));
  REQUIRE(settings.update(SettingsSource::Local, update) == SettingsUpdateResult::Applied);
  REQUIRE(restarted.load() == ConfigStoreResult::OK);
  CHECK(restarted.equals(active));
  CHECK(active.country == "DE");
  CHECK(active.display_brightness_percent == 30);
}

TEST_CASE("OneOpenAir reset persists every default regardless of current settings",
          "[oneopenair][settings]") {
  FakeConfigStore store;
  Settings settings(store);
  SECTION("empty storage with defaults already active") {}
  SECTION("invalid stored values with defaults already active") {
    store.set_int("display_bright", -1);
    store.set_string("country", "invalid");
    REQUIRE(settings.load() == ConfigStoreResult::OK);
    REQUIRE(settings.equals(SettingsData{}));
  }
  SECTION("cloud-controlled configuration and device preferences") {
    store.set_int("cc", static_cast<int>(ConfigurationControl::Cloud));
    store.set_bool("offline", true);
    store.set_bool("dc", true);
    store.set_bool("post_data", false);
    store.set_string("http_domain", "example.org");
    REQUIRE(settings.load() == ConfigStoreResult::OK);
  }

  const SettingsData defaults;
  REQUIRE(settings.reset() == SettingsUpdateResult::Applied);
  CHECK(settings.equals(defaults));
  CHECK(store.commit_count == 1);
  CHECK(store._ints.size() == 7);
  CHECK(store._bools.size() == 7);
  CHECK(store._strings.size() == 3);
  CHECK(store._ints.at("display_bright") == defaults.display_brightness_percent);
  CHECK(store._strings.at("country") == defaults.country);
  Settings restarted(store);
  REQUIRE(restarted.load() == ConfigStoreResult::OK);
  CHECK(restarted.equals(defaults));
}

TEST_CASE("A failed OneOpenAir reset keeps the active settings and permits retry",
          "[oneopenair][settings]") {
  class ResetStore : public FakeConfigStore {
  public:
    bool fail_write = false;
    ConfigStoreResult set_int(const char *key, int value) override {
      if (fail_write && std::string_view(key) == "display_bright") {
        fail_write = false;
        return ConfigStoreResult::ERROR;
      }
      return FakeConfigStore::set_int(key, value);
    }
  } store;
  store.set_string("country", "DE");
  store.set_int("display_bright", 35);
  Settings settings(store);
  REQUIRE(settings.load() == ConfigStoreResult::OK);
  const SettingsData before = settings.data();

  SECTION("key write fails after an earlier key was written") { store.fail_write = true; }
  SECTION("commit fails") { store.commit_should_fail = true; }
  REQUIRE(settings.reset() == SettingsUpdateResult::StorageError);
  CHECK(settings.equals(before));
  store.commit_should_fail = false;
  REQUIRE(settings.reset() == SettingsUpdateResult::Applied);
  CHECK(settings.equals(SettingsData{}));
  Settings restarted(store);
  REQUIRE(restarted.load() == ConfigStoreResult::OK);
  CHECK(restarted.equals(SettingsData{}));
}

} // namespace

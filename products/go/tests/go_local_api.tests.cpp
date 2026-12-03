/**
 * AirGradient Go -- local API product service host tests
 */

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>

#include "go_events.h"
#include "go_local_api.h"
#include "retained_uptime.h"
#include "rtos.h"

class GoLocalApiServiceTestAccess {
public:
  static size_t request_count(const GoLocalApiService &service) { return service._count; }

  static ConfigSubmitResult admit_config(GoLocalApiService &service, const GoConfigUpdate &update,
                                         uint32_t expected_epoch) {
    return service.admit_config(update, false, expected_epoch);
  }
};

namespace {

constexpr const char *TEST_SERIAL = "aabbccddeeff";
constexpr const char *TEST_FIRMWARE = "1.2.3-gabcdef0-dirty";

class TestRtos final : public RTOS {
public:
  void delay_ms_impl(uint32_t) override {}
  uint64_t get_time_ms_impl() override { return 0; }
  uint64_t get_retained_time_ms_impl() override { return retained_time_ms; }

  bool queue_send_impl(RtosQueueHandle queue_handle, const void *item,
                       uint32_t timeout_ms) override {
    last_send_timeout_ms = timeout_ms;
    if (reject_queue_send) {
      return false;
    }
    return RTOS::queue_send_impl(queue_handle, item, timeout_ms);
  }

  bool reject_queue_send = false;
  uint64_t retained_time_ms = 0;
  uint32_t last_send_timeout_ms = UINT32_MAX;
};

struct Fixture {
  explicit Fixture(BoardCapabilities capabilities = board_capabilities(BoardVariant::V1)) {
    RTOS::set_instance(&rtos);
    retained_uptime::reset_state_for_test();
    retained_uptime::init();
    event_queue = RTOS::queue_create(EVENT_QUEUE_DEPTH, sizeof(Event));
    REQUIRE(event_queue != nullptr);

    GoLocalApiService::Config config{};
    config.serial_number = TEST_SERIAL;
    config.firmware_version = TEST_FIRMWARE;
    config.capabilities = capabilities;
    service = std::make_unique<GoLocalApiService>(event_queue, config);
  }

  ~Fixture() {
    service.reset();
    RTOS::queue_delete(event_queue);
    retained_uptime::reset_state_for_test();
    RTOS::set_instance(nullptr);
  }

  Event receive_event() {
    Event event{};
    REQUIRE(RTOS::queue_receive(event_queue, &event, 0));
    return event;
  }

  LocalApiRequest receive_request() {
    const Event event = receive_event();
    REQUIRE(event.type == EventType::LocalApiRequestReady);
    LocalApiRequest request{};
    REQUIRE(service->pop_request(event.local_api_epoch, request));
    return request;
  }

  TestRtos rtos;
  RtosQueueHandle event_queue = nullptr;
  std::unique_ptr<GoLocalApiService> service;
};

uint32_t field_mask(GoConfigField field) { return static_cast<uint32_t>(field); }

LocalServerConfig pm_standard_config(const char *value) {
  LocalServerConfig config{};
  config.pm_standard = value;
  return config;
}

CorrectionEntry custom_pm25(double intercept, double scaling_factor) {
  CorrectionEntry entry{};
  entry.algorithm = "custom_via_pm25_raw";
  SlrParams slr{};
  slr.intercept = intercept;
  slr.scaling_factor = scaling_factor;
  entry.slr = slr;
  return entry;
}

CorrectionEntry custom_linear(double intercept, double scaling_factor) {
  CorrectionEntry entry{};
  entry.algorithm = "custom";
  SlrParams slr{};
  slr.intercept = intercept;
  slr.scaling_factor = scaling_factor;
  entry.slr = slr;
  return entry;
}

LocalServerConfig correction_config(const std::optional<CorrectionEntry> &pm25,
                                    const std::optional<CorrectionEntry> &temperature,
                                    const std::optional<CorrectionEntry> &humidity) {
  LocalServerConfig config{};
  Corrections corrections{};
  corrections.pm25 = pm25;
  corrections.temperature = temperature;
  corrections.humidity = humidity;
  config.corrections = corrections;
  return config;
}

void require_status(const ConfigSubmitResult &result, ConfigSubmitStatus status,
                    ConfigFieldId field = ConfigFieldId::None) {
  REQUIRE(result.status == status);
  REQUIRE(result.field == field);
}

} // namespace

TEST_CASE("Go local API initializes safe snapshots") {
  Fixture fixture;

  const Measures measures = fixture.service->get_measures();
  CHECK_FALSE(measures.co2.is_valid());
  CHECK_FALSE(measures.pm_a.is_pm_01_valid());
  CHECK_FALSE(measures.pm_a.is_pm_25_valid());
  CHECK_FALSE(measures.pm_a.is_pm_10_valid());
  CHECK_FALSE(measures.pm_a.is_pm_03_pc_valid());
  CHECK_FALSE(measures.temp_hum_a.is_temp_valid());
  CHECK_FALSE(measures.temp_hum_a.is_hum_valid());
  CHECK_FALSE(measures.tvoc_nox.is_tvoc_index_valid());
  CHECK_FALSE(measures.tvoc_nox.is_tvoc_raw_valid());
  CHECK_FALSE(measures.tvoc_nox.is_nox_index_valid());
  CHECK_FALSE(measures.tvoc_nox.is_nox_raw_valid());

  const SystemInfo info = fixture.service->get_system_info();
  CHECK(std::string(info.serial_number) == TEST_SERIAL);
  CHECK(std::string(info.model) == "P-1PSG");
  CHECK(std::string(info.firmware) == TEST_FIRMWARE);
  CHECK_FALSE(info.wifi_rssi.has_value());
  CHECK(info.boot == 0);

  const LocalServerConfig config = fixture.service->get_config();
  REQUIRE(config.pm_standard.has_value());
  REQUIRE(config.temperature_unit.has_value());
  REQUIRE(config.altitude_unit.has_value());
  REQUIRE(config.pinned_chart.has_value());
  REQUIRE(config.cloud_connection.has_value());
  REQUIRE(config.configuration_control.has_value());
  REQUIRE(config.tracking_interval_seconds.has_value());
  REQUIRE(config.gps_mode.has_value());
  REQUIRE(config.back_led_brightness.has_value());
  CHECK(config.back_led_indicator == "aqi");
  REQUIRE(config.touch_led_intensity.has_value());
  REQUIRE(config.buzzer_enabled.has_value());
  REQUIRE(config.co2_abc_days.has_value());
  REQUIRE(config.tvoc_learning_offset.has_value());
  REQUIRE(config.nox_learning_offset.has_value());
  CHECK(*config.pm_standard == "ugm3");
  CHECK(*config.temperature_unit == "c");
  CHECK(*config.altitude_unit == "m");
  CHECK(*config.pinned_chart == "pm25");
  CHECK(*config.cloud_connection);
  CHECK(*config.configuration_control == "both");
  CHECK(*config.tracking_interval_seconds == TRACKING_INTERVAL_SECONDS_DEFAULT);
  CHECK(config.idle_interval_seconds == IDLE_INTERVAL_SECONDS_DEFAULT);
  CHECK_FALSE(config.measurement_interval_seconds.has_value());
  CHECK(*config.gps_mode == "tracking");
  CHECK(*config.back_led_brightness == static_cast<int>(LedBrightness::Off));
  CHECK(*config.touch_led_intensity == static_cast<int>(TouchLedIntensity::Off));
  CHECK_FALSE(*config.buzzer_enabled);
  CHECK(*config.co2_abc_days == CO2_ABC_DAYS_DEFAULT);
  CHECK(*config.tvoc_learning_offset == LEARNING_OFFSET_HOURS_DEFAULT);
  CHECK(*config.nox_learning_offset == LEARNING_OFFSET_HOURS_DEFAULT);
  CHECK(fixture.service->access() == ConfigAccess::Disabled);
  CHECK(fixture.service->queue_epoch() == 0);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
  CHECK(fixture.service->is_valid());
}

TEST_CASE("Go local API truncates identity while preserving termination") {
  TestRtos rtos;
  RTOS::set_instance(&rtos);
  retained_uptime::reset_state_for_test();
  retained_uptime::init();
  RtosQueueHandle queue = RTOS::queue_create(EVENT_QUEUE_DEPTH, sizeof(Event));
  REQUIRE(queue != nullptr);

  const std::string serial(64, 's');
  const std::string firmware(64, 'f');
  GoLocalApiService::Config config{};
  config.serial_number = serial.c_str();
  config.firmware_version = firmware.c_str();
  GoLocalApiService service(queue, config);

  const SystemInfo info = service.get_system_info();
  CHECK(info.serial_number[sizeof(info.serial_number) - 1] == '\0');
  CHECK(info.firmware[sizeof(info.firmware) - 1] == '\0');
  CHECK(std::strlen(info.serial_number) == sizeof(info.serial_number) - 1);
  CHECK(std::strlen(info.firmware) == sizeof(info.firmware) - 1);

  RTOS::queue_delete(queue);
  retained_uptime::reset_state_for_test();
  RTOS::set_instance(nullptr);
}

TEST_CASE("Go local API publishes corrected supported measures field by field") {
  Fixture fixture;
  MeasuresAGo corrected{};
  corrected.co2.co2 = 612;
  corrected.pm_a.pm_01 = 1.1f;
  corrected.pm_a.pm_25 = 2.5f;
  corrected.pm_a.pm_10 = 10.2f;
  corrected.pm_a.pm_03_pc = 321.0f;
  corrected.pm_a.pm_05_pc = 322.0f;
  corrected.pm_a.pm_01_pc = 323.0f;
  corrected.pm_a.pm_25_pc = 324.0f;
  corrected.pm_a.pm_5_pc = 325.0f;
  corrected.pm_a.pm_10_pc = 326.0f;
  corrected.temp_hum_a.temperature = 24.5f;
  corrected.temp_hum_a.humidity = 47.0f;
  corrected.tvoc_nox.tvoc_index = 100;
  corrected.tvoc_nox.tvoc_raw = 200;
  corrected.tvoc_nox.nox_index = 3;
  corrected.tvoc_nox.nox_raw = 4;
  corrected.power.battery_percentage = 55.0f;
  corrected.power.battery_voltage = 4.1f;
  corrected.power.charging_voltage = 5.0f;
  corrected.pressure.pressure = 1013.0f;

  fixture.service->publish_measurement_snapshot(corrected);
  const Measures measures = fixture.service->get_measures();
  CHECK(measures.co2.co2 == 612);
  CHECK(measures.pm_a.pm_01 == 1.1f);
  CHECK(measures.pm_a.pm_25 == 2.5f);
  CHECK(measures.pm_a.pm_10 == 10.2f);
  CHECK(measures.pm_a.pm_03_pc == 321.0f);
  CHECK(measures.pm_a.pm_05_pc == 322.0f);
  CHECK(measures.pm_a.pm_01_pc == 323.0f);
  CHECK(measures.pm_a.pm_25_pc == 324.0f);
  CHECK(measures.pm_a.pm_5_pc == 325.0f);
  CHECK(measures.pm_a.pm_10_pc == 326.0f);
  CHECK(measures.temp_hum_a.temperature == 24.5f);
  CHECK(measures.temp_hum_a.humidity == 47.0f);
  CHECK(measures.tvoc_nox.tvoc_index == 100);
  CHECK(measures.tvoc_nox.tvoc_raw == 200);
  CHECK(measures.tvoc_nox.nox_index == 3);
  CHECK(measures.tvoc_nox.nox_raw == 4);
  CHECK(measures.power.battery_percentage == 55.0f);
  CHECK(measures.power.battery_voltage == 4.1f);
  CHECK(measures.power.charging_voltage == 5.0f);
  CHECK_FALSE(measures.pressure.is_valid());
  CHECK_FALSE(measures.temp_hum_b.is_valid());
  CHECK_FALSE(measures.pm_b.is_valid());
  CHECK_FALSE(measures.electrode.is_valid());

  corrected.pm_a.pm_25 = std::numeric_limits<float>::infinity();
  corrected.pm_a.pm_05_pc = std::numeric_limits<float>::infinity();
  corrected.temp_hum_a.temperature = std::numeric_limits<float>::quiet_NaN();
  corrected.power.battery_voltage = std::numeric_limits<float>::infinity();
  corrected.power.charging_voltage = std::numeric_limits<float>::quiet_NaN();
  corrected.power.battery_percentage = 101.0f;
  corrected.tvoc_nox.nox_raw = MeasuresInvalid::NOX;
  fixture.service->publish_measurement_snapshot(corrected);
  const Measures replaced = fixture.service->get_measures();
  CHECK_FALSE(replaced.pm_a.is_pm_25_valid());
  CHECK_FALSE(replaced.pm_a.is_pm_05_pc_valid());
  CHECK_FALSE(replaced.temp_hum_a.is_temp_valid());
  CHECK_FALSE(replaced.power.is_battery_percentage_valid());
  CHECK_FALSE(replaced.power.is_battery_voltage_valid());
  CHECK_FALSE(replaced.power.is_charging_voltage_valid());
  CHECK_FALSE(replaced.tvoc_nox.is_nox_raw_valid());
  CHECK(replaced.pm_a.pm_01 == 1.1f);

  fixture.service->publish_measurement_snapshot(MeasuresAGo{});
  const Measures invalid = fixture.service->get_measures();
  CHECK_FALSE(invalid.co2.is_valid());
  CHECK_FALSE(invalid.pm_a.is_pm_01_valid());
  CHECK_FALSE(invalid.pm_a.is_pm_25_valid());
  CHECK_FALSE(invalid.pm_a.is_pm_10_valid());
  CHECK_FALSE(invalid.pm_a.is_pm_03_pc_valid());
  CHECK_FALSE(invalid.pm_a.is_pm_05_pc_valid());
  CHECK_FALSE(invalid.pm_a.is_pm_01_pc_valid());
  CHECK_FALSE(invalid.pm_a.is_pm_25_pc_valid());
  CHECK_FALSE(invalid.pm_a.is_pm_5_pc_valid());
  CHECK_FALSE(invalid.pm_a.is_pm_10_pc_valid());
  CHECK_FALSE(invalid.temp_hum_a.is_temp_valid());
  CHECK_FALSE(invalid.temp_hum_a.is_hum_valid());
  CHECK_FALSE(invalid.tvoc_nox.is_tvoc_index_valid());
  CHECK_FALSE(invalid.tvoc_nox.is_tvoc_raw_valid());
  CHECK_FALSE(invalid.tvoc_nox.is_nox_index_valid());
  CHECK_FALSE(invalid.tvoc_nox.is_nox_raw_valid());
  CHECK_FALSE(invalid.power.is_battery_percentage_valid());
  CHECK_FALSE(invalid.power.is_battery_voltage_valid());
  CHECK_FALSE(invalid.power.is_charging_voltage_valid());
}

TEST_CASE("Go local API uptime advances independently of measurements") {
  Fixture fixture;

  CHECK(fixture.service->get_system_info().boot == 0);
  fixture.rtos.retained_time_ms = 60'000;
  CHECK(fixture.service->get_system_info().boot == 1);

  MeasuresAGo corrected{};
  corrected.co2.co2 = 612;
  fixture.service->publish_measurement_snapshot(corrected);
  CHECK(fixture.service->get_system_info().boot == 1);

  fixture.rtos.retained_time_ms = 120'000;
  CHECK(fixture.service->get_system_info().boot == 2);
}

TEST_CASE("Go local API publishes optional RSSI independently") {
  Fixture fixture;
  fixture.service->publish_wifi_rssi(-61);
  REQUIRE(fixture.service->get_system_info().wifi_rssi.has_value());
  CHECK(*fixture.service->get_system_info().wifi_rssi == -61);

  fixture.service->publish_wifi_rssi(std::nullopt);
  CHECK_FALSE(fixture.service->get_system_info().wifi_rssi.has_value());
}

TEST_CASE("Go local API maps the supported active config subset") {
  Fixture fixture;
  GoSettings settings{};
  settings.pm_use_usaqi = true;
  settings.use_fahrenheit = true;
  settings.use_feet = true;
  settings.disable_cloud = true;
  settings.configuration_control = ConfigurationControl::Local;
  settings.tracking_interval_seconds = 30;
  settings.gps_mode = GpsMode::AlwaysOff;
  settings.back_led_brightness = LedBrightness::Mid;
  settings.touch_led_intensity = TouchLedIntensity::Bright;
  settings.buzzer_enabled = true;
  settings.co2_abc_days = 200;
  settings.tvoc_learning_offset = 24;
  settings.nox_learning_offset = 48;
  settings.corrections.pm25 = {Pm25CorrectionAlgorithm::CustomViaPm25Raw, 0.5f, -1.5f, true};
  settings.corrections.temperature = {LinearCorrectionAlgorithm::Custom, 1.2f, -2.0f};
  settings.corrections.humidity = {LinearCorrectionAlgorithm::Custom, 0.8f, 3.0f};
  fixture.service->publish_config_snapshot(settings);

  const LocalServerConfig config = fixture.service->get_config();
  CHECK(*config.pm_standard == "us-aqi");
  CHECK(*config.temperature_unit == "f");
  CHECK(*config.altitude_unit == "ft");
  CHECK_FALSE(*config.cloud_connection);
  CHECK(*config.configuration_control == "local");
  CHECK(config.tracking_interval_seconds == 30);
  CHECK(config.gps_mode == "off");
  CHECK(config.back_led_brightness == static_cast<int>(LedBrightness::Mid));
  CHECK(config.touch_led_intensity == static_cast<int>(TouchLedIntensity::Bright));
  CHECK(config.buzzer_enabled == true);
  CHECK_FALSE(config.country.has_value());
  CHECK_FALSE(config.post_data_to_cloud.has_value());
  CHECK(config.co2_abc_days == 200);
  CHECK(config.tvoc_learning_offset == 24);
  CHECK(config.nox_learning_offset == 48);
  CHECK_FALSE(config.led_mode.has_value());
  CHECK_FALSE(config.led_bar_brightness.has_value());
  CHECK_FALSE(config.display_brightness.has_value());
  CHECK_FALSE(config.mqtt_broker_url.has_value());
  CHECK_FALSE(config.http_domain.has_value());

  REQUIRE(config.corrections.has_value());
  REQUIRE(config.corrections->pm25.has_value());
  REQUIRE(config.corrections->pm25->slr.has_value());
  CHECK(config.corrections->pm25->algorithm == "custom_via_pm25_raw");
  CHECK(*config.corrections->pm25->slr->intercept == -1.5);
  CHECK(*config.corrections->pm25->slr->scaling_factor == 0.5);
  CHECK_FALSE(config.corrections->pm25->slr->use_epa2021.has_value());
  REQUIRE(config.corrections->temperature.has_value());
  REQUIRE(config.corrections->temperature->slr.has_value());
  CHECK(config.corrections->temperature->algorithm == "custom");
  CHECK(*config.corrections->temperature->slr->intercept == -2.0);
  CHECK(*config.corrections->temperature->slr->scaling_factor == Catch::Approx(1.2));
  CHECK_FALSE(config.corrections->temperature->slr->use_epa2021.has_value());
  REQUIRE(config.corrections->humidity.has_value());
  REQUIRE(config.corrections->humidity->slr.has_value());
  CHECK(config.corrections->humidity->algorithm == "custom");
}

TEST_CASE("Go local API emits canonical disabled correction shapes") {
  Fixture fixture;
  GoSettings settings{};
  settings.configuration_control = ConfigurationControl::Cloud;
  fixture.service->publish_config_snapshot(settings);

  const LocalServerConfig config = fixture.service->get_config();
  CHECK(*config.configuration_control == "cloud");
  REQUIRE(config.corrections.has_value());
  CHECK(config.corrections->pm25->algorithm == "none");
  CHECK_FALSE(config.corrections->pm25->slr.has_value());
  CHECK(config.corrections->temperature->algorithm == "none");
  CHECK_FALSE(config.corrections->temperature->slr.has_value());
  CHECK(config.corrections->humidity->algorithm == "none");
  CHECK_FALSE(config.corrections->humidity->slr.has_value());
}

TEST_CASE("Go local API reports factory PM calibration as custom PM") {
  Fixture fixture;
  GoSettings settings{};
  settings.configuration_control = ConfigurationControl::Cloud;
  settings.corrections.pm25 = {Pm25CorrectionAlgorithm::FactoryCalibration, 1.25f, -0.5f, false};
  fixture.service->publish_config_snapshot(settings);

  const LocalServerConfig config = fixture.service->get_config();
  REQUIRE(config.corrections.has_value());
  REQUIRE(config.corrections->pm25.has_value());
  const CorrectionEntry &pm25 = *config.corrections->pm25;
  CHECK(pm25.algorithm == "custom_via_pm25_raw");
  REQUIRE(pm25.slr.has_value());
  REQUIRE(pm25.slr->scaling_factor.has_value());
  REQUIRE(pm25.slr->intercept.has_value());
  CHECK(*pm25.slr->scaling_factor == 1.25f);
  CHECK(*pm25.slr->intercept == -0.5f);
  CHECK_FALSE(pm25.slr->use_epa2021.has_value());
}

TEST_CASE("Go local API accepts custom updates while factory calibration is active") {
  Fixture fixture;
  GoSettings settings{};
  settings.corrections.pm25 = {Pm25CorrectionAlgorithm::FactoryCalibration, 1.25f, -0.5f, false};
  fixture.service->publish_config_snapshot(settings);
  fixture.service->set_access(ConfigAccess::ReadWrite);

  SECTION("factory calibration PUT is rejected") {
    CorrectionEntry entry = custom_pm25(-0.2, 1.08);
    entry.algorithm = "factory_calibration";
    const LocalServerConfig partial = correction_config(entry, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsPm25);
    CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
    const LocalServerConfig active = fixture.service->get_config();
    CHECK(active.corrections->pm25->algorithm == "custom_via_pm25_raw");
    CHECK(*active.corrections->pm25->slr->scaling_factor == 1.25f);
    CHECK(*active.corrections->pm25->slr->intercept == -0.5f);
  }
  SECTION("temperature-only update does not replace factory PM calibration") {
    const LocalServerConfig partial =
        correction_config(std::nullopt, custom_linear(-0.5, 1.0), std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
    const LocalApiRequest request = fixture.receive_request();
    CHECK(request.config.update_mask == field_mask(GoConfigField::TemperatureCorrection));
  }
  SECTION("existing custom correction can replace factory calibration") {
    const LocalServerConfig partial =
        correction_config(custom_pm25(-0.2, 1.08), std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
    const LocalApiRequest request = fixture.receive_request();
    CHECK(request.config.update_mask == field_mask(GoConfigField::Pm25Correction));
    CHECK(request.config.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw);
  }
  SECTION("writing back the reported PM correction selects custom") {
    const LocalServerConfig active = fixture.service->get_config();
    const LocalServerConfig partial =
        correction_config(active.corrections->pm25, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
    const LocalApiRequest request = fixture.receive_request();
    CHECK(request.config.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw);
    CHECK(request.config.corrections.pm25.scaling_factor == 1.25f);
    CHECK(request.config.corrections.pm25.intercept == -0.5f);
  }
}

TEST_CASE("Go local API V2 rejects touch LED writes without queuing partial changes") {
  for (const auto intensity :
       {TouchLedIntensity::Off, TouchLedIntensity::Dim, TouchLedIntensity::Bright}) {
    for (const bool mixed : {false, true}) {
      CAPTURE(intensity, mixed);
      Fixture fixture(board_capabilities(BoardVariant::V2));
      fixture.service->set_access(ConfigAccess::ReadWrite);
      LocalServerConfig partial{};
      partial.touch_led_intensity = static_cast<int>(intensity);
      if (mixed) {
        partial.buzzer_enabled = true;
      }
      require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::NotSupported,
                     ConfigFieldId::TouchLedIntensity);
      CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
      Event event{};
      CHECK_FALSE(RTOS::queue_receive(fixture.event_queue, &event, 0));
      const auto config = fixture.service->get_config();
      CHECK(config.touch_led_intensity == static_cast<int>(TouchLedIntensity::Off));
      CHECK(config.buzzer_enabled == false);

      partial.touch_led_intensity.reset();
      partial.buzzer_enabled = true;
      require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
      const auto request = fixture.receive_request();
      CHECK(request.config.update_mask == field_mask(GoConfigField::BuzzerEnabled));
      CHECK(request.config.buzzer_enabled);
    }
  }
}

TEST_CASE("Go local API touch LED support is independent of battery calibration") {
  const BoardCapabilities capability_sets[] = {
      {BoardFeature::TouchLed},
      {BoardFeature::BatteryCalibration},
  };
  for (const auto capabilities : capability_sets) {
    Fixture fixture(capabilities);
    fixture.service->set_access(ConfigAccess::ReadWrite);
    LocalServerConfig partial{};
    partial.touch_led_intensity = static_cast<int>(TouchLedIntensity::Bright);
    const auto result = fixture.service->submit_config(partial);
    if (capabilities.supports(BoardFeature::TouchLed)) {
      require_status(result, ConfigSubmitStatus::Accepted);
      const auto request = fixture.receive_request();
      CHECK(request.config.touch_led_intensity == TouchLedIntensity::Bright);
    } else {
      require_status(result, ConfigSubmitStatus::NotSupported, ConfigFieldId::TouchLedIntensity);
      CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
    }
  }
}

TEST_CASE("Go local API translates one atomic supported update") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.pm_standard = "us-aqi";
  partial.temperature_unit = "f";
  partial.altitude_unit = "ft";
  partial.cloud_connection = false;
  partial.configuration_control = "local";
  partial.tracking_interval_seconds = 30;
  partial.gps_mode = "off";
  partial.back_led_brightness = 2;
  partial.touch_led_intensity = 2;
  partial.buzzer_enabled = true;
  Corrections corrections{};
  corrections.pm25 = custom_pm25(-1.0, 0.25);
  corrections.temperature = custom_linear(2.0, 1.1);
  corrections.humidity = custom_linear(-3.0, 0.9);
  partial.corrections = corrections;

  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  CHECK(fixture.rtos.last_send_timeout_ms == 0);
  const LocalApiRequest request = fixture.receive_request();
  REQUIRE(request.kind == LocalApiRequestKind::Config);
  const uint32_t expected_mask =
      field_mask(GoConfigField::PmStandard) | field_mask(GoConfigField::TemperatureUnit) |
      field_mask(GoConfigField::AltitudeUnit) | field_mask(GoConfigField::CloudConnection) |
      field_mask(GoConfigField::ConfigurationControl) | field_mask(GoConfigField::Pm25Correction) |
      field_mask(GoConfigField::TemperatureCorrection) |
      field_mask(GoConfigField::HumidityCorrection) | field_mask(GoConfigField::TrackingInterval) |
      field_mask(GoConfigField::GpsMode) | field_mask(GoConfigField::BackLedBrightness) |
      field_mask(GoConfigField::TouchLedIntensity) | field_mask(GoConfigField::BuzzerEnabled);
  CHECK(request.config.update_mask == expected_mask);
  CHECK(request.config.pm_use_usaqi);
  CHECK(request.config.use_fahrenheit);
  CHECK(request.config.use_feet);
  CHECK(request.config.disable_cloud);
  CHECK(request.config.configuration_control == ConfigurationControl::Local);
  CHECK(request.config.tracking_interval_seconds == 30);
  CHECK(request.config.gps_mode == GpsMode::AlwaysOff);
  CHECK(request.config.back_led_brightness == LedBrightness::Mid);
  CHECK(request.config.touch_led_intensity == TouchLedIntensity::Bright);
  CHECK(request.config.buzzer_enabled);
  CHECK(request.config.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::CustomViaPm25Raw);
  CHECK(request.config.corrections.pm25.intercept == -1.0f);
  CHECK(request.config.corrections.pm25.scaling_factor == 0.25f);
  CHECK_FALSE(request.config.corrections.pm25.use_epa2021);
  CHECK(request.config.corrections.temperature.algorithm == LinearCorrectionAlgorithm::Custom);
  CHECK(request.config.corrections.temperature.intercept == 2.0f);
  CHECK(request.config.corrections.temperature.scaling_factor == Catch::Approx(1.1f));
  CHECK(request.config.corrections.humidity.algorithm == LinearCorrectionAlgorithm::Custom);
  CHECK(request.config.corrections.humidity.intercept == -3.0f);
  CHECK(request.config.corrections.humidity.scaling_factor == Catch::Approx(0.9f));
}

TEST_CASE("Go local API preserves absent active correction siblings") {
  Fixture fixture;
  GoSettings settings{};
  settings.corrections.temperature = {LinearCorrectionAlgorithm::Custom, 2.0f, 3.0f};
  settings.corrections.humidity = {LinearCorrectionAlgorithm::Custom, 4.0f, 5.0f};
  fixture.service->publish_config_snapshot(settings);
  fixture.service->set_access(ConfigAccess::ReadWrite);

  const LocalServerConfig partial =
      correction_config(custom_pm25(1.0, 0.5), std::nullopt, std::nullopt);
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  const LocalApiRequest request = fixture.receive_request();
  CHECK(request.config.update_mask == field_mask(GoConfigField::Pm25Correction));
  CHECK(request.config.corrections.temperature.scaling_factor == 2.0f);
  CHECK(request.config.corrections.temperature.intercept == 3.0f);
  CHECK(request.config.corrections.humidity.scaling_factor == 4.0f);
  CHECK(request.config.corrections.humidity.intercept == 5.0f);
}

TEST_CASE("Go local API enforces access and source policy before field support") {
  Fixture fixture;
  LocalServerConfig unsupported{};
  unsupported.country = "US";

  require_status(fixture.service->submit_config(unsupported), ConfigSubmitStatus::Forbidden);
  fixture.service->set_access(ConfigAccess::ReadOnly);
  require_status(fixture.service->submit_config(unsupported), ConfigSubmitStatus::Forbidden);

  fixture.service->set_access(ConfigAccess::ReadWrite);
  GoSettings cloud_control{};
  cloud_control.configuration_control = ConfigurationControl::Cloud;
  fixture.service->publish_config_snapshot(cloud_control);
  require_status(fixture.service->submit_config(unsupported), ConfigSubmitStatus::Forbidden);

  GoSettings both_control{};
  fixture.service->publish_config_snapshot(both_control);
  require_status(fixture.service->submit_config(unsupported), ConfigSubmitStatus::NotSupported,
                 ConfigFieldId::CountryCode);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);

  GoSettings local_control{};
  local_control.configuration_control = ConfigurationControl::Local;
  fixture.service->publish_config_snapshot(local_control);
  require_status(fixture.service->submit_config(pm_standard_config("us-aqi")),
                 ConfigSubmitStatus::Accepted);
  CHECK(fixture.receive_request().config.pm_use_usaqi);
}

TEST_CASE("Go local API permits only exact control recovery from cloud control") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  GoSettings settings{};
  settings.configuration_control = ConfigurationControl::Cloud;
  fixture.service->publish_config_snapshot(settings);

  LocalServerConfig recovery{};
  recovery.configuration_control = "local";
  require_status(fixture.service->submit_config(recovery), ConfigSubmitStatus::Accepted);
  const LocalApiRequest request = fixture.receive_request();
  CHECK(request.config.update_mask == field_mask(GoConfigField::ConfigurationControl));
  CHECK(request.config.configuration_control == ConfigurationControl::Local);

  recovery.configuration_control = "both";
  require_status(fixture.service->submit_config(recovery), ConfigSubmitStatus::Accepted);
  fixture.receive_request();

  recovery.configuration_control = "cloud";
  require_status(fixture.service->submit_config(recovery), ConfigSubmitStatus::Forbidden);
  recovery.configuration_control = "invalid";
  require_status(fixture.service->submit_config(recovery), ConfigSubmitStatus::Forbidden);

  recovery.configuration_control = "local";
  recovery.pm_standard = "ugm3";
  require_status(fixture.service->submit_config(recovery), ConfigSubmitStatus::Forbidden);
  recovery.pm_standard.reset();
  recovery.altitude_unit = "ft";
  require_status(fixture.service->submit_config(recovery), ConfigSubmitStatus::Forbidden);
  recovery.altitude_unit.reset();
  recovery.pinned_chart = "none";
  require_status(fixture.service->submit_config(recovery), ConfigSubmitStatus::Forbidden);
  recovery.pinned_chart.reset();
  recovery.corrections = Corrections{};
  require_status(fixture.service->submit_config(recovery), ConfigSubmitStatus::Forbidden);
  recovery.corrections.reset();
  recovery.tracking_interval_seconds = 30;
  require_status(fixture.service->submit_config(recovery), ConfigSubmitStatus::Forbidden);

  LocalServerConfig empty{};
  require_status(fixture.service->submit_config(empty), ConfigSubmitStatus::Forbidden);
}

TEST_CASE("Go local API accepts empty updates without queue admission") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  LocalServerConfig empty{};
  require_status(fixture.service->submit_config(empty), ConfigSubmitStatus::Accepted);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);

  LocalServerConfig empty_corrections{};
  empty_corrections.corrections = Corrections{};
  require_status(fixture.service->submit_config(empty_corrections), ConfigSubmitStatus::Accepted);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
  Event event{};
  CHECK_FALSE(RTOS::queue_receive(fixture.event_queue, &event, 0));

  for (size_t i = 0; i < LOCAL_API_REQUEST_QUEUE_DEPTH; ++i) {
    const char *value = (i % 2 == 0) ? "ugm3" : "us-aqi";
    require_status(fixture.service->submit_config(pm_standard_config(value)),
                   ConfigSubmitStatus::Accepted);
  }
  require_status(fixture.service->submit_config(empty), ConfigSubmitStatus::Accepted);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) ==
        LOCAL_API_REQUEST_QUEUE_DEPTH);
}

TEST_CASE("Go local API reports deterministic unsupported fields") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.post_data_to_cloud = true;
  partial.co2_abc_days = 7;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::NotSupported,
                 ConfigFieldId::PostDataToCloud);

  partial = LocalServerConfig{};
  partial.led_mode = "co2";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::NotSupported,
                 ConfigFieldId::LedMode);
  partial = LocalServerConfig{};
  partial.led_bar_brightness = 50;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::NotSupported,
                 ConfigFieldId::LedBarBrightness);
  partial = LocalServerConfig{};
  partial.display_brightness = 50;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::NotSupported,
                 ConfigFieldId::DisplayBrightness);
  partial = LocalServerConfig{};
  partial.mqtt_broker_url = "mqtt://example";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::NotSupported,
                 ConfigFieldId::MqttBrokerUrl);
  partial = LocalServerConfig{};
  partial.http_domain = "example.com";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::NotSupported,
                 ConfigFieldId::HttpDomain);
}

TEST_CASE("Go local API rejects invalid scalar values and cross-field candidates") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.pm_standard = "US-AQI";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::PmStandard);
  partial = LocalServerConfig{};
  partial.temperature_unit = "fahrenheit";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::TemperatureUnit);
  partial = LocalServerConfig{};
  partial.altitude_unit = "feet";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::AltitudeUnit);
  partial = LocalServerConfig{};
  partial.configuration_control = "remote";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::ConfigurationControl);

  partial = LocalServerConfig{};
  partial.co2_abc_days = CO2_ABC_DAYS_DISABLED;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::Co2AbcDays);
  partial.co2_abc_days = CO2_ABC_DAYS_DISABLED - 1;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::Co2AbcDays);
  partial.co2_abc_days = CO2_ABC_DAYS_MAX + 1;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::Co2AbcDays);

  partial = LocalServerConfig{};
  partial.tvoc_learning_offset = LEARNING_OFFSET_HOURS_MIN - 1;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::TvocLearningOffset);
  partial = LocalServerConfig{};
  partial.nox_learning_offset = LEARNING_OFFSET_HOURS_MAX + 1;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::NoxLearningOffset);

  GoSettings local_disabled{};
  local_disabled.disable_cloud = true;
  local_disabled.configuration_control = ConfigurationControl::Local;
  fixture.service->publish_config_snapshot(local_disabled);
  partial = LocalServerConfig{};
  partial.configuration_control = "cloud";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::ConfigurationControl);

  GoSettings cloud_enabled{};
  cloud_enabled.configuration_control = ConfigurationControl::Cloud;
  fixture.service->publish_config_snapshot(cloud_enabled);
  partial = LocalServerConfig{};
  partial.cloud_connection = false;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Forbidden);

  GoSettings both_enabled{};
  fixture.service->publish_config_snapshot(both_enabled);
  partial.configuration_control = "cloud";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::ConfigurationControl);
}

TEST_CASE("Go local API maps altitude units into config updates") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.altitude_unit = "ft";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  LocalApiRequest request = fixture.receive_request();
  CHECK(request.config.update_mask == field_mask(GoConfigField::AltitudeUnit));
  CHECK(request.config.use_feet);

  partial.altitude_unit = "m";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  request = fixture.receive_request();
  CHECK(request.config.update_mask == field_mask(GoConfigField::AltitudeUnit));
  CHECK_FALSE(request.config.use_feet);
}

TEST_CASE("Go local API maps all pinned charts independently of interval") {
  const struct {
    const char *name;
    Metric metric;
  } choices[] = {{"none", Metric::None},         {"pm25", Metric::Pm25},
                 {"co2", Metric::Co2},           {"temperature", Metric::Temp},
                 {"humidity", Metric::Humidity}, {"tvoc", Metric::Tvoc},
                 {"nox", Metric::Nox},           {"pressure", Metric::Pressure},
                 {"altitude", Metric::Altitude}};
  for (int interval : {30, 300}) {
    for (const auto &choice : choices) {
      CAPTURE(interval, choice.name);
      Fixture fixture;
      fixture.service->set_access(ConfigAccess::ReadWrite);
      GoSettings settings{};
      settings.tracking_interval_seconds = interval;
      settings.pinned_chart = choice.metric;
      fixture.service->publish_config_snapshot(settings);
      CHECK(fixture.service->get_config().pinned_chart == choice.name);

      LocalServerConfig partial{};
      partial.pinned_chart = choice.name;
      require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
      const auto request = fixture.receive_request();
      CHECK(request.config.update_mask == field_mask(GoConfigField::PinnedChart));
      CHECK(request.config.pinned_chart == choice.metric);
    }
  }
}

TEST_CASE("Go local API rejects invalid pinned chart without queuing other fields") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  LocalServerConfig partial{};
  partial.pm_standard = "us-aqi";
  partial.pinned_chart = "PM25";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::PinnedChart);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
  CHECK(fixture.service->get_config().pinned_chart == "pm25");
  CHECK(fixture.service->get_config().pm_standard == "ugm3");
}

TEST_CASE("Go local API rejects invalid interval, GPS mode, and output settings") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.tracking_interval_seconds = TRACKING_INTERVAL_SECONDS_MIN - 1;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::TrackingInterval);
  partial.tracking_interval_seconds = TRACKING_INTERVAL_SECONDS_MAX + 1;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::TrackingInterval);

  partial = LocalServerConfig{};
  partial.gps_mode = "sometimes";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::GpsMode);

  partial = LocalServerConfig{};
  partial.back_led_brightness = static_cast<int>(LedBrightness::Bright) + 1;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::BackLedBrightness);
  partial = LocalServerConfig{};
  partial.touch_led_intensity = static_cast<int>(TouchLedIntensity::Bright) + 1;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::TouchLedIntensity);

  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
}

TEST_CASE("Go local API maps CO2 ABC days into config updates") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.co2_abc_days = 0;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  LocalApiRequest request = fixture.receive_request();
  REQUIRE(has_go_config_field(request.config.update_mask, GoConfigField::Co2AbcDays));
  REQUIRE(request.config.co2_abc_days == CO2_ABC_DAYS_DISABLED);

  partial.co2_abc_days = CO2_ABC_DAYS_MIN;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  request = fixture.receive_request();
  REQUIRE(has_go_config_field(request.config.update_mask, GoConfigField::Co2AbcDays));
  REQUIRE(request.config.co2_abc_days == CO2_ABC_DAYS_MIN);

  partial.co2_abc_days = CO2_ABC_DAYS_MAX;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  request = fixture.receive_request();
  REQUIRE(request.config.co2_abc_days == CO2_ABC_DAYS_MAX);

  GoSettings settings{};
  settings.co2_abc_days = CO2_ABC_DAYS_DISABLED;
  fixture.service->publish_config_snapshot(settings);
  const LocalServerConfig active = fixture.service->get_config();
  REQUIRE(active.co2_abc_days == 0);
}

TEST_CASE("Go local API maps TVOC and NOx learning offsets into config updates") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  LocalServerConfig partial{};
  partial.tvoc_learning_offset = LEARNING_OFFSET_HOURS_MIN;
  partial.nox_learning_offset = LEARNING_OFFSET_HOURS_MAX;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  const LocalApiRequest request = fixture.receive_request();
  REQUIRE(has_go_config_field(request.config.update_mask, GoConfigField::TvocLearningOffset));
  REQUIRE(has_go_config_field(request.config.update_mask, GoConfigField::NoxLearningOffset));
  REQUIRE(request.config.tvoc_learning_offset == LEARNING_OFFSET_HOURS_MIN);
  REQUIRE(request.config.nox_learning_offset == LEARNING_OFFSET_HOURS_MAX);

  GoSettings settings{};
  settings.tvoc_learning_offset = LEARNING_OFFSET_HOURS_MAX;
  settings.nox_learning_offset = LEARNING_OFFSET_HOURS_MIN;
  fixture.service->publish_config_snapshot(settings);
  const LocalServerConfig active = fixture.service->get_config();
  REQUIRE(active.tvoc_learning_offset == LEARNING_OFFSET_HOURS_MAX);
  REQUIRE(active.nox_learning_offset == LEARNING_OFFSET_HOURS_MIN);
}

TEST_CASE("Go local API validates strict correction shapes") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  SECTION("PM custom requires both coefficients") {
    CorrectionEntry entry{};
    entry.algorithm = "custom_via_pm25_raw";
    entry.slr = SlrParams{};
    LocalServerConfig partial = correction_config(entry, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsPm25);

    entry.slr->scaling_factor = 1.0;
    partial = correction_config(entry, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsPm25);

    entry.slr = SlrParams{};
    entry.slr->intercept = 0.0;
    partial = correction_config(entry, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsPm25);

    entry.slr->scaling_factor = 1.0;
    partial = correction_config(entry, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
    CHECK_FALSE(fixture.receive_request().config.corrections.pm25.use_epa2021);
  }

  SECTION("PM custom ignores the shared EPA flag") {
    CorrectionEntry entry = custom_pm25(0.0, 1.0);
    entry.slr->use_epa2021 = true;
    const LocalServerConfig partial = correction_config(entry, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
    CHECK_FALSE(fixture.receive_request().config.corrections.pm25.use_epa2021);
  }

  SECTION("linear custom requires each coefficient") {
    CorrectionEntry entry{};
    entry.algorithm = "custom";
    entry.slr = SlrParams{};
    entry.slr->scaling_factor = 1.0;
    LocalServerConfig partial = correction_config(std::nullopt, entry, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsTemperature);

    entry.slr = SlrParams{};
    entry.slr->intercept = 0.0;
    partial = correction_config(std::nullopt, entry, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsTemperature);

    entry.slr = SlrParams{};
    entry.slr->scaling_factor = 1.0;
    partial = correction_config(std::nullopt, std::nullopt, entry);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsHumidity);

    entry.slr = SlrParams{};
    entry.slr->intercept = 0.0;
    partial = correction_config(std::nullopt, std::nullopt, entry);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsHumidity);
  }

  SECTION("non-custom algorithms reject SLR") {
    CorrectionEntry entry{};
    entry.algorithm = "none";
    entry.slr = SlrParams{};
    LocalServerConfig partial = correction_config(entry, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsPm25);

    entry.algorithm = "none";
    partial = correction_config(std::nullopt, entry, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsTemperature);
    partial = correction_config(std::nullopt, std::nullopt, entry);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsHumidity);

    entry.algorithm = "epa_2021";
    partial = correction_config(entry, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsPm25);
  }

  SECTION("linear correction rejects PM-only flag") {
    CorrectionEntry entry = custom_linear(0.0, 1.0);
    entry.slr->use_epa2021 = false;
    const LocalServerConfig partial = correction_config(std::nullopt, entry, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsTemperature);
  }

  SECTION("unsupported algorithms are rejected per target") {
    CorrectionEntry entry{};
    entry.algorithm = "slr";
    LocalServerConfig partial = correction_config(entry, std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsPm25);
    partial = correction_config(std::nullopt, entry, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsTemperature);
    partial = correction_config(std::nullopt, std::nullopt, entry);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsHumidity);
  }

  SECTION("non-finite and float-overflow coefficients are rejected") {
    LocalServerConfig partial = correction_config(
        custom_pm25(std::numeric_limits<double>::infinity(), 1.0), std::nullopt, std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsPm25);
    partial = correction_config(
        std::nullopt,
        custom_linear(0.0, static_cast<double>(std::numeric_limits<float>::max()) * 2.0),
        std::nullopt);
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::CorrectionsTemperature);
  }
}

TEST_CASE("Go local API resets canonical correction values") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  CorrectionEntry none{};
  none.algorithm = "none";
  require_status(fixture.service->submit_config(correction_config(none, none, none)),
                 ConfigSubmitStatus::Accepted);
  LocalApiRequest request = fixture.receive_request();
  CHECK(request.config.corrections.pm25.algorithm == Pm25CorrectionAlgorithm::None);
  CHECK(request.config.corrections.pm25.scaling_factor == 1.0f);
  CHECK(request.config.corrections.pm25.intercept == 0.0f);
  CHECK_FALSE(request.config.corrections.pm25.use_epa2021);
  CHECK(request.config.corrections.temperature.algorithm == LinearCorrectionAlgorithm::None);
  CHECK(request.config.corrections.temperature.scaling_factor == 1.0f);
  CHECK(request.config.corrections.temperature.intercept == 0.0f);
}

TEST_CASE("Go local API rejects EPA and other fields in the same request") {
  Fixture fixture;
  GoSettings settings{};
  settings.corrections.pm25 = {Pm25CorrectionAlgorithm::FactoryCalibration, 1.2f, -0.4f, false};
  fixture.service->publish_config_snapshot(settings);
  fixture.service->set_access(ConfigAccess::ReadWrite);

  CorrectionEntry epa{};
  epa.algorithm = "epa_2021";
  auto config = correction_config(epa, std::nullopt, std::nullopt);
  config.tracking_interval_seconds = 17;
  require_status(fixture.service->submit_config(config), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::CorrectionsPm25);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
  const auto active = fixture.service->get_config();
  CHECK(active.tracking_interval_seconds == settings.tracking_interval_seconds);
  REQUIRE(active.corrections->pm25->slr.has_value());
  CHECK(active.corrections->pm25->algorithm == "custom_via_pm25_raw");
  CHECK(*active.corrections->pm25->slr->scaling_factor == 1.2f);
  CHECK(*active.corrections->pm25->slr->intercept == -0.4f);
}

TEST_CASE("Go local API FIFO preserves order and enforces four-entry capacity") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  const char *values[] = {"ugm3", "us-aqi", "ugm3", "us-aqi"};
  for (const char *value : values) {
    require_status(fixture.service->submit_config(pm_standard_config(value)),
                   ConfigSubmitStatus::Accepted);
  }
  require_status(fixture.service->submit_config(pm_standard_config("ugm3")),
                 ConfigSubmitStatus::Busy);
  LocalServerConfig invalid{};
  invalid.pm_standard = "invalid";
  require_status(fixture.service->submit_config(invalid), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::PmStandard);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 4);

  for (size_t i = 0; i < 4; ++i) {
    const LocalApiRequest request = fixture.receive_request();
    CHECK(request.config.pm_use_usaqi == (i % 2 == 1));
  }
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
}

TEST_CASE("Go local API FIFO wraps and preserves mixed request order") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  require_status(fixture.service->submit_config(pm_standard_config("ugm3")),
                 ConfigSubmitStatus::Accepted);
  require_status(fixture.service->submit_config(pm_standard_config("us-aqi")),
                 ConfigSubmitStatus::Accepted);
  require_status(fixture.service->submit_config(pm_standard_config("ugm3")),
                 ConfigSubmitStatus::Accepted);
  fixture.receive_request();
  fixture.receive_request();

  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
  require_status(fixture.service->submit_config(pm_standard_config("us-aqi")),
                 ConfigSubmitStatus::Accepted);

  CHECK(fixture.receive_request().kind == LocalApiRequestKind::Config);
  CHECK(fixture.receive_request().kind == LocalApiRequestKind::Action);
  CHECK(fixture.receive_request().kind == LocalApiRequestKind::Config);
}

TEST_CASE("Go local API rolls back local admission when central queue rejects") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  fixture.rtos.reject_queue_send = true;

  require_status(fixture.service->submit_config(pm_standard_config("us-aqi")),
                 ConfigSubmitStatus::Busy);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);

  fixture.rtos.reject_queue_send = false;
  require_status(fixture.service->submit_config(pm_standard_config("us-aqi")),
                 ConfigSubmitStatus::Accepted);
  CHECK(fixture.receive_request().config.pm_use_usaqi);
}

TEST_CASE("Go local API queue clear invalidates stale events") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  require_status(fixture.service->submit_config(pm_standard_config("ugm3")),
                 ConfigSubmitStatus::Accepted);
  const uint32_t old_epoch = fixture.service->queue_epoch();

  CHECK(fixture.service->clear_requests() == 1);
  CHECK(fixture.service->queue_epoch() == old_epoch + 1);
  CHECK(fixture.service->access() == ConfigAccess::ReadWrite);
  require_status(fixture.service->submit_config(pm_standard_config("us-aqi")),
                 ConfigSubmitStatus::Accepted);
  const Event stale = fixture.receive_event();
  const Event current = fixture.receive_event();
  CHECK(stale.local_api_epoch == old_epoch);
  CHECK(current.local_api_epoch == old_epoch + 1);

  LocalApiRequest request{};
  CHECK_FALSE(fixture.service->pop_request(stale.local_api_epoch, request));
  REQUIRE(fixture.service->pop_request(current.local_api_epoch, request));
  CHECK(request.config.pm_use_usaqi);
  CHECK(fixture.service->clear_requests() == 0);
  CHECK(fixture.service->queue_epoch() == old_epoch + 2);
}

TEST_CASE("Go local API rejects admission that spans a queue generation") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  const uint32_t old_epoch = fixture.service->queue_epoch();
  fixture.service->clear_requests();

  GoConfigUpdate update{};
  update.update_mask = field_mask(GoConfigField::PmStandard);
  update.pm_use_usaqi = true;
  require_status(GoLocalApiServiceTestAccess::admit_config(*fixture.service, update, old_epoch),
                 ConfigSubmitStatus::Busy);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);

  update = GoConfigUpdate{};
  require_status(GoLocalApiServiceTestAccess::admit_config(*fixture.service, update, old_epoch),
                 ConfigSubmitStatus::Accepted);
}

TEST_CASE("Go local API rechecks access and source during admission") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  GoConfigUpdate update{};
  update.update_mask = field_mask(GoConfigField::TemperatureUnit);
  update.use_fahrenheit = true;
  const uint32_t epoch = fixture.service->queue_epoch();

  fixture.service->set_access(ConfigAccess::ReadOnly);
  require_status(GoLocalApiServiceTestAccess::admit_config(*fixture.service, update, epoch),
                 ConfigSubmitStatus::Forbidden);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);

  fixture.service->set_access(ConfigAccess::ReadWrite);
  GoSettings settings{};
  settings.configuration_control = ConfigurationControl::Cloud;
  fixture.service->publish_config_snapshot(settings);
  require_status(GoLocalApiServiceTestAccess::admit_config(*fixture.service, update, epoch),
                 ConfigSubmitStatus::Forbidden);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);

  Event event{};
  CHECK_FALSE(RTOS::queue_receive(fixture.event_queue, &event, 0));
}

TEST_CASE("Go local API fails admission safely without a central queue") {
  GoLocalApiService::Config config{};
  config.serial_number = TEST_SERIAL;
  config.firmware_version = TEST_FIRMWARE;
  GoLocalApiService service(nullptr, config);
  CHECK_FALSE(service.is_valid());

  service.set_access(ConfigAccess::ReadWrite);
  require_status(service.submit_config(LocalServerConfig{}), ConfigSubmitStatus::Accepted);
  require_status(service.submit_config(pm_standard_config("us-aqi")), ConfigSubmitStatus::Busy);
  CHECK(service.trigger(ActionId::CalibrateCo2).status == ActionStatus::Busy);
  CHECK(GoLocalApiServiceTestAccess::request_count(service) == 0);
}

TEST_CASE("Go local API access changes do not implicitly clear admitted work") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  require_status(fixture.service->submit_config(pm_standard_config("us-aqi")),
                 ConfigSubmitStatus::Accepted);
  fixture.service->set_access(ConfigAccess::ReadOnly);

  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 1);
  CHECK(fixture.receive_request().config.pm_use_usaqi);
}

TEST_CASE("Go local API action access precedes admission") {
  Fixture fixture;
  CHECK(fixture.service->trigger(ActionId::TestLeds).status == ActionStatus::Rejected);
  CHECK(fixture.service->trigger(ActionId::TestGps).status == ActionStatus::Rejected);
  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Rejected);

  fixture.service->set_access(ConfigAccess::ReadOnly);
  CHECK(fixture.service->trigger(ActionId::TestLeds).status == ActionStatus::Rejected);
  CHECK(fixture.service->trigger(ActionId::TestGps).status == ActionStatus::Rejected);
  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Rejected);

  fixture.service->set_access(ConfigAccess::ReadWrite);
  CHECK(fixture.service->trigger(ActionId::TestLeds).status == ActionStatus::Dispatched);
  CHECK(fixture.service->trigger(ActionId::TestGps).status == ActionStatus::Dispatched);
  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
}

TEST_CASE("Go local API queues supported actions independently") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);

  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
  CHECK(fixture.service->trigger(ActionId::TestLeds).status == ActionStatus::Dispatched);
  CHECK(fixture.service->trigger(ActionId::TestGps).status == ActionStatus::Dispatched);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 3);

  const LocalApiRequest calibration = fixture.receive_request();
  CHECK(calibration.kind == LocalApiRequestKind::Action);
  CHECK(calibration.action == ActionId::CalibrateCo2);

  const LocalApiRequest led_test = fixture.receive_request();
  CHECK(led_test.kind == LocalApiRequestKind::Action);
  CHECK(led_test.action == ActionId::TestLeds);

  const LocalApiRequest gps_test = fixture.receive_request();
  CHECK(gps_test.kind == LocalApiRequestKind::Action);
  CHECK(gps_test.action == ActionId::TestGps);
}

TEST_CASE("Go local API rolls back action after admission failure") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  fixture.rtos.reject_queue_send = true;

  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Busy);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);

  fixture.rtos.reject_queue_send = false;
  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 1);
}

TEST_CASE("Go local API clears queued calibration actions") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
  CHECK(fixture.service->clear_requests() == 1);
  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
}

TEST_CASE("Go local API action reports busy only while the request queue is full") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  for (size_t i = 0; i < LOCAL_API_REQUEST_QUEUE_DEPTH; ++i) {
    require_status(fixture.service->submit_config(pm_standard_config("ugm3")),
                   ConfigSubmitStatus::Accepted);
  }

  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Busy);
  fixture.receive_request();
  CHECK(fixture.service->trigger(ActionId::CalibrateCo2).status == ActionStatus::Dispatched);
}

TEST_CASE("Go local API maps and reports both back LED indicators") {
  const struct {
    const char *wire;
    BackLedIndicator indicator;
  } choices[] = {{"aqi", BackLedIndicator::Aqi}, {"co2", BackLedIndicator::Co2}};
  for (const auto &choice : choices) {
    Fixture fixture;
    fixture.service->set_access(ConfigAccess::ReadWrite);
    GoSettings settings{};
    settings.back_led_indicator = choice.indicator;
    settings.back_led_brightness = LedBrightness::Mid;
    fixture.service->publish_config_snapshot(settings);
    CHECK(fixture.service->get_config().back_led_indicator == choice.wire);
    CHECK(fixture.service->get_config().back_led_brightness == 2);
    LocalServerConfig partial{};
    partial.back_led_indicator = choice.wire;
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
    auto request = fixture.receive_request();
    CHECK(request.config.update_mask == field_mask(GoConfigField::BackLedIndicator));
    CHECK(request.config.back_led_indicator == choice.indicator);

    partial.back_led_brightness = 3;
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
    request = fixture.receive_request();
    CHECK(request.config.update_mask == (field_mask(GoConfigField::BackLedIndicator) |
                                         field_mask(GoConfigField::BackLedBrightness)));
    CHECK(request.config.back_led_indicator == choice.indicator);
    CHECK(request.config.back_led_brightness == LedBrightness::Bright);
  }
}

TEST_CASE("Go local API rejects invalid indicator without queuing brightness changes") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  for (const char *invalid : {"AQI", "CO2", "pm25-aqi", "off", ""}) {
    LocalServerConfig partial{};
    partial.back_led_indicator = invalid;
    partial.back_led_brightness = 3;
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                   ConfigFieldId::BackLedIndicator);
    CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
    CHECK(fixture.service->get_config().back_led_indicator == "aqi");
    CHECK(fixture.service->get_config().back_led_brightness == 0);
  }
}

TEST_CASE("Go local API indicator honors control policy and cannot ride a recovery request") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  GoSettings settings{};
  settings.configuration_control = ConfigurationControl::Cloud;
  fixture.service->publish_config_snapshot(settings);
  LocalServerConfig partial{};
  partial.back_led_indicator = "co2";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Forbidden);
  partial.configuration_control = "both";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Forbidden);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
  partial.back_led_indicator.reset();
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  const auto recovery = fixture.receive_request();
  CHECK(recovery.config.update_mask == field_mask(GoConfigField::ConfigurationControl));
  CHECK(recovery.config.configuration_control == ConfigurationControl::Both);

  for (const auto control : {ConfigurationControl::Local, ConfigurationControl::Both}) {
    settings.configuration_control = control;
    fixture.service->publish_config_snapshot(settings);
    partial = LocalServerConfig{};
    partial.back_led_indicator = "co2";
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
    CHECK(fixture.receive_request().config.back_led_indicator == BackLedIndicator::Co2);
  }
}

TEST_CASE("Go local API intervals validate independently and publish only after activation") {
  for (bool idle : {false, true}) {
    for (int seconds :
         {-1, 0, 1, 17, 299, 300, 301, 420, 3600, 3601, std::numeric_limits<int>::max()}) {
      CAPTURE(idle, seconds);
      Fixture fixture;
      GoSettings settings{};
      settings.idle_interval_seconds = 900;
      settings.tracking_interval_seconds = 30;
      fixture.service->publish_config_snapshot(settings);
      fixture.service->set_access(ConfigAccess::ReadWrite);
      LocalServerConfig partial{};
      if (idle) {
        partial.idle_interval_seconds = seconds;
      } else {
        partial.tracking_interval_seconds = seconds;
      }
      const auto result = fixture.service->submit_config(partial);
      if (seconds < (idle ? 300 : 1) || seconds > 3600) {
        require_status(result, ConfigSubmitStatus::InvalidValue,
                       idle ? ConfigFieldId::IdleInterval : ConfigFieldId::TrackingInterval);
        CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
      } else {
        require_status(result, ConfigSubmitStatus::Accepted);
        const auto request = fixture.receive_request();
        CHECK(request.config.update_mask ==
              field_mask(idle ? GoConfigField::IdleInterval : GoConfigField::TrackingInterval));
        if (idle) {
          CHECK(request.config.idle_interval_seconds == seconds);
        } else {
          CHECK(request.config.tracking_interval_seconds == seconds);
        }
      }
      const auto snapshot = fixture.service->get_config();
      CHECK(snapshot.idle_interval_seconds == 900);
      CHECK(snapshot.tracking_interval_seconds == 30);
      CHECK_FALSE(snapshot.measurement_interval_seconds.has_value());
    }
  }
}

TEST_CASE("Go local API rejects legacy measurementInterval without partial admission") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  LocalServerConfig partial{};
  partial.measurement_interval_seconds = 17;
  partial.idle_interval_seconds = 900;
  partial.tracking_interval_seconds = 30;
  partial.temperature_unit = "f";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::NotSupported,
                 ConfigFieldId::MeasurementInterval);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
  Event event{};
  CHECK_FALSE(RTOS::queue_receive(fixture.event_queue, &event, 0));
  const auto snapshot = fixture.service->get_config();
  CHECK(snapshot.idle_interval_seconds == IDLE_INTERVAL_SECONDS_DEFAULT);
  CHECK(snapshot.tracking_interval_seconds == TRACKING_INTERVAL_SECONDS_DEFAULT);
  CHECK(snapshot.temperature_unit == "c");
}

TEST_CASE("Go local API interval fields cannot bypass Cloud authority through control recovery") {
  for (bool idle : {false, true}) {
    Fixture fixture;
    GoSettings settings{};
    settings.configuration_control = ConfigurationControl::Cloud;
    fixture.service->publish_config_snapshot(settings);
    fixture.service->set_access(ConfigAccess::ReadWrite);
    LocalServerConfig partial{};
    partial.configuration_control = "both";
    if (idle) {
      partial.idle_interval_seconds = 900;
    } else {
      partial.tracking_interval_seconds = 17;
    }
    require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Forbidden);
    CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
  }
}

TEST_CASE("Go logging HTTP setting is admitted independently and publishes after activation") {
  Fixture fixture;
  GoSettings settings;
  settings.idle_interval_seconds = 420;
  settings.tracking_interval_seconds = 30;
  fixture.service->publish_config_snapshot(settings);
  fixture.service->set_access(ConfigAccess::ReadWrite);
  CHECK(fixture.service->get_config().log_measurements == false);
  LocalServerConfig partial;
  partial.log_measurements = true;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  auto request = fixture.receive_request();
  CHECK(request.config.update_mask == field_mask(GoConfigField::LogMeasurements));
  CHECK(request.config.log_measurements);
  CHECK(fixture.service->get_config().log_measurements == false);
  settings.log_measurements = true;
  fixture.service->publish_config_snapshot(settings);
  CHECK(fixture.service->get_config().log_measurements == true);
  CHECK(fixture.service->get_config().idle_interval_seconds == 420);
  CHECK(fixture.service->get_config().tracking_interval_seconds == 30);
  partial.log_measurements = false;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  CHECK_FALSE(fixture.receive_request().config.log_measurements);
}

TEST_CASE("HTTP logging follows authority including the control-only recovery exception") {
  Fixture fixture;
  GoSettings settings;
  settings.configuration_control = ConfigurationControl::Cloud;
  fixture.service->publish_config_snapshot(settings);
  fixture.service->set_access(ConfigAccess::ReadWrite);
  LocalServerConfig partial;
  partial.log_measurements = true;
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Forbidden);
  partial.configuration_control = "both";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Forbidden);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
  partial.log_measurements.reset();
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::Accepted);
  CHECK(fixture.receive_request().config.update_mask ==
        field_mask(GoConfigField::ConfigurationControl));
}

TEST_CASE("Go local API rejects retired Always On GPS before queueing any fields") {
  Fixture fixture;
  fixture.service->set_access(ConfigAccess::ReadWrite);
  LocalServerConfig partial{};
  partial.gps_mode = "always";
  partial.temperature_unit = "f";
  require_status(fixture.service->submit_config(partial), ConfigSubmitStatus::InvalidValue,
                 ConfigFieldId::GpsMode);
  CHECK(GoLocalApiServiceTestAccess::request_count(*fixture.service) == 0);
  Event event{};
  CHECK_FALSE(RTOS::queue_receive(fixture.event_queue, &event, 0));
}

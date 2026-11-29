/**
 * AirGradient Go — SensorProducer tests
 *
 * Tests the notification handlers and the run() loop of SensorProducer
 * using mock sensors (via real SensorManager) and mockable RTOS primitives
 * (task_notify_wait_impl, queue_send_impl, get_time_ms_impl, delay_ms_impl).
 */

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <trompeloeil.hpp>
#include <trompeloeil/mock.hpp>
#include <vector>

#include "go_sensor_producer.h"
#include "hal/co2_sensor.h"
#include "hal/pm_sensor.h"
#include "hal/pressure_sensor.h"
#include "hal/temp_hum_sensor.h"
#include "hal/tvoc_nox_sensor.h"
#include "measures_types.h"
#include "rtos.h"
#include "services/sensor_manager.h"

namespace {

uint8_t event_queue_sentinel = 0;

} // namespace

// ===========================================================================
// Mock sensors (same pattern as sensor_manager.tests.cpp)
// ===========================================================================

class MockTempHumSensor : public trompeloeil::mock_interface<TempHumSensor> {
public:
  IMPLEMENT_MOCK0(init);
  IMPLEMENT_MOCK1(read);
};

class MockCO2Sensor : public trompeloeil::mock_interface<CO2Sensor> {
public:
  IMPLEMENT_MOCK0(init);
  IMPLEMENT_MOCK1(read);
  IMPLEMENT_CONST_MOCK0(supports_temp_hum);
  IMPLEMENT_MOCK0(temp_hum_data);
  IMPLEMENT_CONST_MOCK0(supports_calibration);
  IMPLEMENT_MOCK1(do_baseline_calibration);
  IMPLEMENT_MOCK0(is_baseline_calibration_done);
  IMPLEMENT_CONST_MOCK0(supports_abc_period_configuration);
  IMPLEMENT_MOCK1(set_abc_period_days);
};

class MockPMSensor : public trompeloeil::mock_interface<PMSensor> {
public:
  IMPLEMENT_MOCK1(init);
  IMPLEMENT_MOCK1(read);
  IMPLEMENT_CONST_MOCK0(supports_temp_hum);
  IMPLEMENT_MOCK0(temp_hum_data);
  IMPLEMENT_MOCK0(sleep);
  IMPLEMENT_MOCK0(wake);
};

class MockTVOCNOxSensor : public trompeloeil::mock_interface<TVOCNOxSensor> {
public:
  IMPLEMENT_MOCK0(init);
  IMPLEMENT_MOCK1(read);
  IMPLEMENT_MOCK0(run_conditioning);
  IMPLEMENT_MOCK0(stop_measurement);
  IMPLEMENT_MOCK2(set_compensation);
};

class MockPressureSensor : public trompeloeil::mock_interface<PressureSensor> {
public:
  IMPLEMENT_MOCK0(init);
  IMPLEMENT_MOCK1(read);
  IMPLEMENT_CONST_MOCK0(supports_temp_hum);
  IMPLEMENT_MOCK0(temp_hum_data);
};

// ===========================================================================
// Mock RTOS with task_notify_wait + queue_send support
// ===========================================================================

class MockRTOS : public trompeloeil::mock_interface<RTOS> {
public:
  IMPLEMENT_MOCK1(delay_ms_impl);
  IMPLEMENT_MOCK0(get_time_ms_impl);
  IMPLEMENT_MOCK2(task_notify_wait_impl);
  IMPLEMENT_MOCK3(queue_send_impl);
};

// ===========================================================================
// Test access friend — exposes private members for direct testing
// ===========================================================================

class SensorProducerTestAccess {
public:
  explicit SensorProducerTestAccess(SensorProducer &p) : _p(p) {}

  void set_sampler_enabled(bool v) { _p._sampler_enabled = v; }
  bool sampler_enabled() const { return _p._sampler_enabled; }

  void set_last_tvoc_nox(const TVOCNOxData &d) { _p._last_tvoc_nox = d; }
  TVOCNOxData last_tvoc_nox() const { return _p._last_tvoc_nox; }

  void set_last_temp_hum(const TempHumData &d, bool valid) {
    _p._last_temp_hum = d;
    _p._last_temp_hum_valid = valid;
  }
  TempHumData last_temp_hum() const { return _p._last_temp_hum; }
  bool last_temp_hum_valid() const { return _p._last_temp_hum_valid; }

  void set_running(bool v) { _p._running = v; }
  void set_task_handle(RtosTaskHandle handle) { _p._task_handle = handle; }
  bool has_task() const { return _p._task_handle != nullptr; }

  void handle_calibration() { _p.handle_calibration(); }
  void handle_prepare() { _p.handle_prepare(); }
  void handle_pm_sleep() { _p.handle_pm_sleep(); }
  void handle_self_test() { _p.handle_self_test(); }
  void set_co2_abc_days(int days) { _p._config.co2_abc_days = days; }
  void handle_co2_abc_period() { _p.handle_co2_abc_period(); }
  void set_tvoc_nox_learning_offsets(int tvoc_learning_offset, int nox_learning_offset) {
    _p._config.tvoc_learning_offset = tvoc_learning_offset;
    _p._config.nox_learning_offset = nox_learning_offset;
  }
  void handle_tvoc_nox_learning_offsets() { _p.handle_tvoc_nox_learning_offsets(); }
  void handle_measurement(uint32_t v) { _p.handle_measurement(v); }
  void handle_sampler_tick() { _p.handle_sampler_tick(); }
  void run() { _p.run(); }

  static uint32_t notify_prepare() { return SensorProducer::NOTIFY_PREPARE; }
  static uint32_t notify_pm_sleep() { return SensorProducer::NOTIFY_PM_SLEEP; }

  static uint32_t encode_notify(uint8_t iterations, SensorGroup groups,
                                MeasurementOrigin origin = MeasurementOrigin::Scheduled) {
    return (static_cast<uint32_t>(groups) << 8) | iterations |
           (origin == MeasurementOrigin::Refresh ? SensorProducer::NOTIFY_REFRESH : 0);
  }

private:
  SensorProducer &_p;
};

// ===========================================================================
// Helpers
// ===========================================================================

#define EXPECT_READ(mock, data, status)                                                            \
  REQUIRE_CALL((mock), read(trompeloeil::_)).LR_SIDE_EFFECT(_1 = (data)).RETURN(status)

// ===========================================================================
// Handler tests
// ===========================================================================

TEST_CASE("SensorProducer handlers", "[SensorProducer]") {
  MockTempHumSensor mock_temp_hum;
  MockCO2Sensor mock_co2;
  MockPMSensor mock_pm;
  MockTVOCNOxSensor mock_tvoc_nox;
  MockPressureSensor mock_pressure;

  ALLOW_CALL(mock_co2, supports_temp_hum()).RETURN(false);
  ALLOW_CALL(mock_pm, supports_temp_hum()).RETURN(false);
  ALLOW_CALL(mock_pressure, supports_temp_hum()).RETURN(false);
  ALLOW_CALL(mock_pm, wake()).RETURN(true); // prepare/run wake PM before warmup

  Sensors sensors{};
  sensors.temp_hum = &mock_temp_hum;
  sensors.co2 = &mock_co2;
  sensors.pms_a = &mock_pm;
  sensors.tvoc_nox = &mock_tvoc_nox;
  sensors.pressure = &mock_pressure;

  SensorManager manager(sensors);

  MockRTOS mock_rtos;
  RTOS::set_instance(&mock_rtos);
  ALLOW_CALL(mock_rtos, get_time_ms_impl()).RETURN(0);
  ALLOW_CALL(mock_rtos, delay_ms_impl(trompeloeil::_));
  ALLOW_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
      .RETURN(true);

  SensorProducer producer(manager, &event_queue_sentinel, {});
  SensorProducerTestAccess access(producer);

  SECTION("stop keeps PM measuring but turns off the gas heater after task teardown") {
    access.set_task_handle(&event_queue_sentinel);
    REQUIRE_CALL(mock_tvoc_nox, stop_measurement())
        .LR_SIDE_EFFECT(CHECK_FALSE(access.has_task()))
        .RETURN(true);
    producer.stop(false);
  }

  SECTION("stop sleeps PM and turns off the gas heater after task teardown") {
    access.set_task_handle(&event_queue_sentinel);
    REQUIRE_CALL(mock_pm, sleep()).RETURN(true);
    REQUIRE_CALL(mock_tvoc_nox, stop_measurement())
        .LR_SIDE_EFFECT(CHECK_FALSE(access.has_task()))
        .RETURN(true);
    producer.stop(true);
  }

  SECTION("heater-off failure does not leave the worker running") {
    access.set_task_handle(&event_queue_sentinel);
    REQUIRE_CALL(mock_tvoc_nox, stop_measurement()).RETURN(false);
    producer.stop(false);
    CHECK_FALSE(access.has_task());
  }

  // -----------------------------------------------------------------------
  // handle_calibration
  // -----------------------------------------------------------------------

  SECTION("handle_calibration calls calibrate_co2 and posts event") {
    REQUIRE_CALL(mock_co2, supports_calibration()).RETURN(true);
    REQUIRE_CALL(mock_co2, do_baseline_calibration(trompeloeil::_)).RETURN(true);
    REQUIRE_CALL(mock_co2, is_baseline_calibration_done()).RETURN(true);

    // Capture the posted event
    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    access.handle_calibration();

    CHECK(captured.type == EventType::Co2CalibrationDone);
    CHECK(captured.co2_cal_result == static_cast<uint8_t>(Co2CalibrationResult::Success));
  }

  SECTION("handle_co2_abc_period applies the requested period") {
    access.set_co2_abc_days(7);
    REQUIRE_CALL(mock_co2, supports_abc_period_configuration()).RETURN(true);
    REQUIRE_CALL(mock_co2, set_abc_period_days(7)).RETURN(true);

    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    access.handle_co2_abc_period();

    CHECK(captured.type == EventType::Co2AbcPeriodDone);
    CHECK(captured.co2_abc_result == static_cast<uint8_t>(Co2AbcPeriodResult::Success));
  }

  SECTION("handle_co2_abc_period forwards the disabled sentinel") {
    access.set_co2_abc_days(-1);
    REQUIRE_CALL(mock_co2, supports_abc_period_configuration()).RETURN(true);
    REQUIRE_CALL(mock_co2, set_abc_period_days(-1)).RETURN(true);

    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    access.handle_co2_abc_period();

    CHECK(captured.type == EventType::Co2AbcPeriodDone);
    CHECK(captured.co2_abc_result == static_cast<uint8_t>(Co2AbcPeriodResult::Success));
  }

  SECTION("handle_tvoc_nox_learning_offsets applies both offsets and posts completion") {
    REQUIRE(manager.configure_tvoc_nox_index(10000));
    access.set_tvoc_nox_learning_offsets(24, 48);

    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    access.handle_tvoc_nox_learning_offsets();

    CHECK(captured.type == EventType::TvocNoxLearningOffsetDone);
    CHECK(captured.tvoc_nox_learning_offset_result ==
          static_cast<uint8_t>(TvocNoxLearningOffsetResult::Success));
  }

  // -----------------------------------------------------------------------
  // handle_prepare
  // -----------------------------------------------------------------------

  SECTION("handle_prepare wakes PM and reports start without blocking") {
    REQUIRE_CALL(mock_pm, wake()).RETURN(true);
    FORBID_CALL(mock_tvoc_nox, run_conditioning());
    FORBID_CALL(mock_pm, read(trompeloeil::_));
    FORBID_CALL(mock_rtos, delay_ms_impl(trompeloeil::_));
    std::vector<EventType> events;
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(events.push_back(static_cast<const Event *>(_2)->type))
        .RETURN(true);

    access.handle_prepare();
    CHECK(events == std::vector<EventType>{EventType::PmPreparationStarted});
  }

  SECTION("handle_pm_sleep sleeps PM and posts PmSensorAsleep") {
    REQUIRE_CALL(mock_pm, sleep()).RETURN(true);

    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    access.handle_pm_sleep();

    CHECK(captured.type == EventType::PmSensorAsleep);
  }

  // -----------------------------------------------------------------------
  // handle_self_test — bulk AQ self-test (single measurement -> pass/fail)
  // -----------------------------------------------------------------------

  SECTION("handle_self_test all valid -> all roles pass, posts SensorTestDone") {
    PMData pm_ok{};
    pm_ok.pm_25 = 5.0f;
    TVOCNOxData tvoc_ok{100, 25000, 1, 18000};
    PressureData pressure_ok{};
    pressure_ok.pressure = 1013.0f;

    EXPECT_READ(mock_temp_hum, (TempHumData{22.5f, 55.0f}), true);
    EXPECT_READ(mock_co2, (CO2Data{400}), true);
    EXPECT_READ(mock_pm, pm_ok, true);
    EXPECT_READ(mock_tvoc_nox, tvoc_ok, true);
    EXPECT_READ(mock_pressure, pressure_ok, true);

    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    access.handle_self_test();

    CHECK(captured.type == EventType::SensorTestDone);
    CHECK(captured.sensor_test_results.co2_pass);
    CHECK(captured.sensor_test_results.pm_pass);
    CHECK(captured.sensor_test_results.temp_hum_pass);
    CHECK(captured.sensor_test_results.tvoc_nox_pass);
    CHECK(captured.sensor_test_results.pressure_pass);
    CHECK(captured.sensor_test_results.all_pass());
  }

  SECTION("handle_self_test failed reads -> those roles fail") {
    // CO2 + temp/hum valid; PM read fails; TVOC/NOx + pressure invalid values.
    EXPECT_READ(mock_temp_hum, (TempHumData{22.5f, 55.0f}), true);
    EXPECT_READ(mock_co2, (CO2Data{400}), true);
    EXPECT_READ(mock_pm, (PMData{}), false);            // read failure -> pm fail
    EXPECT_READ(mock_tvoc_nox, (TVOCNOxData{}), true);  // valid read, invalid indices
    EXPECT_READ(mock_pressure, (PressureData{}), true); // valid read, invalid pressure

    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    access.handle_self_test();

    CHECK(captured.type == EventType::SensorTestDone);
    CHECK(captured.sensor_test_results.co2_pass);
    CHECK(captured.sensor_test_results.temp_hum_pass);
    CHECK_FALSE(captured.sensor_test_results.pm_pass);
    CHECK_FALSE(captured.sensor_test_results.tvoc_nox_pass);
    CHECK_FALSE(captured.sensor_test_results.pressure_pass);
    CHECK_FALSE(captured.sensor_test_results.all_pass());
  }

  // -----------------------------------------------------------------------
  // handle_measurement — sampler active
  // -----------------------------------------------------------------------

  SECTION("sampler active: strips TvocNox from All, splices cache") {
    access.set_sampler_enabled(true);
    MeasurementOrigin origin = MeasurementOrigin::Scheduled;
    SECTION("scheduled measurement") {}
    SECTION("refresh measurement") { origin = MeasurementOrigin::Refresh; }

    // Pre-set the TVOC/NOx cache with known values
    TVOCNOxData cached{.tvoc_index = 150, .tvoc_raw = 25000, .nox_index = 42, .nox_raw = 18000};
    access.set_last_tvoc_nox(cached);

    // TvocNox stripped → SGP41 must NOT be read
    FORBID_CALL(mock_tvoc_nox, read(trompeloeil::_));

    // Other sensors should be read (Other + PM groups)
    EXPECT_READ(mock_temp_hum, (TempHumData{22.5f, 55.0f}), true);
    EXPECT_READ(mock_co2, (CO2Data{400}), true);
    EXPECT_READ(mock_pm, (PMData{}), false);
    EXPECT_READ(mock_pressure, (PressureData{}), false);

    // Capture the posted event to verify splice
    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    uint32_t notify = SensorProducerTestAccess::encode_notify(1, SensorGroup::All, origin);
    access.handle_measurement(notify);
    CHECK(captured.sensor_data.origin == origin);

    // The posted event should carry the spliced cache, not invalid sentinels
    CHECK(captured.sensor_data.measures.tvoc_nox.tvoc_index == 150);
    CHECK(captured.sensor_data.measures.tvoc_nox.tvoc_raw == 25000);
    CHECK(captured.sensor_data.measures.tvoc_nox.nox_index == 42);
    CHECK(captured.sensor_data.measures.tvoc_nox.nox_raw == 18000);

    // Other fields from real reads
    CHECK(captured.sensor_data.measures.co2.co2 == 400);
  }

  // -----------------------------------------------------------------------
  // handle_measurement — sampler inactive
  // -----------------------------------------------------------------------

  SECTION("sampler inactive: preserves original mask, reads SGP41") {
    access.set_sampler_enabled(false);

    // All groups active → SGP41 SHOULD be read
    EXPECT_READ(mock_tvoc_nox,
                (TVOCNOxData{MeasuresInvalid::TVOC, 30000, MeasuresInvalid::NOX, 20000}), true);
    EXPECT_READ(mock_temp_hum, (TempHumData{22.5f, 55.0f}), true);
    EXPECT_READ(mock_co2, (CO2Data{400}), true);
    EXPECT_READ(mock_pm, (PMData{}), false);
    EXPECT_READ(mock_pressure, (PressureData{}), false);

    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    uint32_t notify = SensorProducerTestAccess::encode_notify(1, SensorGroup::All);
    access.handle_measurement(notify);

    // TVOC/NOx should come from SensorManager (not spliced cache)
    CHECK(captured.sensor_data.measures.tvoc_nox.tvoc_raw == 30000);
    CHECK(captured.sensor_data.measures.tvoc_nox.nox_raw == 20000);
  }

  // -----------------------------------------------------------------------
  // handle_measurement — defaults
  // -----------------------------------------------------------------------

  SECTION("zero iterations defaults to 1") {
    access.set_sampler_enabled(false);

    // Exactly one read expected (1 iteration)
    EXPECT_READ(mock_temp_hum, (TempHumData{22.5f, 55.0f}), true);
    EXPECT_READ(mock_co2, (CO2Data{400}), true);
    EXPECT_READ(mock_pm, (PMData{}), false);
    EXPECT_READ(mock_tvoc_nox, (TVOCNOxData{}), false);
    EXPECT_READ(mock_pressure, (PressureData{}), false);

    uint32_t notify = SensorProducerTestAccess::encode_notify(0, SensorGroup::All);
    access.handle_measurement(notify);
  }

  SECTION("None group defaults to All") {
    access.set_sampler_enabled(false);

    // All sensors should be read
    EXPECT_READ(mock_temp_hum, (TempHumData{22.5f, 55.0f}), true);
    EXPECT_READ(mock_co2, (CO2Data{400}), true);
    EXPECT_READ(mock_pm, (PMData{}), false);
    EXPECT_READ(mock_tvoc_nox, (TVOCNOxData{}), false);
    EXPECT_READ(mock_pressure, (PressureData{}), false);

    uint32_t notify = SensorProducerTestAccess::encode_notify(1, SensorGroup::None);
    access.handle_measurement(notify);
  }

  // -----------------------------------------------------------------------
  // handle_measurement — temp/hum caching
  // -----------------------------------------------------------------------

  SECTION("caches valid temp_hum_a for compensation") {
    access.set_sampler_enabled(false);

    EXPECT_READ(mock_temp_hum, (TempHumData{24.0f, 60.0f}), true);
    EXPECT_READ(mock_co2, (CO2Data{400}), true);
    EXPECT_READ(mock_pm, (PMData{}), false);
    EXPECT_READ(mock_tvoc_nox, (TVOCNOxData{}), false);
    EXPECT_READ(mock_pressure, (PressureData{}), false);

    uint32_t notify = SensorProducerTestAccess::encode_notify(1, SensorGroup::All);
    access.handle_measurement(notify);

    CHECK(access.last_temp_hum_valid());
    CHECK(access.last_temp_hum().temperature == 24.0f);
    CHECK(access.last_temp_hum().humidity == 60.0f);
  }

  SECTION("does not cache invalid temp_hum_a") {
    access.set_sampler_enabled(false);

    // Return invalid temp/hum
    EXPECT_READ(mock_temp_hum,
                (TempHumData{MeasuresInvalid::TEMPERATURE, MeasuresInvalid::HUMIDITY}), true);
    EXPECT_READ(mock_co2, (CO2Data{400}), true);
    EXPECT_READ(mock_pm, (PMData{}), false);
    EXPECT_READ(mock_tvoc_nox, (TVOCNOxData{}), false);
    EXPECT_READ(mock_pressure, (PressureData{}), false);

    uint32_t notify = SensorProducerTestAccess::encode_notify(1, SensorGroup::All);
    access.handle_measurement(notify);

    CHECK_FALSE(access.last_temp_hum_valid());
  }

  // -----------------------------------------------------------------------
  // handle_sampler_tick
  // -----------------------------------------------------------------------

  SECTION("sampler tick pushes compensation when valid") {
    access.set_last_temp_hum({22.0f, 55.0f}, true);

    REQUIRE_CALL(mock_tvoc_nox, set_compensation(22.0f, 55.0f));
    EXPECT_READ(mock_tvoc_nox,
                (TVOCNOxData{MeasuresInvalid::TVOC, 25000, MeasuresInvalid::NOX, 18000}), true);

    access.handle_sampler_tick();

    CHECK(access.last_tvoc_nox().tvoc_raw == 25000);
    CHECK(access.last_tvoc_nox().nox_raw == 18000);
  }

  SECTION("sampler tick skips compensation when not valid") {
    access.set_last_temp_hum({}, false);

    FORBID_CALL(mock_tvoc_nox, set_compensation(trompeloeil::_, trompeloeil::_));
    EXPECT_READ(mock_tvoc_nox,
                (TVOCNOxData{MeasuresInvalid::TVOC, 25000, MeasuresInvalid::NOX, 18000}), true);

    access.handle_sampler_tick();

    CHECK(access.last_tvoc_nox().tvoc_raw == 25000);
  }
}

// ===========================================================================
// PM retention tests
// ===========================================================================

TEST_CASE("SensorProducer retains PM for two minutes after a valid reading", "[SensorProducer]") {
  MockPMSensor mock_pm;
  ALLOW_CALL(mock_pm, supports_temp_hum()).RETURN(false);
  Sensors sensors{};
  sensors.pms_a = &mock_pm;
  SensorManager manager(sensors);

  uint64_t now = 0;
  Event captured{};
  MockRTOS mock_rtos;
  RTOS::set_instance(&mock_rtos);
  ALLOW_CALL(mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  ALLOW_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
      .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
      .RETURN(true);

  SensorProducer producer(manager, &event_queue_sentinel, {});
  SensorProducerTestAccess access(producer);
  auto measure = [&](const PMData &data, bool success,
                     MeasurementOrigin origin = MeasurementOrigin::Scheduled) {
    EXPECT_READ(mock_pm, data, success);
    access.handle_measurement(SensorProducerTestAccess::encode_notify(1, SensorGroup::PM, origin));
    REQUIRE(captured.type == EventType::SensorDataReady);
    CHECK(captured.sensor_data.origin == origin);
    return captured.sensor_data.measures.pm_a;
  };

  // No cached sample at startup, including when the clock is zero.
  CHECK_FALSE(measure({}, false).is_pm_25_valid());
  const PMData initial{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
  REQUIRE(measure(initial, true).pm_25 == initial.pm_25);

  SECTION("failed reads retain the whole snapshot without extending its lifetime") {
    for (const uint64_t age_ms : {60000, 119999, 120000, 180000}) {
      now = age_ms;
      const PMData result = measure({}, false);
      if (age_ms < 120000) {
        CHECK(result.pm_01 == initial.pm_01);
        CHECK(result.pm_25 == initial.pm_25);
        CHECK(result.pm_10 == initial.pm_10);
        CHECK(result.pm_01_sp == initial.pm_01_sp);
        CHECK(result.pm_25_sp == initial.pm_25_sp);
        CHECK(result.pm_10_sp == initial.pm_10_sp);
        CHECK(result.pm_03_pc == initial.pm_03_pc);
        CHECK(result.pm_05_pc == initial.pm_05_pc);
        CHECK(result.pm_01_pc == initial.pm_01_pc);
        CHECK(result.pm_25_pc == initial.pm_25_pc);
        CHECK(result.pm_5_pc == initial.pm_5_pc);
        CHECK(result.pm_10_pc == initial.pm_10_pc);
      } else {
        CHECK(result.pm_01 == MeasuresInvalid::PM);
        CHECK(result.pm_25 == MeasuresInvalid::PM);
        CHECK(result.pm_10 == MeasuresInvalid::PM);
        CHECK(result.pm_05_pc == MeasuresInvalid::PM);
      }
    }
  }

  SECTION("refresh uses the same cache and expiry") {
    now = 119999;
    CHECK(measure({}, false, MeasurementOrigin::Refresh).pm_25 == initial.pm_25);
    now = 120000;
    CHECK_FALSE(measure({}, false, MeasurementOrigin::Refresh).is_pm_25_valid());
  }

  SECTION("a new valid reading replaces the snapshot and restarts its lifetime") {
    now = 60000;
    PMData replacement{};
    replacement.pm_25 = 0; // Zero is valid; unsupported fields remain invalid.
    CHECK(measure(replacement, true).pm_25 == 0);
    now = 120000;
    const PMData retained = measure({}, false);
    CHECK(retained.pm_25 == 0);
    CHECK_FALSE(retained.is_pm_01_valid());
    now = 180000;
    CHECK_FALSE(measure({}, false).is_pm_25_valid());
    now = 180001;
    CHECK(measure(initial, true).pm_25 == initial.pm_25);
    now = 180002;
    CHECK(measure({}, false).pm_25 == initial.pm_25);
  }

  SECTION("a successful read with invalid PM2.5 does not refresh the cache") {
    now = 60000;
    CHECK(measure({}, true).pm_25 == initial.pm_25);
    now = 120000;
    CHECK_FALSE(measure({}, true).is_pm_25_valid());
  }

  SECTION("PM retention expires across the 32-bit clock rollover") {
    now = UINT32_MAX - 60000;
    REQUIRE(measure(initial, true).pm_25 == initial.pm_25);
    now += 119999;
    CHECK(measure({}, false).pm_25 == initial.pm_25);
    ++now;
    CHECK_FALSE(measure({}, false).is_pm_25_valid());
  }

  SECTION("measurements that omit PM do not inject or refresh cached PM") {
    now = 60000;
    access.handle_measurement(SensorProducerTestAccess::encode_notify(1, SensorGroup::Other));
    CHECK_FALSE(captured.sensor_data.measures.pm_a.is_pm_25_valid());
    now = 120000;
    CHECK_FALSE(measure({}, false).is_pm_25_valid());
  }

  SECTION("self-test still reports a failed fresh read with a valid cache") {
    EXPECT_READ(mock_pm, (PMData{}), false);
    access.handle_self_test();
    CHECK(captured.type == EventType::SensorTestDone);
    CHECK_FALSE(captured.sensor_test_results.pm_pass);
  }
}

// ===========================================================================
// CO2 retention tests
// ===========================================================================

TEST_CASE("SensorProducer retains CO2 for two minutes after a valid reading", "[SensorProducer]") {
  MockCO2Sensor mock_co2;
  ALLOW_CALL(mock_co2, supports_temp_hum()).RETURN(false);
  Sensors sensors{};
  sensors.co2 = &mock_co2;
  SensorManager manager(sensors);

  uint64_t now = 0;
  Event captured{};
  MockRTOS mock_rtos;
  RTOS::set_instance(&mock_rtos);
  ALLOW_CALL(mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  ALLOW_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
      .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
      .RETURN(true);

  SensorProducer producer(manager, &event_queue_sentinel, {});
  SensorProducerTestAccess access(producer);
  auto measure = [&](const CO2Data &data, bool success,
                     MeasurementOrigin origin = MeasurementOrigin::Scheduled) {
    EXPECT_READ(mock_co2, data, success);
    access.handle_measurement(
        SensorProducerTestAccess::encode_notify(1, SensorGroup::Other, origin));
    REQUIRE(captured.type == EventType::SensorDataReady);
    CHECK(captured.sensor_data.origin == origin);
    return captured.sensor_data.measures.co2;
  };

  CHECK_FALSE(measure({}, false).is_valid());
  const CO2Data initial{800};
  REQUIRE(measure(initial, true).co2 == initial.co2);

  SECTION("failed reads do not extend the lifetime") {
    for (const uint64_t age_ms : {60000, 119999, 120000, 180000}) {
      now = age_ms;
      CHECK(measure({}, false).co2 == (age_ms < 120000 ? initial.co2 : MeasuresInvalid::CO2));
    }
  }

  SECTION("refresh uses the same cache and expiry") {
    now = 119999;
    CHECK(measure({}, false, MeasurementOrigin::Refresh).co2 == initial.co2);
    now = 120000;
    CHECK_FALSE(measure({}, false, MeasurementOrigin::Refresh).is_valid());
  }

  SECTION("a new valid reading replaces the cache and restarts its lifetime") {
    now = 60000;
    const CO2Data replacement{500};
    CHECK(measure(replacement, true).co2 == replacement.co2);
    now = 120000;
    CHECK(measure({}, false).co2 == replacement.co2);
    now = 180000;
    CHECK_FALSE(measure({}, false).is_valid());
    now = 180001;
    CHECK(measure(initial, true).co2 == initial.co2);
    now = 180002;
    CHECK(measure({}, false).co2 == initial.co2);
  }

  SECTION("out-of-range readings do not refresh the cache") {
    now = 60000;
    CHECK(measure({MeasuresRange::MIN_VALID_CO2 - 1}, true).co2 == initial.co2);
    now = 119999;
    CHECK(measure({MeasuresRange::MAX_VALID_CO2 + 1}, true).co2 == initial.co2);
    now = 120000;
    CHECK_FALSE(measure({}, true).is_valid());
  }

  SECTION("CO2 retention expires across the 32-bit clock rollover") {
    now = UINT32_MAX - 60000;
    REQUIRE(measure(initial, true).co2 == initial.co2);
    now += 119999;
    CHECK(measure({}, false).co2 == initial.co2);
    ++now;
    CHECK_FALSE(measure({}, false).is_valid());
  }

  SECTION("measurements that omit CO2 do not inject or refresh cached CO2") {
    now = 60000;
    access.handle_measurement(SensorProducerTestAccess::encode_notify(1, SensorGroup::PM));
    CHECK_FALSE(captured.sensor_data.measures.co2.is_valid());
    now = 120000;
    CHECK_FALSE(measure({}, false).is_valid());
  }

  SECTION("self-test still reports a failed fresh read with a valid cache") {
    EXPECT_READ(mock_co2, (CO2Data{}), false);
    access.handle_self_test();
    CHECK(captured.type == EventType::SensorTestDone);
    CHECK_FALSE(captured.sensor_test_results.co2_pass);
  }
}

// A CO2 sensor that takes the ambient pressure (the S12).
class MockCO2SensorWithPressure : public trompeloeil::mock_interface<CO2Sensor> {
public:
  IMPLEMENT_MOCK0(init);
  IMPLEMENT_MOCK1(read);
  IMPLEMENT_CONST_MOCK0(supports_temp_hum);
  IMPLEMENT_MOCK0(temp_hum_data);
  IMPLEMENT_CONST_MOCK0(supports_ambient_pressure);
  IMPLEMENT_MOCK1(set_ambient_pressure_hpa);
  IMPLEMENT_MOCK1(read_status);
};

TEST_CASE("SensorProducer feeds the measured pressure to the CO2 sensor", "[SensorProducer]") {
  MockCO2SensorWithPressure mock_co2;
  MockPressureSensor mock_pressure;
  ALLOW_CALL(mock_co2, supports_temp_hum()).RETURN(false);
  ALLOW_CALL(mock_pressure, supports_temp_hum()).RETURN(false);
  ALLOW_CALL(mock_co2, supports_ambient_pressure()).RETURN(true);
  ALLOW_CALL(mock_co2, read_status(trompeloeil::_)).RETURN(false);
  Sensors sensors{};
  sensors.co2 = &mock_co2;
  sensors.pressure = &mock_pressure;
  SensorManager manager(sensors);

  Event captured{};
  MockRTOS mock_rtos;
  RTOS::set_instance(&mock_rtos);
  ALLOW_CALL(mock_rtos, get_time_ms_impl()).RETURN(0);
  ALLOW_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
      .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
      .RETURN(true);

  SensorProducer producer(manager, &event_queue_sentinel, {});
  SensorProducerTestAccess access(producer);

  SECTION("a valid pressure is passed on after the measurement") {
    EXPECT_READ(mock_co2, (CO2Data{600}), true);
    EXPECT_READ(mock_pressure, (PressureData{1030.9f, -146.3f}), true);
    REQUIRE_CALL(mock_co2, set_ambient_pressure_hpa(1030.9f)).RETURN(true);
    access.handle_measurement(SensorProducerTestAccess::encode_notify(1, SensorGroup::Other));
    CHECK(captured.sensor_data.measures.co2.co2 == 600);
  }

  SECTION("no pressure is passed on without a valid one") {
    FORBID_CALL(mock_co2, set_ambient_pressure_hpa(trompeloeil::_));
    EXPECT_READ(mock_co2, (CO2Data{600}), true);
    EXPECT_READ(mock_pressure, (PressureData{}), false);
    access.handle_measurement(SensorProducerTestAccess::encode_notify(1, SensorGroup::Other));
    CHECK(captured.sensor_data.measures.co2.co2 == 600);
  }

  SECTION("a measurement without the pressure group passes nothing on") {
    FORBID_CALL(mock_co2, set_ambient_pressure_hpa(trompeloeil::_));
    access.handle_measurement(SensorProducerTestAccess::encode_notify(1, SensorGroup::PM));
  }
}

// The CO2 sensor's settings ride on the measurement event, read at most every
// 10 s (I2C reads only).
TEST_CASE("SensorProducer reads the CO2 sensor's settings every 10 s", "[SensorProducer]") {
  MockCO2SensorWithPressure mock_co2;
  ALLOW_CALL(mock_co2, supports_temp_hum()).RETURN(false);
  ALLOW_CALL(mock_co2, supports_ambient_pressure()).RETURN(true);
  ALLOW_CALL(mock_co2, read(trompeloeil::_)).SIDE_EFFECT(_1 = CO2Data{600}).RETURN(true);
  Sensors sensors{};
  sensors.co2 = &mock_co2;
  SensorManager manager(sensors);

  uint64_t now = 0;
  Event captured{};
  MockRTOS mock_rtos;
  RTOS::set_instance(&mock_rtos);
  ALLOW_CALL(mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  ALLOW_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
      .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
      .RETURN(true);

  SensorProducer producer(manager, &event_queue_sentinel, {});
  SensorProducerTestAccess access(producer);
  int reads = 0;
  ALLOW_CALL(mock_co2, read_status(trompeloeil::_))
      .LR_SIDE_EFFECT(++reads; _1.valid = true; _1.meter_control = 0xEE; _1.co2_uncompensated = 610)
      .RETURN(true);
  auto measure = [&](SensorGroup group = SensorGroup::Other) {
    access.handle_measurement(SensorProducerTestAccess::encode_notify(1, group));
    return captured.sensor_data.co2_status;
  };

  Co2SensorStatus st = measure();
  CHECK(reads == 1);
  CHECK(st.valid);
  CHECK(st.meter_control == 0xEE);
  CHECK(st.co2_uncompensated == 610);
  now = 9999;
  CHECK_FALSE(measure().valid);
  CHECK(reads == 1);
  now = 10000;
  CHECK(measure().valid);
  CHECK(reads == 2);
  now = 30000;
  CHECK_FALSE(measure(SensorGroup::PM).valid); // no CO2 measured, nothing read
  CHECK(reads == 2);
}

// ===========================================================================
// run() integration tests
// ===========================================================================

TEST_CASE("SensorProducer PM preparation preserves gas sampling cadence", "[SensorProducer]") {
  constexpr uint64_t warmup_interval_ms = CONFIG_SENSOR_WARMUP_INTERVAL_MS;
  constexpr uint64_t warmup_duration_ms = CONFIG_SENSOR_WARMUP_DURATION_MS;
  constexpr uint64_t sampler_interval_ms = SGP41_INDEX_SAMPLING_INTERVAL_MS;
  constexpr int boot_warmup_steps = warmup_duration_ms / warmup_interval_ms;

  uint64_t now = 0;
  uint64_t prepare_offset_ms = sampler_interval_ms - warmup_interval_ms / 2;
  bool sampler_wired = true;
  bool cancel_warmup = false;
  bool repeat_prepare = false;

  SECTION("gas deadline falls between PM discard reads") {}
  SECTION("gas deadline coincides with PM discard reads") {
    prepare_offset_ms = sampler_interval_ms;
  }
  SECTION("PM preparation completes without a gas sensor") { sampler_wired = false; }
  SECTION("sleep cancels pending preparation while gas sampling continues") {
    cancel_warmup = true;
  }
  SECTION("duplicate preparation does not restart warmup") { repeat_prepare = true; }

  const uint64_t boot_end_ms = now + boot_warmup_steps * warmup_interval_ms;
  const uint64_t prepare_ms = boot_end_ms + prepare_offset_ms;
  const uint64_t prepared_ms = prepare_ms + warmup_duration_ms;
  const uint64_t sleep_ms = prepare_ms + warmup_duration_ms / 2;
  const uint64_t finish_ms = prepared_ms + sampler_interval_ms + 1;

  struct Notification {
    uint64_t at_ms;
    uint32_t value;
  };
  std::vector<Notification> notifications{{prepare_ms, SensorProducerTestAccess::notify_prepare()}};
  if (repeat_prepare) {
    notifications.push_back(
        {prepare_ms + warmup_interval_ms / 2, SensorProducerTestAccess::notify_prepare()});
  }
  if (cancel_warmup) {
    notifications.push_back({sleep_ms, SensorProducerTestAccess::notify_pm_sleep()});
  }

  MockTVOCNOxSensor mock_tvoc_nox;
  MockPMSensor mock_pm;
  Sensors sensors{};
  sensors.tvoc_nox = sampler_wired ? &mock_tvoc_nox : nullptr;
  sensors.pms_a = &mock_pm;
  SensorManager manager(sensors);
  MockRTOS mock_rtos;
  RTOS::set_instance(&mock_rtos);
  SensorProducer producer(manager, &event_queue_sentinel, {});
  SensorProducerTestAccess access(producer);

  bool boot_complete = false;
  std::vector<uint64_t> pm_read_times;
  std::vector<uint64_t> gas_read_times;
  std::vector<EventType> events;
  std::vector<uint64_t> event_times;
  int conditioning_calls = 0;
  int sleep_calls = 0;

  // Only startup may condition SGP41 or delay the producer task.
  ALLOW_CALL(mock_tvoc_nox, run_conditioning())
      .LR_WITH(!boot_complete)
      .LR_SIDE_EFFECT(++conditioning_calls)
      .RETURN(true);
  ALLOW_CALL(mock_rtos, delay_ms_impl(trompeloeil::_))
      .LR_WITH(!boot_complete)
      .LR_SIDE_EFFECT(now += _1);
  ALLOW_CALL(mock_rtos, get_time_ms_impl()).LR_RETURN(now);
  REQUIRE_CALL(mock_pm, wake()).TIMES(2).RETURN(true);
  ALLOW_CALL(mock_pm, supports_temp_hum()).RETURN(false);
  ALLOW_CALL(mock_pm, sleep()).LR_SIDE_EFFECT(++sleep_calls).RETURN(true);
  ALLOW_CALL(mock_pm, read(trompeloeil::_))
      .LR_SIDE_EFFECT(if (boot_complete) { pm_read_times.push_back(now); })
      .RETURN(false); // Failed discard reads must not abort preparation.
  ALLOW_CALL(mock_tvoc_nox, read(trompeloeil::_))
      .LR_SIDE_EFFECT(gas_read_times.push_back(now))
      .SIDE_EFFECT(_1 = TVOCNOxData{MeasuresInvalid::TVOC, 25000, MeasuresInvalid::NOX, 18000})
      .RETURN(true);
  ALLOW_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
      .LR_SIDE_EFFECT(if (boot_complete) {
        events.push_back(static_cast<const Event *>(_2)->type);
        event_times.push_back(now);
      })
      .RETURN(true);

  size_t notification_index = 0;
  unsigned wait_count = 0;
  auto wait_for_notification = [&](uint32_t *value, uint32_t timeout) {
    boot_complete = true;
    // Guard against a busy loop instead of a scheduled wait.
    REQUIRE(timeout > 0);
    REQUIRE(++wait_count < 100);
    const uint64_t timeout_ms = timeout == UINT32_MAX ? finish_ms : now + timeout;
    if (notification_index < notifications.size() &&
        notifications[notification_index].at_ms <= timeout_ms) {
      now = notifications[notification_index].at_ms;
      *value = notifications[notification_index++].value;
      return true;
    }
    now = std::min(timeout_ms, finish_ms);
    if (now == finish_ms) {
      access.set_running(false);
    }
    return false;
  };
  ALLOW_CALL(mock_rtos, task_notify_wait_impl(trompeloeil::_, trompeloeil::_))
      .LR_RETURN(wait_for_notification(_1, _2));

  access.set_running(true);
  access.run();

  CHECK(notification_index == notifications.size());
  CHECK(conditioning_calls == (sampler_wired ? boot_warmup_steps : 0));
  CHECK(sleep_calls == (cancel_warmup ? 1 : 0));
  CHECK(events ==
        std::vector<EventType>{EventType::PmPreparationStarted,
                               cancel_warmup ? EventType::PmSensorAsleep : EventType::PmPrepared});
  CHECK(event_times == std::vector<uint64_t>{prepare_ms, cancel_warmup ? sleep_ms : prepared_ms});

  std::vector<uint64_t> expected_pm_read_times;
  for (uint64_t at = prepare_ms; at < (cancel_warmup ? sleep_ms : prepared_ms);
       at += warmup_interval_ms) {
    expected_pm_read_times.push_back(at);
  }
  CHECK(pm_read_times == expected_pm_read_times);

  std::vector<uint64_t> expected_gas_read_times;
  if (sampler_wired) {
    for (uint64_t at = boot_end_ms + sampler_interval_ms; at < finish_ms;
         at += sampler_interval_ms) {
      expected_gas_read_times.push_back(at);
    }
  }
  CHECK(gas_read_times == expected_gas_read_times);
}

TEST_CASE("SensorProducer run()", "[SensorProducer]") {
  MockTVOCNOxSensor mock_tvoc_nox;
  MockPMSensor mock_pm;

  ALLOW_CALL(mock_pm, supports_temp_hum()).RETURN(false);
  ALLOW_CALL(mock_pm, wake()).RETURN(true); // run() wakes PM before warmup

  Sensors sensors{};
  sensors.tvoc_nox = &mock_tvoc_nox;
  sensors.pms_a = &mock_pm;

  SensorManager manager(sensors);

  MockRTOS mock_rtos;
  RTOS::set_instance(&mock_rtos);
  ALLOW_CALL(mock_rtos, delay_ms_impl(trompeloeil::_));
  ALLOW_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
      .RETURN(true);

  SensorProducer producer(manager, &event_queue_sentinel, {});
  SensorProducerTestAccess access(producer);

  SECTION("run enables sampler when SGP41 is wired") {
    // run() wakes PM before the initial warmup
    REQUIRE_CALL(mock_pm, wake()).RETURN(true);
    // Warmup: conditioning + PM reads
    ALLOW_CALL(mock_tvoc_nox, run_conditioning()).RETURN(true);
    ALLOW_CALL(mock_pm, read(trompeloeil::_)).RETURN(false);

    // get_time_ms: warmup loop + run loop init
    ALLOW_CALL(mock_rtos, get_time_ms_impl()).RETURN(0);

    // First task_notify_wait: stop the loop immediately
    REQUIRE_CALL(mock_rtos, task_notify_wait_impl(trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(access.set_running(false))
        .RETURN(false);

    access.set_running(true);
    access.run();

    CHECK(access.sampler_enabled());
  }

  SECTION("run: measurement notification dispatches and posts event") {
    ALLOW_CALL(mock_tvoc_nox, run_conditioning()).RETURN(true);
    ALLOW_CALL(mock_pm, read(trompeloeil::_)).RETURN(false);

    static uint64_t fake_time = 0;
    fake_time = 0;
    ALLOW_CALL(mock_rtos, get_time_ms_impl()).LR_RETURN(fake_time);

    trompeloeil::sequence seq;

    // 1st wait: deliver a measurement notification (All, 1 iteration)
    uint32_t notify_all = SensorProducerTestAccess::encode_notify(1, SensorGroup::All);
    REQUIRE_CALL(mock_rtos, task_notify_wait_impl(trompeloeil::_, trompeloeil::_))
        .IN_SEQUENCE(seq)
        .LR_SIDE_EFFECT(*_1 = notify_all)
        .RETURN(true);

    // SGP41 should NOT be read (sampler strips TvocNox)
    FORBID_CALL(mock_tvoc_nox, read(trompeloeil::_));

    // Capture only the result; boot preparation also posts progress events.
    Event captured{};
    REQUIRE_CALL(mock_rtos, queue_send_impl(trompeloeil::_, trompeloeil::_, trompeloeil::_))
        .WITH(static_cast<const Event *>(_2)->type == EventType::SensorDataReady)
        .LR_SIDE_EFFECT(captured = *static_cast<const Event *>(_2))
        .RETURN(true);

    // 2nd wait: stop loop
    REQUIRE_CALL(mock_rtos, task_notify_wait_impl(trompeloeil::_, trompeloeil::_))
        .IN_SEQUENCE(seq)
        .LR_SIDE_EFFECT(access.set_running(false))
        .RETURN(false);

    access.set_running(true);
    access.run();

    CHECK(captured.type == EventType::SensorDataReady);
    // TVOC should be from cache (initial sentinels since no sampler tick yet)
    CHECK(captured.sensor_data.measures.tvoc_nox.tvoc_index == MeasuresInvalid::TVOC);
  }

  SECTION("run: timeout fires sampler tick and caches TVOC") {
    ALLOW_CALL(mock_tvoc_nox, run_conditioning()).RETURN(true);
    ALLOW_CALL(mock_pm, read(trompeloeil::_)).RETURN(false);

    // Time advances past the sampler tick interval
    static uint64_t fake_time = 0;
    fake_time = 0;
    ALLOW_CALL(mock_rtos, get_time_ms_impl()).LR_RETURN(fake_time);

    trompeloeil::sequence seq;

    // 1st wait: timeout (no notification) — time has advanced past tick
    REQUIRE_CALL(mock_rtos, task_notify_wait_impl(trompeloeil::_, trompeloeil::_))
        .IN_SEQUENCE(seq)
        .LR_SIDE_EFFECT(fake_time = SGP41_INDEX_SAMPLING_INTERVAL_MS + 1)
        .RETURN(false);

    // The sampler tick should read SGP41
    EXPECT_READ(mock_tvoc_nox,
                (TVOCNOxData{MeasuresInvalid::TVOC, 25000, MeasuresInvalid::NOX, 18000}), true);

    // 2nd wait: stop loop
    REQUIRE_CALL(mock_rtos, task_notify_wait_impl(trompeloeil::_, trompeloeil::_))
        .IN_SEQUENCE(seq)
        .LR_SIDE_EFFECT(access.set_running(false))
        .RETURN(false);

    access.set_running(true);
    access.run();

    // Cache should be updated with the sampler tick result
    CHECK(access.last_tvoc_nox().tvoc_raw == 25000);
    CHECK(access.last_tvoc_nox().nox_raw == 18000);
  }

  SECTION("run: sampler disabled when no TVOC sensor") {
    // Create a manager without TVOC/NOx
    Sensors no_tvoc{};
    no_tvoc.pms_a = &mock_pm;
    SensorManager no_tvoc_mgr(no_tvoc);
    SensorProducer no_tvoc_producer(no_tvoc_mgr, nullptr, {});
    SensorProducerTestAccess no_tvoc_access(no_tvoc_producer);

    ALLOW_CALL(mock_rtos, get_time_ms_impl()).RETURN(0);
    ALLOW_CALL(mock_pm, read(trompeloeil::_)).RETURN(false);

    // Loop exits immediately
    REQUIRE_CALL(mock_rtos, task_notify_wait_impl(trompeloeil::_, trompeloeil::_))
        .LR_SIDE_EFFECT(no_tvoc_access.set_running(false))
        .RETURN(false);

    no_tvoc_access.set_running(true);
    no_tvoc_access.run();

    CHECK_FALSE(no_tvoc_access.sampler_enabled());
  }
}

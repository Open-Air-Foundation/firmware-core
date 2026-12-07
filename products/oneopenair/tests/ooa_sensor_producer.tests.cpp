/**
 * AirGradient OneOpenAir — Sensor producer tests
 *
 * Checks sampling deadlines, queued readings, and sensor failure handling.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include "ooa_event_queue_fixture.h"
#include "ooa_sensor_producer.h"
#include "services/sensor_manager.h"

namespace {

class FakeCO2 final : public CO2Sensor {
public:
  bool init() override { return true; }
  TempHumData temp_hum_data() override { return {}; }
  bool read(CO2Data &out) override {
    out.co2 = 723;
    return valid;
  }
  bool valid = true;
};

class FakeTempHum final : public TempHumSensor {
public:
  bool init() override { return true; }
  bool read(TempHumData &out) override {
    out = {21.5f, 55.0f};
    return true;
  }
};

class FakeGas final : public TVOCNOxSensor {
public:
  bool init() override { return true; }
  bool start_conditioning() override { return conditioning_ok; }
  bool read(TVOCNOxData &out) override {
    ++reads;
    out.tvoc_raw = 12345;
    out.nox_raw = 23456;
    return true;
  }
  void set_compensation(float temp, float rh) override { compensation = {temp, rh}; }
  TempHumData compensation{};
  unsigned reads = 0;
  bool conditioning_ok = true;
};

TEST_CASE_METHOD(EventQueueFixture, "Each sensor publishes its own reading when due",
                 "[oneopenair][sensor_producer]") {
  FakeCO2 co2;
  FakeTempHum temp_hum;
  Sensors sensors{};
  sensors.co2 = &co2;
  sensors.temp_hum = &temp_hum;
  SensorProducer sensor_producer(events, sensors);
  Event reading{};

  sensor_producer.begin_sampling();
  CHECK(sensor_producer.sample_due() == 4000);
  CHECK_FALSE(RTOS::queue_receive(events, &reading, 0));
  rtos.now_ms = 4000;
  CHECK(sensor_producer.sample_due() == 2000);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::CO2);
  REQUIRE(reading.sensor_data.co2.co2 == 723);
  rtos.now_ms = 6000;
  CHECK(sensor_producer.sample_due() == 2000);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::TempHum);
  REQUIRE(reading.sensor_data.temp_hum.temperature == 21.5f);

  co2.valid = false;
  rtos.now_ms = 8000;
  sensor_producer.sample_due();
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::CO2);
  CHECK(reading.sensor_data.co2.co2 == MeasuresInvalid::CO2);
}

TEST_CASE_METHOD(EventQueueFixture, "A full queue preserves its pending event and sampling resumes",
                 "[oneopenair][sensor_producer]") {
  FakeCO2 co2;
  Sensors sensors{};
  sensors.co2 = &co2;
  SensorProducer sensor_producer(events, sensors);
  Event reading{};
  sensor_producer.begin_sampling();

  Event pending{.type = EventType::SensorDataReady,
                .sensor_data = {.type = SensorType::PM, .pm = {}}};
  pending.sensor_data.pm.pm_25 = 17.0f;
  REQUIRE(RTOS::queue_send(events, &pending));
  rtos.now_ms = 4000;
  sensor_producer.sample_due();
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::PM);
  CHECK(reading.sensor_data.pm.pm_25 == 17.0f);
  CHECK_FALSE(RTOS::queue_receive(events, &reading, 0));
  rtos.now_ms = 8000;
  sensor_producer.sample_due();
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::CO2);
  CHECK(reading.sensor_data.co2.co2 == 723);
}

TEST_CASE_METHOD(EventQueueFixture,
                 "PM preserves unsupported fields and pressure has an independent deadline",
                 "[oneopenair][sensor_producer]") {
  class FakePM final : public PMSensor {
  public:
    bool init(bool) override { return true; }
    bool read(PMData &out) override {
      out.pm_25 = 12.5f;
      return true;
    }
    TempHumData temp_hum_data() override { return {}; }
  } pm;
  class FakePressure final : public PressureSensor {
  public:
    bool init() override { return true; }
    bool read(PressureData &out) override {
      out.pressure = 1005.0f;
      return true;
    }
    TempHumData temp_hum_data() override { return {}; }
  } pressure;

  RTOS::queue_delete(events);
  events = RTOS::queue_create(2, sizeof(Event));
  REQUIRE(events != nullptr);
  Sensors sensors{};
  sensors.pms_a = &pm;
  sensors.pressure = &pressure;
  SensorProducer sensor_producer(events, sensors);
  sensor_producer.begin_sampling();
  Event reading{};
  for (auto time_ms : {2000, 4000}) {
    rtos.now_ms = time_ms;
    sensor_producer.sample_due();
    REQUIRE(RTOS::queue_receive(events, &reading, 0));
    REQUIRE(reading.type == EventType::SensorDataReady);
    REQUIRE(reading.sensor_data.type == SensorType::PM);
    const auto &data = reading.sensor_data.pm;
    CHECK(data.pm_25 == 12.5f);
    CHECK_FALSE(data.is_pm_03_pc_valid());
  }
  rtos.now_ms = 6000;
  CHECK(sensor_producer.sample_due() == 2000);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  CHECK(reading.sensor_data.type == SensorType::PM);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::Pressure);
  CHECK(reading.sensor_data.pressure.pressure == 1005.0f);
  CHECK_FALSE(RTOS::queue_receive(events, &reading, 0));
}

TEST_CASE_METHOD(EventQueueFixture, "Gas conditioning allows other sensors to publish",
                 "[oneopenair][sensor_producer]") {
  FakeGas gas;
  FakeTempHum temp_hum;
  Sensors sensors{};
  sensors.tvoc_nox = &gas;
  sensors.temp_hum = &temp_hum;
  SensorProducer sensor_producer(events, sensors);
  Event reading{};
  sensor_producer.begin_sampling();
  REQUIRE(sensor_producer.sample_due() == 6000);
  rtos.now_ms = 6000;
  REQUIRE(sensor_producer.sample_due() == 4000);
  CHECK(gas.reads == 0);
  CHECK(gas.compensation.humidity == 55.0f);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::TempHum);
  rtos.now_ms = 10000;
  CHECK(sensor_producer.sample_due() == 1000);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::Gas);
  const auto &data = reading.sensor_data.gas;
  CHECK(data.tvoc_raw == 12345);
  CHECK(data.nox_raw == 23456);
  CHECK_FALSE(data.is_tvoc_index_valid());
  rtos.now_ms = 11000;
  sensor_producer.sample_due();
  CHECK(gas.reads == 2);
}

TEST_CASE_METHOD(EventQueueFixture,
                 "Absent sensors and failed gas conditioning leave the producer idle",
                 "[oneopenair][sensor_producer]") {
  FakeGas gas;
  gas.conditioning_ok = false;
  Sensors sensors{};
  sensors.tvoc_nox = &gas;
  SensorProducer sensor_producer(events, sensors);
  sensor_producer.begin_sampling();
  rtos.now_ms = 12000;
  CHECK(sensor_producer.sample_due() == UINT32_MAX);
  CHECK(gas.reads == 0);
}

} // namespace

#include <catch2/catch_test_macros.hpp>

#include "events.h"
#include "orchestrator.h"
#include "periodic_timer.h"
#include "sensor_producer.h"
#include "services/sensor_manager.h"

namespace {

class RecordingConsumer final : public MeasurementConsumer {
public:
  void consume(const SensorData &reading) override {
    last = reading;
    ++deliveries;
  }

  SensorData last{};
  unsigned deliveries = 0;
};

class ClockedRtos : public FreeRTOS {
public:
  uint64_t now_ms = 0;
  uint32_t last_timeout_ms = 0;

  uint64_t get_time_ms_impl() override { return now_ms; }
  bool queue_receive_impl(RtosQueueHandle queue, void *item, uint32_t timeout_ms) override {
    last_timeout_ms = timeout_ms;
    const bool received = FreeRTOS::queue_receive_impl(queue, item, timeout_ms);
    if (!received && timeout_ms != UINT32_MAX) {
      now_ms += timeout_ms;
    }
    return received;
  }
};

struct EventQueueFixture {
  ClockedRtos rtos;
  PeriodicTimer watchdog{nullptr};
  RtosQueueHandle events;

  EventQueueFixture() {
    RTOS::set_instance(&rtos);
    events = RTOS::queue_create(1, sizeof(Event));
  }

  ~EventQueueFixture() {
    RTOS::queue_delete(events);
    RTOS::set_instance(nullptr);
  }
};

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
                 "[oneopenair]") {
  FakeCO2 co2;
  FakeTempHum temp_hum;
  Sensors sensors{};
  sensors.co2 = &co2;
  sensors.temp_hum = &temp_hum;
  SensorProducer sensor_producer(events, sensors);
  RecordingConsumer consumer;
  Orchestrator orchestrator(events, {sensor_producer, consumer, watchdog});

  sensor_producer.begin_sampling();
  CHECK(sensor_producer.sample_due() == 4000);
  CHECK_FALSE(orchestrator.process_next_event());
  rtos.now_ms = 4000;
  CHECK(sensor_producer.sample_due() == 2000);
  REQUIRE(orchestrator.process_next_event());
  REQUIRE(consumer.last.type == SensorType::CO2);
  REQUIRE(consumer.last.co2.co2 == 723);
  rtos.now_ms = 6000;
  CHECK(sensor_producer.sample_due() == 2000);
  REQUIRE(orchestrator.process_next_event());
  REQUIRE(consumer.last.type == SensorType::TempHum);
  REQUIRE(consumer.last.temp_hum.temperature == 21.5f);

  co2.valid = false;
  rtos.now_ms = 8000;
  sensor_producer.sample_due();
  REQUIRE(orchestrator.process_next_event());
  REQUIRE(consumer.last.type == SensorType::CO2);
  CHECK(consumer.last.co2.co2 == MeasuresInvalid::CO2);
}

TEST_CASE_METHOD(EventQueueFixture, "A full queue preserves its pending event and sampling resumes",
                 "[oneopenair]") {
  FakeCO2 co2;
  Sensors sensors{};
  sensors.co2 = &co2;
  SensorProducer sensor_producer(events, sensors);
  RecordingConsumer consumer;
  Orchestrator orchestrator(events, {sensor_producer, consumer, watchdog});
  sensor_producer.begin_sampling();

  Event pending{.type = EventType::SensorDataReady,
                .sensor_data = {.type = SensorType::PM, .pm = {}}};
  pending.sensor_data.pm.pm_25 = 17.0f;
  REQUIRE(RTOS::queue_send(events, &pending));
  rtos.now_ms = 4000;
  sensor_producer.sample_due();
  REQUIRE(orchestrator.process_next_event());
  REQUIRE(consumer.last.type == SensorType::PM);
  CHECK(consumer.last.pm.pm_25 == 17.0f);
  CHECK_FALSE(orchestrator.process_next_event());
  rtos.now_ms = 8000;
  sensor_producer.sample_due();
  REQUIRE(orchestrator.process_next_event());
  REQUIRE(consumer.last.type == SensorType::CO2);
  CHECK(consumer.last.co2.co2 == 723);
}

TEST_CASE_METHOD(EventQueueFixture,
                 "PM preserves unsupported fields and pressure has an independent deadline",
                 "[oneopenair]") {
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
    REQUIRE(reading.sensor_data.type == SensorType::PM);
    const auto &data = reading.sensor_data.pm;
    CHECK(data.pm_25 == 12.5f);
    CHECK_FALSE(data.is_pm_03_pc_valid());
  }
  rtos.now_ms = 6000;
  CHECK(sensor_producer.sample_due() == 2000);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  CHECK(reading.sensor_data.type == SensorType::PM);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.sensor_data.type == SensorType::Pressure);
  CHECK(reading.sensor_data.pressure.pressure == 1005.0f);
  CHECK_FALSE(RTOS::queue_receive(events, &reading, 0));
}

TEST_CASE_METHOD(EventQueueFixture, "Gas conditioning allows other sensors to publish",
                 "[oneopenair]") {
  FakeGas gas;
  FakeTempHum temp_hum;
  Sensors sensors{};
  sensors.tvoc_nox = &gas;
  sensors.temp_hum = &temp_hum;
  SensorProducer sensor_producer(events, sensors);
  RecordingConsumer consumer;
  Orchestrator orchestrator(events, {sensor_producer, consumer, watchdog});
  sensor_producer.begin_sampling();
  REQUIRE(sensor_producer.sample_due() == 6000);
  rtos.now_ms = 6000;
  REQUIRE(sensor_producer.sample_due() == 4000);
  CHECK(gas.reads == 0);
  CHECK(gas.compensation.humidity == 55.0f);
  REQUIRE(orchestrator.process_next_event());
  rtos.now_ms = 10000;
  CHECK(sensor_producer.sample_due() == 1000);
  REQUIRE(orchestrator.process_next_event());
  REQUIRE(consumer.last.type == SensorType::Gas);
  const auto &data = consumer.last.gas;
  CHECK(data.tvoc_raw == 12345);
  CHECK(data.nox_raw == 23456);
  CHECK_FALSE(data.is_tvoc_index_valid());
  rtos.now_ms = 11000;
  sensor_producer.sample_due();
  CHECK(gas.reads == 2);
}

TEST_CASE_METHOD(EventQueueFixture,
                 "Absent sensors and failed gas conditioning leave the producer idle",
                 "[oneopenair]") {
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

TEST_CASE_METHOD(EventQueueFixture, "OneOpenAir wakes for the watchdog on an idle queue",
                 "[oneopenair]") {
  unsigned feeds = 0;
  PeriodicTimer timer([&feeds] { ++feeds; });
  Sensors sensors{};
  SensorProducer sensor_producer(events, sensors);
  RecordingConsumer consumer;
  Orchestrator orchestrator(events, {sensor_producer, consumer, timer});
  REQUIRE(timer.start(100, rtos.now_ms));
  const Event event{.type = EventType::SensorDataReady,
                    .sensor_data = {.type = SensorType::Pressure, .pressure = {1001.0f}}};
  REQUIRE(RTOS::queue_send(events, &event));
  rtos.now_ms = 40;

  REQUIRE(orchestrator.process_next_event());
  CHECK(rtos.last_timeout_ms == 60);
  CHECK(feeds == 0);
  CHECK_FALSE(orchestrator.process_next_event());
  CHECK(rtos.last_timeout_ms == 60);
  CHECK(feeds == 1);

  rtos.now_ms = 200;
  REQUIRE(RTOS::queue_send(events, &event));
  REQUIRE(orchestrator.process_next_event());
  CHECK(rtos.last_timeout_ms == 0);
  CHECK(feeds == 2);
}

} // namespace

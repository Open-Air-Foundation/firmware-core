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

#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "ooa_event_queue_fixture.h"
#include "sensor/ooa_gas_sampler.h"
#include "sensor/ooa_sensor_producer.h"
#include "services/sensor_manager.h"

class SensorProducerTestAccess {
public:
  static std::optional<GasSampler> &gas_sampler(SensorProducer &producer) { return producer._gas; }

  static void enqueue_gas(GasSampler &sampler, const GasSample &sample) {
    REQUIRE(RTOS::queue_send(sampler._samples, &sample));
  }

  // Host tasks are stepped synchronously. Supply the queue and mutex used by those steps.
  static GasSampler &attach_gas_worker(SensorProducer &producer) {
    auto &sampler = producer._gas.value();
    sampler._samples = RTOS::queue_create(3, sizeof(GasSample));
    REQUIRE(sampler._samples);
    sampler._ambient_mutex.emplace();
    return sampler;
  }
};

namespace {

class FakeCO2 final : public CO2Sensor {
public:
  bool init() override { return true; }
  TempHumData temp_hum_data() override { return {}; }
  bool read(CO2Data &out) override {
    out.co2 = ppm;
    return valid;
  }
  int ppm = 723;
  bool valid = true;
};

class FakePM final : public PMSensor {
public:
  bool init(bool) override { return true; }
  bool read(PMData &out) override {
    out = reading;
    return read_ok;
  }
  bool read_ok = true;
  TempHumData temp_hum_data() override { return {}; }
  PMData reading{.pm_25 = 12.5f};
};

class FakeTempHum final : public TempHumSensor {
public:
  bool init() override { return true; }
  bool read(TempHumData &out) override {
    out = reading;
    return true;
  }
  TempHumData reading{21.5f, 55.0f};
};

class FakeGas final : public TVOCNOxSensor {
public:
  bool init() override { return true; }
  bool start_conditioning() override { return conditioning_ok; }
  bool read(TVOCNOxData &out) override {
    ++reads;
    out.tvoc_raw = tvoc_raw;
    out.nox_raw = nox_raw;
    return read_ok;
  }
  void set_compensation(float temp, float rh) override { compensation = {temp, rh}; }
  TempHumData compensation{};
  int tvoc_raw = 12345;
  int nox_raw = 23456;
  unsigned reads = 0;
  bool read_ok = true;
  bool conditioning_ok = true;
};

TEST_CASE("Gas sampler allocates on start and releases its queue on startup failure",
          "[oneopenair][sensor_producer]") {
  class TrackingRtos final : public ClockedRtos {
  public:
    TrackingRtos() { RTOS::set_instance(this); }
    ~TrackingRtos() override { RTOS::set_instance(nullptr); }

    RtosQueueHandle queue_create_impl(uint32_t length, uint32_t item_size) override {
      ++attempts;
      return fail_queue ? nullptr : FreeRTOS::queue_create_impl(length, item_size);
    }

    void queue_delete_impl(RtosQueueHandle queue) override {
      if (queue) {
        ++releases;
      }
      FreeRTOS::queue_delete_impl(queue);
    }

    bool fail_queue = true;
    unsigned attempts = 0;
    unsigned releases = 0;
  } rtos;
  FakeGas gas;
  {
    GasSampler sampler(gas);
    CHECK(rtos.attempts == 0);
    CHECK_FALSE(sampler.start());
    CHECK(rtos.attempts == 1);
    CHECK(rtos.releases == 0);

    // The host RTOS can allocate the queue but has no valid RTOS mutex.
    rtos.fail_queue = false;
    CHECK_FALSE(sampler.start());
    CHECK_FALSE(sampler.start());
    CHECK(rtos.attempts == 3);
    CHECK(rtos.releases == 2);
    GasSample sample{};
    CHECK_FALSE(sampler.receive(sample, 0));
    CHECK(gas.reads == 0);
  }
  CHECK(rtos.releases == 2);
}

TEST_CASE_METHOD(EventQueueFixture, "Each sensor publishes its own reading when due",
                 "[oneopenair][sensor_producer]") {
  FakeCO2 co2;
  FakeTempHum temp_hum;
  Sensors sensors{};
  sensors.co2 = &co2;
  sensors.temp_hum = &temp_hum;
  SensorProducer sensor_producer(events, sensors);
  CHECK_FALSE(SensorProducerTestAccess::gas_sampler(sensor_producer).has_value());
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
  CHECK(reading.sensor_data.co2.co2 == 723); // The valid 4 s sample is still in the window.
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
  rtos.now_ms = 5000;
  CHECK(sensor_producer.sample_due() == 3000);
  CHECK_FALSE(RTOS::queue_receive(events, &reading, 0));
  co2.ppm = 725;
  rtos.now_ms = 8000;
  sensor_producer.sample_due();
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::CO2);
  CHECK(reading.sensor_data.co2.co2 == 724); // Both acquisitions are still in the average.
}

TEST_CASE_METHOD(EventQueueFixture,
                 "PM preserves unsupported fields and pressure has an independent deadline",
                 "[oneopenair][sensor_producer]") {
  FakePM pm;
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
  pm.reading = {.pm_01 = 0,
                .pm_25 = 20,
                .pm_10 = 30,
                .pm_01_sp = 1,
                .pm_25_sp = 2,
                .pm_10_sp = 3,
                .pm_03_pc = 4,
                .pm_05_pc = 5,
                .pm_01_pc = 6,
                .pm_25_pc = 7,
                .pm_5_pc = 8,
                .pm_10_pc = 9};
  rtos.now_ms = 6000;
  CHECK(sensor_producer.sample_due() == 2000);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::PM);
  const auto &data = reading.sensor_data.pm;
  CHECK(data.pm_25 == 15.0f);
  CHECK(data.pm_01 == 0.0f);
  CHECK(data.pm_10 == 30.0f);
  CHECK(data.pm_01_sp == 1.0f);
  CHECK(data.pm_25_sp == 2.0f);
  CHECK(data.pm_10_sp == 3.0f);
  CHECK(data.pm_03_pc == 4.0f);
  CHECK(data.pm_05_pc == 5.0f);
  CHECK(data.pm_01_pc == 6.0f);
  CHECK(data.pm_25_pc == 7.0f);
  CHECK(data.pm_5_pc == 8.0f);
  CHECK(data.pm_10_pc == 9.0f);
  REQUIRE(RTOS::queue_receive(events, &reading, 0));
  REQUIRE(reading.type == EventType::SensorDataReady);
  REQUIRE(reading.sensor_data.type == SensorType::Pressure);
  CHECK(reading.sensor_data.pressure.pressure == 1005.0f);
  CHECK_FALSE(RTOS::queue_receive(events, &reading, 0));
}

TEST_CASE_METHOD(EventQueueFixture, "PM keeps six valid readings per field through gaps",
                 "[oneopenair][sensor_producer]") {
  FakePM pm;
  Sensors sensors{};
  sensors.pms_a = &pm;
  SensorProducer producer(events, sensors);
  producer.begin_sampling();
  auto poll = [&](uint64_t now, float fine, float coarse) {
    rtos.now_ms = now;
    pm.reading = {.pm_25 = fine, .pm_10 = coarse};
    producer.sample_due();
    Event event{};
    REQUIRE(RTOS::queue_receive(events, &event, 0));
    REQUIRE(event.sensor_data.type == SensorType::PM);
    return event.sensor_data.pm;
  };

  for (unsigned tick = 1; tick <= 7; ++tick) {
    const float coarse = tick == 1 ? 10.0f : std::numeric_limits<float>::infinity();
    const auto avg = poll(tick * 2000, tick * 2, coarse);
    CHECK(avg.pm_25 == (tick < 7 ? tick + 1 : 9));
    CHECK(avg.pm_10 == 10);
  }
  pm.read_ok = false;
  CHECK(poll(16000, 100, 200).pm_25 == 9);
  pm.read_ok = true;
  CHECK(poll(42000, MeasuresInvalid::PM, 30).pm_10 == 20);
  pm.read_ok = false;
  CHECK(poll(62000, 0, 0).pm_10 == 30);
  const auto avg = poll(102000, 0, 0);
  CHECK_FALSE(avg.is_pm_25_valid());
  CHECK_FALSE(avg.is_pm_10_valid());
}

TEST_CASE_METHOD(EventQueueFixture,
                 "Gas conditions and learns while the producer samples other sensors",
                 "[oneopenair][sensor_producer]") {
  FakeGas gas;
  FakeTempHum temp_hum;
  Sensors sensors{};
  sensors.temp_hum = &temp_hum;
  sensors.tvoc_nox = &gas;
  SensorProducer producer(events, sensors);
  auto &sampler = SensorProducerTestAccess::attach_gas_worker(producer);
  Event event{};
  GasSample sample{};

  REQUIRE(sampler.begin_sampling());
  producer.begin_sampling();
  rtos.now_ms = 6000;
  CHECK(producer.sample_due() == 1000);
  REQUIRE(RTOS::queue_receive(events, &event, 0));
  CHECK(event.sensor_data.type == SensorType::TempHum);
  CHECK_FALSE(gas.compensation.is_valid());
  rtos.now_ms = 9999;
  CHECK(sampler.sample_due() == 1);
  CHECK(gas.reads == 0);
  CHECK_FALSE(sampler.receive(sample, 0));

  // Delay NOx by one valid sample so the indices exit blackout separately.
  for (unsigned tick = 0; tick < 46; ++tick) {
    gas.nox_raw = tick == 0 ? MeasuresInvalid::NOX : 23456;
    rtos.now_ms = 10000 + tick * 1000;
    REQUIRE(sampler.sample_due() == 1000);
    REQUIRE(gas.reads == tick + 1);
    REQUIRE(sampler.receive(sample, 0));
    CHECK(sample.sampled_at_ms == rtos.now_ms);
    CHECK(sample.data.tvoc_raw == gas.tvoc_raw);
    CHECK(sample.data.nox_raw == gas.nox_raw);
    CHECK_FALSE(sample.data.is_tvoc_index_valid());
    CHECK_FALSE(sample.data.is_nox_index_valid());
  }
  CHECK(gas.compensation.temperature == 21.5f);
  CHECK(gas.compensation.humidity == 55.0f);
  rtos.now_ms = 56000;
  sampler.sample_due();
  REQUIRE(sampler.receive(sample, 0));
  CHECK(sample.sampled_at_ms == 56000);
  CHECK(sample.data.tvoc_raw == gas.tvoc_raw);
  CHECK(sample.data.nox_raw == gas.nox_raw);
  CHECK(sample.data.tvoc_index > 0);
  CHECK_FALSE(sample.data.is_nox_index_valid());
  rtos.now_ms = 57000;
  sampler.sample_due();
  REQUIRE(sampler.receive(sample, 0));
  CHECK(sample.data.tvoc_index > 0);
  CHECK(sample.data.nox_index > 0);
  CHECK_FALSE(RTOS::queue_receive(events, &event, 0));
}

TEST_CASE_METHOD(EventQueueFixture,
                 "Producer averages queued gas attempts once per publication interval",
                 "[oneopenair][sensor_producer]") {
  FakeGas gas;
  Sensors sensors{};
  sensors.tvoc_nox = &gas;
  SensorProducer producer(events, sensors);
  auto &sampler = SensorProducerTestAccess::attach_gas_worker(producer);
  producer.begin_sampling();
  REQUIRE(sampler.begin_sampling());
  Event event{};
  for (rtos.now_ms = 10000; rtos.now_ms <= 56000; rtos.now_ms += 1000) {
    gas.read_ok = rtos.now_ms != 10000;
    sampler.sample_due();
    producer.process_next_sample();
    REQUIRE(RTOS::queue_receive(events, &event, 0));
    REQUIRE(event.sensor_data.type == SensorType::Gas);
    const auto &data = event.sensor_data.gas;
    CHECK(data.tvoc_raw == (gas.read_ok ? gas.tvoc_raw : MeasuresInvalid::TVOC));
    CHECK(data.nox_raw == (gas.read_ok ? gas.nox_raw : MeasuresInvalid::NOX));
    CHECK_FALSE(data.is_tvoc_index_valid());
    CHECK_FALSE(data.is_nox_index_valid());
  }
  sampler.sample_due(); // 57 s: the first sample with valid indices stays queued.
  const auto reads = gas.reads;
  rtos.now_ms = 60250; // The 58 s and 59 s deadlines were missed.
  gas.tvoc_raw = 15400;
  gas.nox_raw = MeasuresInvalid::NOX;
  REQUIRE(sampler.sample_due() == 750);
  REQUIRE(sampler.sample_due() == 750);
  CHECK(gas.reads == reads + 1);
  rtos.now_ms = 61000;
  gas.read_ok = false;
  sampler.sample_due();

  producer.process_next_sample();
  REQUIRE(RTOS::queue_receive(events, &event, 0));
  REQUIRE(event.type == EventType::SensorDataReady);
  REQUIRE(event.sensor_data.type == SensorType::Gas);
  // Three queued attempts contribute to a single publication on the 61 s poll.
  CHECK(event.sensor_data.gas.tvoc_raw == 12600); // Mean of eleven 12345s and one 15400.
  CHECK(event.sensor_data.gas.tvoc_index > 0);
  CHECK(event.sensor_data.gas.nox_raw == 23456);
  CHECK(event.sensor_data.gas.nox_index > 0);
  CHECK(producer.sample_due() == 1000);
  CHECK_FALSE(RTOS::queue_receive(events, &event, 0));
  GasSample pending{};
  CHECK_FALSE(sampler.receive(pending, 0));
}

TEST_CASE_METHOD(
    EventQueueFixture,
    "Delayed gas samples expire by acquisition time even after the gas task goes silent",
    "[oneopenair][sensor_producer]") {
  FakeGas gas;
  Sensors sensors{};
  sensors.tvoc_nox = &gas;
  SensorProducer producer(events, sensors);
  auto &sampler = SensorProducerTestAccess::attach_gas_worker(producer);
  producer.begin_sampling();
  auto receive_gas = [&] {
    Event event{};
    REQUIRE(RTOS::queue_receive(events, &event, 0));
    REQUIRE(event.sensor_data.type == SensorType::Gas);
    return event.sensor_data.gas;
  };

  rtos.now_ms = 70000;
  SensorProducerTestAccess::enqueue_gas(sampler, {10000, {.tvoc_raw = 9000}}); // Exactly 60 s old.
  SensorProducerTestAccess::enqueue_gas(sampler,
                                        {10500, {.tvoc_index = 8, .tvoc_raw = 100, .nox_raw = 50}});
  SensorProducerTestAccess::enqueue_gas(
      sampler, {69000, {.tvoc_index = 13, .tvoc_raw = 300, .nox_index = 1}});
  producer.sample_due();
  auto data = receive_gas();
  CHECK(data.tvoc_raw == 200);
  CHECK(data.tvoc_index == 11); // Mean of 8 and 13.
  CHECK(data.nox_raw == 50);
  CHECK(data.nox_index == 1);

  rtos.now_ms = 70500; // One sample expires between publication deadlines.
  CHECK(producer.sample_due() == 500);
  Event event{};
  CHECK_FALSE(RTOS::queue_receive(events, &event, 0));
  rtos.now_ms = 71000;
  producer.sample_due();
  data = receive_gas();
  CHECK(data.tvoc_raw == 300);
  CHECK(data.tvoc_index == 13);
  CHECK_FALSE(data.is_nox_raw_valid());
  CHECK(data.nox_index == 1);

  rtos.now_ms = 129000;
  producer.sample_due();
  data = receive_gas();
  CHECK_FALSE(data.is_tvoc_raw_valid());
  CHECK_FALSE(data.is_tvoc_index_valid());
  CHECK_FALSE(data.is_nox_raw_valid());
  CHECK_FALSE(data.is_nox_index_valid());

  rtos.now_ms = 130000;
  SensorProducerTestAccess::enqueue_gas(sampler, {rtos.now_ms, {.tvoc_raw = 500}});
  producer.sample_due();
  CHECK(receive_gas().tvoc_raw == 500);
}

TEST_CASE_METHOD(EventQueueFixture,
                 "CO2 averages exclude failures and age out at the 60 second boundary",
                 "[oneopenair][sensor_producer]") {
  FakeCO2 co2;
  Sensors sensors{};
  sensors.co2 = &co2;
  SensorProducer producer(events, sensors);
  producer.begin_sampling();
  auto read = [&](uint64_t now, int ppm, bool ok) {
    rtos.now_ms = now;
    co2.ppm = ppm;
    co2.valid = ok;
    producer.sample_due();
    Event event{};
    REQUIRE(RTOS::queue_receive(events, &event, 0));
    REQUIRE(event.sensor_data.type == SensorType::CO2);
    return event.sensor_data.co2.co2;
  };
  SECTION("CO2 publishes the nearest integer ppm") {
    CHECK(read(4000, 500, true) == 500);
    CHECK(read(8000, 501, true) == 501);  // 500.5 ppm
    CHECK(read(12000, 500, true) == 500); // 500 + 1/3 ppm
  }
  SECTION("Failures and out-of-range values leave valid samples intact") {
    CHECK(read(4000, 600, true) == 600);
    CHECK(read(8000, 800, true) == 700);
    CHECK(read(12000, 0, false) == 700);
    CHECK(read(16000, 11000, true) == 700);
    CHECK(read(64000, 0, false) == 800);
    CHECK(read(68000, 0, false) == MeasuresInvalid::CO2);
    CHECK(read(72000, 501, true) == 501);
  }
  SECTION("A late poll still limits the average to the three latest valid samples") {
    CHECK(read(7900, 400, true) == 400);
    CHECK(read(8000, 600, true) == 500);
    CHECK(read(12000, 800, true) == 600);
    CHECK(read(16000, 1000, true) == 800);
    rtos.now_ms = 19900;
    producer.sample_due();
    Event event{};
    CHECK_FALSE(RTOS::queue_receive(events, &event, 0));
  }
}

TEST_CASE_METHOD(EventQueueFixture,
                 "Temperature humidity pressure and altitude have independent counts",
                 "[oneopenair][sensor_producer]") {
  class FakePressure final : public PressureSensor {
  public:
    bool init() override { return true; }
    bool read(PressureData &out) override {
      out = reading;
      return true;
    }
    TempHumData temp_hum_data() override { return {}; }
    PressureData reading{};
  } pressure;
  FakeTempHum temp_hum;
  Sensors sensors{};
  sensors.temp_hum = &temp_hum;
  sensors.pressure = &pressure;
  RTOS::queue_delete(events);
  events = RTOS::queue_create(2, sizeof(Event));
  SensorProducer producer(events, sensors);
  producer.begin_sampling();
  auto check = [&](uint64_t now, TempHumData th, PressureData p, TempHumData th_avg,
                   PressureData p_avg) {
    temp_hum.reading = th;
    pressure.reading = p;
    rtos.now_ms = now;
    producer.sample_due();
    Event event{};
    REQUIRE(RTOS::queue_receive(events, &event, 0));
    REQUIRE(event.sensor_data.type == SensorType::TempHum);
    CHECK(event.sensor_data.temp_hum.temperature == th_avg.temperature);
    CHECK(event.sensor_data.temp_hum.humidity == th_avg.humidity);
    REQUIRE(RTOS::queue_receive(events, &event, 0));
    REQUIRE(event.sensor_data.type == SensorType::Pressure);
    CHECK(event.sensor_data.pressure.pressure == p_avg.pressure);
    CHECK(event.sensor_data.pressure.altitude == p_avg.altitude);
  };
  check(6000, {-4, 0}, {990, -10}, {-4, 0}, {990, -10});
  check(12000, {8, 120}, {1010, -700}, {2, 0}, {1000, -10});
  check(18000, {.humidity = 40}, {.altitude = 30}, {2, 20}, {1000, 10});
  check(24000, {20, 60}, {1030, 50}, {14, 50}, {1020, 40});
}

TEST_CASE_METHOD(EventQueueFixture, "Failed gas conditioning leaves other sensor deadlines active",
                 "[oneopenair][sensor_producer]") {
  FakeGas gas;
  gas.conditioning_ok = false;
  FakeCO2 co2;
  Sensors sensors{};
  sensors.co2 = &co2;
  sensors.tvoc_nox = &gas;
  SensorProducer producer(events, sensors);
  auto &sampler = SensorProducerTestAccess::attach_gas_worker(producer);
  REQUIRE_FALSE(sampler.begin_sampling());
  producer.begin_sampling();
  rtos.now_ms = 4000;
  producer.process_next_sample();
  Event event{};
  REQUIRE(RTOS::queue_receive(events, &event, 0));
  CHECK(event.sensor_data.type == SensorType::CO2);
  CHECK(gas.reads == 0);
}

} // namespace

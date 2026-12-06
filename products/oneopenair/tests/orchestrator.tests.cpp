#include <catch2/catch_test_macros.hpp>

#include "events.h"
#include "orchestrator.h"
#include "periodic_timer.h"
#include "sensor_producer.h"

namespace {

class RecordingConsumer final : public MeasurementConsumer {
public:
  void consume(const MeasuresBasic &measures) override {
    last = measures;
    ++deliveries;
  }

  MeasuresBasic last{};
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

TEST_CASE_METHOD(EventQueueFixture, "OneOpenAir delivers the startup sample once through the queue",
                 "[oneopenair]") {
  REQUIRE(events != nullptr);
  SensorProducer sensor_producer(events);
  RecordingConsumer consumer;
  Orchestrator orchestrator(events, {sensor_producer, consumer, watchdog});

  REQUIRE(orchestrator.start());
  REQUIRE(consumer.deliveries == 0);
  REQUIRE(orchestrator.process_next_event());
  REQUIRE(consumer.deliveries == 1);
  CHECK(consumer.last.co2.co2 == 500);
  CHECK_FALSE(consumer.last.temp_hum_a.is_temp_valid());
  CHECK_FALSE(consumer.last.temp_hum_a.is_hum_valid());
  CHECK_FALSE(consumer.last.pm_a.is_pm_25_valid());
  CHECK_FALSE(consumer.last.tvoc_nox.is_tvoc_index_valid());
  CHECK_FALSE(consumer.last.tvoc_nox.is_nox_index_valid());

  CHECK_FALSE(orchestrator.process_next_event());
  CHECK(consumer.deliveries == 1);
}

TEST_CASE_METHOD(EventQueueFixture,
                 "OneOpenAir reports a full queue and preserves the pending sample",
                 "[oneopenair]") {
  REQUIRE(events != nullptr);
  Event pending{EventType::SensorDataReady, {}};
  pending.measures.co2.co2 = 700;
  REQUIRE(RTOS::queue_send(events, &pending));
  SensorProducer sensor_producer(events);
  RecordingConsumer consumer;
  Orchestrator orchestrator(events, {sensor_producer, consumer, watchdog});

  CHECK_FALSE(orchestrator.start());
  REQUIRE(orchestrator.process_next_event());
  CHECK(consumer.last.co2.co2 == 700);
  CHECK_FALSE(orchestrator.process_next_event());
  CHECK(consumer.deliveries == 1);
}

TEST_CASE_METHOD(EventQueueFixture, "OneOpenAir wakes for the watchdog on an idle queue",
                 "[oneopenair]") {
  unsigned feeds = 0;
  PeriodicTimer timer([&feeds] { ++feeds; });
  SensorProducer sensor_producer(events);
  RecordingConsumer consumer;
  Orchestrator orchestrator(events, {sensor_producer, consumer, timer});
  REQUIRE(timer.start(100, rtos.now_ms));
  REQUIRE(orchestrator.start());
  rtos.now_ms = 40;

  REQUIRE(orchestrator.process_next_event());
  CHECK(rtos.last_timeout_ms == 60);
  CHECK(feeds == 0);
  CHECK_FALSE(orchestrator.process_next_event());
  CHECK(rtos.last_timeout_ms == 60);
  CHECK(feeds == 1);

  rtos.now_ms = 200;
  REQUIRE(sensor_producer.request_measurement());
  REQUIRE(orchestrator.process_next_event());
  CHECK(rtos.last_timeout_ms == 0);
  CHECK(feeds == 2);
}

} // namespace

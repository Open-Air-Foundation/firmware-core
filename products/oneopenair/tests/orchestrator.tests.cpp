#include <catch2/catch_test_macros.hpp>

#include "events.h"
#include "orchestrator.h"
#include "sensor_producer.h"

namespace {

using namespace oneopenair;

class RecordingConsumer final : public MeasurementConsumer {
public:
  void consume(const MeasuresBasic &measures) override {
    last = measures;
    ++deliveries;
  }

  MeasuresBasic last{};
  unsigned deliveries = 0;
};

struct EventQueueFixture {
  FreeRTOS rtos;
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
  SensorProducer producer(events);
  RecordingConsumer consumer;
  Orchestrator orchestrator(events, producer, consumer);

  REQUIRE(orchestrator.start());
  REQUIRE(consumer.deliveries == 0);
  REQUIRE(orchestrator.process_next_event(0));
  REQUIRE(consumer.deliveries == 1);
  CHECK(consumer.last.co2.co2 == 500);
  CHECK_FALSE(consumer.last.temp_hum_a.is_temp_valid());
  CHECK_FALSE(consumer.last.temp_hum_a.is_hum_valid());
  CHECK_FALSE(consumer.last.pm_a.is_pm_25_valid());
  CHECK_FALSE(consumer.last.tvoc_nox.is_tvoc_index_valid());
  CHECK_FALSE(consumer.last.tvoc_nox.is_nox_index_valid());

  CHECK_FALSE(orchestrator.process_next_event(0));
  CHECK(consumer.deliveries == 1);
}

TEST_CASE_METHOD(EventQueueFixture,
                 "OneOpenAir reports a full queue and preserves the pending sample",
                 "[oneopenair]") {
  REQUIRE(events != nullptr);
  Event pending{EventType::SensorDataReady, {}};
  pending.measures.co2.co2 = 700;
  REQUIRE(RTOS::queue_send(events, &pending));
  SensorProducer producer(events);
  RecordingConsumer consumer;
  Orchestrator orchestrator(events, producer, consumer);

  CHECK_FALSE(orchestrator.start());
  REQUIRE(orchestrator.process_next_event(0));
  CHECK(consumer.last.co2.co2 == 700);
  CHECK_FALSE(orchestrator.process_next_event(0));
  CHECK(consumer.deliveries == 1);
}

} // namespace

/**
 * AirGradient OneOpenAir — Orchestrator tests
 *
 * Checks event delivery and watchdog timing while the event queue is busy or idle.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include "ooa_event_queue_fixture.h"
#include "led/ooa_led_service.h"
#include "ooa_orchestrator.h"
#include "periodic_timer.h"
#include "ooa_sensor_producer.h"
#include "services/sensor_manager.h"
#include "touch/ooa_touch_service.h"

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

TEST_CASE_METHOD(EventQueueFixture, "OneOpenAir wakes for the watchdog on an idle queue",
                 "[oneopenair][orchestrator]") {
  unsigned feeds = 0;
  PeriodicTimer timer([&feeds] { ++feeds; });
  Sensors sensors{};
  SensorProducer sensor_producer(events, sensors);
  RecordingConsumer consumer;
  LedService led_service;
  const gpio::Operations gpio_ops{};
  TouchService touch_service(gpio::Hal{gpio_ops});
  Orchestrator orchestrator(events, {sensor_producer, touch_service, consumer, led_service, timer});
  REQUIRE(timer.start(100, rtos.now_ms));
  const Event event{.type = EventType::SensorDataReady,
                    .sensor_data = {.type = SensorType::Pressure, .pressure = {1001.0f}}};
  REQUIRE(RTOS::queue_send(events, &event));
  rtos.now_ms = 40;

  REQUIRE(orchestrator.process_next_event());
  CHECK(rtos.last_timeout_ms == 60);
  REQUIRE(consumer.last.type == SensorType::Pressure);
  CHECK(consumer.last.pressure.pressure == 1001.0f);
  CHECK(consumer.deliveries == 1);
  CHECK(feeds == 0);
  CHECK_FALSE(orchestrator.process_next_event());
  CHECK(rtos.last_timeout_ms == 60);
  CHECK(feeds == 1);

  rtos.now_ms = 200;
  REQUIRE(RTOS::queue_send(events, &event));
  REQUIRE(orchestrator.process_next_event());
  CHECK(rtos.last_timeout_ms == 0);
  CHECK(feeds == 2);
  CHECK(consumer.deliveries == 2);

  const Event touch{.type = EventType::TouchChanged, .touch = {TouchPad::Select, true}};
  REQUIRE(RTOS::queue_send(events, &touch));
  rtos.now_ms = 300;
  REQUIRE(orchestrator.process_next_event());
  CHECK(feeds == 3);
  CHECK(consumer.deliveries == 2);
}

} // namespace

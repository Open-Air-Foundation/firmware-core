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
#include "display/ooa_display_service.h"
#include "led/ooa_led_service.h"
#include "ooa_orchestrator.h"
#include "ooa_settings.h"
#include "fake_config_store.h"
#include "periodic_timer.h"
#include "sensor/ooa_sensor_producer.h"
#include "services/sensor_manager.h"
#include "touch/ooa_touch_service.h"

namespace {

TEST_CASE_METHOD(EventQueueFixture,
                 "OneOpenAir handles sensor and touch events and feeds the watchdog when due",
                 "[oneopenair][orchestrator]") {
  unsigned feeds = 0;
  PeriodicTimer timer([&feeds] { ++feeds; });
  Sensors sensors{};
  SensorProducer sensor_producer(events, sensors);
  LedService led_service;
  const gpio::Operations gpio_ops{};
  TouchService touch_service(gpio::Hal{gpio_ops});
  DisplayService display_service;
  FakeConfigStore store;
  Settings settings(store);
  Orchestrator orchestrator(
      events, {sensor_producer, touch_service, led_service, display_service, timer}, settings);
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

  const Event touch{.type = EventType::TouchChanged,
                    .touch = {TouchPad::Select, TouchAction::Pressed}};
  REQUIRE(RTOS::queue_send(events, &touch));
  rtos.now_ms = 300;
  REQUIRE(orchestrator.process_next_event());
  CHECK(feeds == 3);
}

} // namespace

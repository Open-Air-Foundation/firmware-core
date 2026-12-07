/**
 * AirGradient OneOpenAir — LED service tests
 *
 * Verifies notification handling, indication colors, and unavailable hardware.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include <optional>

#include "led/ooa_led_service.h"
#include "ooa_recording_led_bar.h"

// Native RTOS tests supply a task handle and step the worker synchronously.
class LedServiceTestAccess {
public:
  static void attach_worker(LedService &leds, RtosTaskHandle task) { leds._task = task; }
  static void process_next_indication(LedService &leds) { leds.process_next_indication(); }
};

namespace {

class NotificationRtos : public FreeRTOS {
public:
  NotificationRtos() { RTOS::set_instance(this); }
  ~NotificationRtos() override { RTOS::set_instance(nullptr); }

  void task_notify_send_impl(RtosTaskHandle task, uint32_t value) override {
    recipient = task;
    pending = value;
  }

  bool task_notify_wait_impl(uint32_t *value, uint32_t timeout_ms) override {
    last_wait_ms = timeout_ms;
    if (!pending) {
      return false;
    }
    *value = *pending;
    pending.reset();
    return true;
  }

  RtosTaskHandle recipient = nullptr;
  std::optional<uint32_t> pending;
  uint32_t last_wait_ms = 0;
};

TEST_CASE("LED worker shows solid green when Wi-Fi connected is requested",
          "[oneopenair][led_service]") {
  NotificationRtos rtos;
  RecordingLedBar bar;
  LedService leds;
  REQUIRE(leds.init(bar));
  LedServiceTestAccess::attach_worker(leds, &leds);
  LedServiceTestAccess::process_next_indication(leds);
  CHECK(rtos.last_wait_ms == UINT32_MAX);
  CHECK(bar.writes == 0);

  leds.show(LedIndication::WifiConnected);
  CHECK(rtos.recipient == &leds);
  CHECK(rtos.pending == static_cast<uint32_t>(LedIndication::WifiConnected));
  CHECK(bar.writes == 0);
  LedServiceTestAccess::process_next_indication(leds);
  REQUIRE(bar.writes == 1);
  CHECK(bar.last.r == 0);
  CHECK(bar.last.g == 255);
  CHECK(bar.last.b == 0);
}

TEST_CASE("LED worker accepts another indication after a failed fill",
          "[oneopenair][led_service]") {
  NotificationRtos rtos;
  RecordingLedBar bar;
  LedService leds;
  REQUIRE(leds.init(bar));
  LedServiceTestAccess::attach_worker(leds, &leds);
  bar.fail_on_write = 1;
  leds.show(LedIndication::WifiConnected);
  LedServiceTestAccess::process_next_indication(leds);
  REQUIRE(bar.writes == 1);

  leds.show(LedIndication::WifiConnected);
  LedServiceTestAccess::process_next_indication(leds);
  REQUIRE(bar.writes == 2);
  CHECK(bar.last.r == 0);
  CHECK(bar.last.g == 255);
  CHECK(bar.last.b == 0);
}

TEST_CASE("An LED indication is ignored when the worker is unavailable",
          "[oneopenair][led_service]") {
  NotificationRtos rtos;
  RecordingLedBar bar;
  LedService leds;
  SECTION("absent bar") { CHECK(leds.start()); }
  SECTION("failed driver initialization") {
    bar.init_ok = false;
    REQUIRE_FALSE(leds.init(bar));
    CHECK(leds.start());
  }
  SECTION("task creation fails") {
    REQUIRE(leds.init(bar));
    CHECK_FALSE(leds.start()); // The native task creation stub returns false.
  }
  leds.show(LedIndication::WifiConnected);
  CHECK_FALSE(rtos.pending.has_value());
  CHECK(bar.writes == 0);
}

} // namespace

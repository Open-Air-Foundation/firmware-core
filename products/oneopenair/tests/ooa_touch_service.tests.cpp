/**
 * AirGradient OneOpenAir — Touch service tests
 *
 * Checks touch actions, interrupt acknowledgement, and recovery with a simulated controller.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include "ooa_event_queue_fixture.h"
#include "touch/ooa_touch_service.h"

class TouchServiceTestAccess {
public:
  static bool read_touch(TouchService &touch_service, RtosQueueHandle events) {
    return touch_service.read_touch(events);
  }
  static bool publish_long_presses(TouchService &touch_service, RtosQueueHandle events) {
    return touch_service.publish_long_presses(events);
  }
  static uint32_t ms_to_next_long_press(const TouchService &touch_service) {
    return touch_service.ms_to_next_long_press();
  }
};

namespace {
class FakeTouch final : public CapTouchSensor {
public:
  bool init() override { return available; }
  bool read(TouchData &data) override {
    data = latched;
    return read_ok;
  }
  bool clear_interrupt() override {
    ++acks;
    if (ack_ok) {
      latched = settled;
    }
    return ack_ok;
  }

  TouchData latched{};
  TouchData settled{};
  bool available = true;
  bool read_ok = true;
  bool ack_ok = true;
  unsigned acks = 0;
};

struct TouchFixture : EventQueueFixture {
  static bool configure(void *, int pin, gpio::Mode mode, gpio::PullMode pull,
                        gpio::InterruptType edge, int) {
    return pin == 25 && mode == gpio::Mode::Input && pull == gpio::PullMode::PullUp &&
           edge == gpio::InterruptType::FallingEdge;
  }
  static constexpr gpio::Operations operations{.configure = configure};
  // Deliberately use a different pad order to exercise board-supplied mapping.
  static constexpr TouchService::PadMap pads{TouchPad::Right, TouchPad::Left, TouchPad::Select};
  FakeTouch sensor;
  TouchService touch_service{gpio::Hal{operations}};

  bool sample() { return TouchServiceTestAccess::read_touch(touch_service, events); }
  void expect(TouchPad pad, TouchAction action) {
    Event event{};
    REQUIRE(RTOS::queue_receive(events, &event, 0));
    REQUIRE(event.type == EventType::TouchChanged);
    CHECK(event.touch.pad == pad);
    CHECK(event.touch.action == action);
  }
};

TEST_CASE_METHOD(TouchFixture, "Touch publishes mapped presses and releases and filters noise",
                 "[oneopenair][touch]") {
  REQUIRE(touch_service.init(sensor, 25, pads));
  sensor.latched = sensor.settled = {TouchChannel::CH2 | TouchChannel::CH3, TouchChannel::CH3};
  REQUIRE(sample());
  expect(TouchPad::Left, TouchAction::Pressed);
  REQUIRE(sample());
  // Noise on a held pad does not release it.
  sensor.latched = sensor.settled = {0, TouchChannel::CH2};
  REQUIRE(sample());
  Event event{};
  CHECK_FALSE(RTOS::queue_receive(events, &event, 0));
  sensor.latched = sensor.settled = {};
  REQUIRE(sample());
  expect(TouchPad::Left, TouchAction::ShortPress);
}

TEST_CASE_METHOD(TouchFixture, "A release after the long-press time is a long press",
                 "[oneopenair][touch]") {
  REQUIRE(touch_service.init(sensor, 25, pads));
  rtos.now_ms = 1000;
  sensor.latched = sensor.settled = {TouchChannel::CH3, 0};
  REQUIRE(sample());
  expect(TouchPad::Select, TouchAction::Pressed);
  rtos.now_ms += TouchService::LONG_PRESS_MS - 1;
  sensor.latched = sensor.settled = {};
  REQUIRE(sample());
  expect(TouchPad::Select, TouchAction::ShortPress);

  sensor.latched = sensor.settled = {TouchChannel::CH3, 0};
  REQUIRE(sample());
  expect(TouchPad::Select, TouchAction::Pressed);
  rtos.now_ms += TouchService::LONG_PRESS_MS;
  sensor.latched = sensor.settled = {};
  REQUIRE(sample());
  expect(TouchPad::Select, TouchAction::LongPress);
}

TEST_CASE_METHOD(TouchFixture, "A held pad reports its long press once, while still held",
                 "[oneopenair][touch]") {
  REQUIRE(touch_service.init(sensor, 25, pads));
  rtos.now_ms = 1000;
  CHECK(TouchServiceTestAccess::ms_to_next_long_press(touch_service) == UINT32_MAX);
  sensor.latched = sensor.settled = {TouchChannel::CH3, 0};
  REQUIRE(sample());
  expect(TouchPad::Select, TouchAction::Pressed);
  CHECK(TouchServiceTestAccess::ms_to_next_long_press(touch_service) ==
        TouchService::LONG_PRESS_MS);

  rtos.now_ms += TouchService::LONG_PRESS_MS - 1;
  REQUIRE(TouchServiceTestAccess::publish_long_presses(touch_service, events));
  Event event{};
  CHECK_FALSE(RTOS::queue_receive(events, &event, 0));
  CHECK(TouchServiceTestAccess::ms_to_next_long_press(touch_service) == 1);

  rtos.now_ms += 1;
  REQUIRE(TouchServiceTestAccess::publish_long_presses(touch_service, events));
  expect(TouchPad::Select, TouchAction::LongPress);
  CHECK(TouchServiceTestAccess::ms_to_next_long_press(touch_service) == UINT32_MAX);
  rtos.now_ms += 5000;
  REQUIRE(TouchServiceTestAccess::publish_long_presses(touch_service, events));
  CHECK_FALSE(RTOS::queue_receive(events, &event, 0));

  // The release after a reported long press sends nothing; the next touch is new.
  sensor.latched = sensor.settled = {};
  REQUIRE(sample());
  CHECK_FALSE(RTOS::queue_receive(events, &event, 0));
  sensor.latched = sensor.settled = {TouchChannel::CH3, 0};
  REQUIRE(sample());
  expect(TouchPad::Select, TouchAction::Pressed);
  sensor.latched = sensor.settled = {};
  REQUIRE(sample());
  expect(TouchPad::Select, TouchAction::ShortPress);
}

TEST_CASE_METHOD(TouchFixture, "A quick tap survives a full queue and acknowledgement failure",
                 "[oneopenair][touch]") {
  REQUIRE(touch_service.init(sensor, 25, pads));
  sensor.latched.touched = TouchChannel::CH1;
  sensor.ack_ok = false;
  CHECK_FALSE(sample());
  CHECK(sensor.acks == 1);
  sensor.ack_ok = true;
  // The press is still in the one-slot application queue when the release is observed.
  CHECK_FALSE(sample());
  expect(TouchPad::Right, TouchAction::Pressed);
  REQUIRE(sample());
  expect(TouchPad::Right, TouchAction::ShortPress);
}

TEST_CASE_METHOD(TouchFixture, "Touch retries unread or partially published channels",
                 "[oneopenair][touch]") {
  REQUIRE(touch_service.init(sensor, 25, pads));
  sensor.latched = sensor.settled = {TouchChannel::CH1 | TouchChannel::CH3, 0};
  sensor.read_ok = false;
  CHECK_FALSE(sample());
  CHECK(sensor.acks == 0);
  sensor.read_ok = true;
  CHECK_FALSE(sample());
  expect(TouchPad::Right, TouchAction::Pressed);
  CHECK(sensor.acks == 0);
  REQUIRE(sample());
  expect(TouchPad::Select, TouchAction::Pressed);
  CHECK(sensor.acks == 1);
}

TEST_CASE_METHOD(TouchFixture, "Missing touch hardware leaves the touch service inactive",
                 "[oneopenair][touch]") {
  sensor.available = false;
  CHECK_FALSE(touch_service.init(sensor, 25, pads));
  CHECK(touch_service.start(events));
  CHECK(sensor.acks == 0);
}

TEST_CASE_METHOD(TouchFixture, "Touch releases its interrupt handler if the worker cannot start",
                 "[oneopenair][touch]") {
  struct InterruptLine {
    unsigned attachments = 0;
    bool registered = false;
    bool enabled = false;
    static bool attach(void *ctx, int, gpio::InterruptHandler, void *) {
      auto &line = *static_cast<InterruptLine *>(ctx);
      ++line.attachments;
      line.registered = true;
      return true;
    }
    static bool detach(void *ctx, int) {
      static_cast<InterruptLine *>(ctx)->registered = false;
      return true;
    }
    static bool enable(void *ctx, int) {
      static_cast<InterruptLine *>(ctx)->enabled = true;
      return true;
    }
    static bool disable(void *ctx, int) {
      static_cast<InterruptLine *>(ctx)->enabled = false;
      return true;
    }
  } line;
  const gpio::Operations ops{.configure = configure,
                             .add_interrupt_handler = InterruptLine::attach,
                             .remove_interrupt_handler = InterruptLine::detach,
                             .enable_interrupt = InterruptLine::enable,
                             .disable_interrupt = InterruptLine::disable};
  TouchService touch{gpio::Hal{ops, &line}};
  REQUIRE(touch.init(sensor, 25, pads));
  REQUIRE_FALSE(touch.start(events)); // Native RTOS task creation returns false.
  CHECK(line.attachments == 1);
  CHECK_FALSE(line.registered);
  CHECK_FALSE(line.enabled);
}
} // namespace

/**
 * AirGradient OneOpenAir — Touch service
 *
 * Publishes pad presses, short presses and long presses from a board-supplied
 * touch sensor.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_TOUCH_SERVICE_H
#define OOA_TOUCH_SERVICE_H

#include <array>

#include "airgradient_gpio.h"
#include "cap_touch_sensor.h"
#include "ooa_types.h"
#include "rtos.h"

class TouchService {
public:
  using PadMap = std::array<TouchPad, 3>; // Touch channels 1, 2, 3 in order.
  // A pad held this long is a long press, reported while it is still held.
  static constexpr uint64_t LONG_PRESS_MS = 1000;

  explicit TouchService(const gpio::Hal &gpio) : _gpio(gpio) {}
  ~TouchService();
  bool init(CapTouchSensor &sensor, int interrupt_pin, const PadMap &pads);
  bool start(RtosQueueHandle events);
  void stop();

private:
#ifdef TEST_HOST
  friend class TouchServiceTestAccess;
#endif
  enum class Signal : uint8_t { Interrupt, Stop };
  static void interrupt_handler(void *arg);
  static void task_entry(void *arg);
  void run();
  bool read_touch(RtosQueueHandle events);
  bool publish_changes(RtosQueueHandle events, const TouchData &data);
  bool publish_long_presses(RtosQueueHandle events);
  uint32_t ms_to_next_long_press() const;

  gpio::Hal _gpio;
  CapTouchSensor *_sensor = nullptr;
  int _interrupt_pin = gpio::INVALID_PIN;
  PadMap _pads{};
  uint8_t _reported = 0;
  std::array<uint64_t, 3> _pressed_ms{}; // when each reported press was published
  uint8_t _long_reported = 0;            // held pads whose long press was published
  RtosQueueHandle _events = nullptr;
  RtosQueueHandle _signals = nullptr;
  RtosTaskHandle _task = nullptr;
  RtosBinarySemaphore _stopped;
  bool _handler_installed = false;
};

#endif // OOA_TOUCH_SERVICE_H

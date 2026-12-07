/**
 * AirGradient OneOpenAir — LED bar test double
 *
 * Records fill requests and can simulate initialization and write failures.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_RECORDING_LED_BAR_H
#define OOA_RECORDING_LED_BAR_H

#include "led/ooa_led_hal.h"

class RecordingLedBar final : public LedBar {
public:
  bool init() override { return init_ok; }
  bool fill(Rgb color) override {
    last = color;
    return ++writes != fail_on_write;
  }

  Rgb last{};
  bool init_ok = true;
  unsigned writes = 0;
  unsigned fail_on_write = 0;
};

#endif // OOA_RECORDING_LED_BAR_H

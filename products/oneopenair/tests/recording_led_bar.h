#pragma once

#include "led/led_hal.h"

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

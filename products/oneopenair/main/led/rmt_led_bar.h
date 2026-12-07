#pragma once

#include "driver/gpio.h"
#include "led_hal.h"
#include "led_strip.h"

class RmtLedBar final : public LedBar {
public:
  RmtLedBar(gpio_num_t pin, unsigned pixel_count) : _pin(pin), _pixel_count(pixel_count) {}
  ~RmtLedBar() override;
  RmtLedBar(const RmtLedBar &) = delete;
  RmtLedBar &operator=(const RmtLedBar &) = delete;

  bool init() override;
  bool fill(Rgb color) override;

private:
  led_strip_handle_t _strip = nullptr;
  gpio_num_t _pin;
  unsigned _pixel_count;
};

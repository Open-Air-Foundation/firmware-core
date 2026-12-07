/**
 * AirGradient OneOpenAir — RMT LED bar driver interface
 *
 * Declares the LED bar driver for a strip with a board-supplied pin and pixel count.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_RMT_LED_BAR_H
#define OOA_RMT_LED_BAR_H

#include "driver/gpio.h"
#include "ooa_led_hal.h"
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

#endif // OOA_RMT_LED_BAR_H

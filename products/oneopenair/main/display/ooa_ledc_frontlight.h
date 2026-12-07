/**
 * AirGradient OneOpenAir — LEDC display frontlight driver
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_LEDC_FRONTLIGHT_H
#define OOA_LEDC_FRONTLIGHT_H

#include "ooa_frontlight.h"
#include "hal/gpio_types.h"

class LedcFrontlight final : public Frontlight {
public:
  LedcFrontlight() = default;
  ~LedcFrontlight() override;
  LedcFrontlight(const LedcFrontlight &) = delete;
  LedcFrontlight &operator=(const LedcFrontlight &) = delete;

  bool init(gpio_num_t pin);
  bool set_brightness(uint8_t percent) override;

private:
  gpio_num_t _pin = GPIO_NUM_NC;
};

#endif // OOA_LEDC_FRONTLIGHT_H

/**
 * AirGradient OneOpenAir — Display frontlight interface
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_FRONTLIGHT_H
#define OOA_FRONTLIGHT_H

#include <cstdint>

class Frontlight {
public:
  static constexpr uint8_t MAX_BRIGHTNESS_PERCENT = 100;

  virtual ~Frontlight() = default;
  // Zero turns the light off. Values above 100 are rejected.
  virtual bool set_brightness(uint8_t percent) = 0;
};

#endif // OOA_FRONTLIGHT_H

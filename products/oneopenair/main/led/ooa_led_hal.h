/**
 * AirGradient OneOpenAir — LED bar interface
 *
 * Defines the driver operations used by the LED service.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_LED_HAL_H
#define OOA_LED_HAL_H

#include "rgb.h"

class LedBar {
public:
  virtual ~LedBar() = default;
  virtual bool init() = 0;
  // Write one color to all pixels. Returns false if the write fails.
  virtual bool fill(Rgb color) = 0;
};

#endif // OOA_LED_HAL_H

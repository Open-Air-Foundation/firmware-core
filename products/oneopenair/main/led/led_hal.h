#pragma once

#include "rgb.h"

class LedBar {
public:
  virtual ~LedBar() = default;
  virtual bool init() = 0;
  // Write one color to all pixels. Returns false if the write fails.
  virtual bool fill(Rgb color) = 0;
};

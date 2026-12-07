/**
 * AirGradient — Synchronous monochrome e-paper panel interface
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef EPAPER_PANEL_H
#define EPAPER_PANEL_H

#include <cstddef>
#include <cstdint>

class EpaperPanel {
public:
  struct Region {
    uint16_t x;
    uint16_t y;
    uint16_t width;
    uint16_t height;
  };

  virtual ~EpaperPanel() = default;

  // Call from a single task or serialize access externally. init() attaches
  // to an existing bus. A full refresh establishes the initial image.
  virtual bool init() = 0;

  // Pixels are borrowed only during the call. Rows run top to bottom, MSB
  // first, 1 = white. Supply exactly the panel's packed RAM frame size.
  virtual bool refresh_full(const uint8_t *pixels, size_t size) = 0;
  virtual bool refresh_fast(const uint8_t *pixels, size_t size) = 0;

  // Supply only this rectangle's rows, packed contiguously. x and width
  // are multiples of 8. Requires a synchronized previous image.
  virtual bool refresh_partial(Region region, const uint8_t *pixels, size_t size) = 0;

  // The image remains on the glass. A full-frame refresh wakes the panel.
  virtual bool deep_sleep() = 0;
};

#endif // EPAPER_PANEL_H

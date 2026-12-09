/**
 * AirGradient OneOpenAir — Display snapshot
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_DISPLAY_VALUES_H
#define OOA_DISPLAY_VALUES_H

#include <cstdint>
#include "measures_types.h"

enum class Screen : uint8_t { Diagnostic };

// How the panel shows a frame, weakest first.
enum class Refresh : uint8_t {
  Partial, // differential against the image on the glass, no flash
  Fast,    // whole panel once, one flash
  Full,    // full waveform, flickers, clears afterimages
};

// Copied by value between the orchestrator and the display worker.
struct DisplayValues {
  Screen screen;
  Measures readings;
  // Interval updates ask for partial; RefreshPolicy makes it full when needed.
  Refresh refresh = Refresh::Partial;
  // Shown without waiting for the refresh interval.
  bool immediate = false;
};

#endif // OOA_DISPLAY_VALUES_H

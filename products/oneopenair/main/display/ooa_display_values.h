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

// Copied by value between the orchestrator and the display worker.
struct DisplayValues {
  Screen screen;
  Measures readings;
};

#endif // OOA_DISPLAY_VALUES_H

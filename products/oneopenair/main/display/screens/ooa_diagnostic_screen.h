/**
 * AirGradient OneOpenAir — Diagnostic screen
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_DIAGNOSTIC_SCREEN_H
#define OOA_DIAGNOSTIC_SCREEN_H

#include "measures_types.h"
#include "u8g2.h"

void draw_diagnostic_screen(u8g2_t &renderer, const Measures &readings);

#endif // OOA_DIAGNOSTIC_SCREEN_H

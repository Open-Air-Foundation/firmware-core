/**
 * AirGradient OneOpenAir — UI manager
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_UI_MANAGER_H
#define OOA_UI_MANAGER_H

#include "display/ooa_display_types.h"

class UIManager {
public:
  // The selected screen with these readings, drawn at the next interval.
  DisplayUpdate build_update(const Measures &readings) const;

private:
  Screen _screen = Screen::Diagnostic;
};

#endif // OOA_UI_MANAGER_H

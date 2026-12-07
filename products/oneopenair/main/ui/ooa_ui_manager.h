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

#include "display/ooa_display_values.h"

class UIManager {
public:
  DisplayValues build_values(const Measures &readings) const;

private:
  Screen _screen = Screen::Diagnostic;
};

#endif // OOA_UI_MANAGER_H

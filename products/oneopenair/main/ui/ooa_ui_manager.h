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

#include <cstdint>

#include "display/ooa_display_values.h"
#include "ooa_events.h"
#include "ooa_ui_model.h"

class UIManager {
public:
  // The middle pad held at least this long is a Hold.
  static constexpr uint64_t HOLD_MS = 1000;

  // A snapshot of the selected screen. redraw None: a sensor update, shown at
  // the display's refresh interval. Otherwise the reply to an input, shown at
  // once with the matching refresh.
  DisplayValues build_values(const Measures &readings,
                             ui_model::Redraw redraw = ui_model::Redraw::None) const;

  // Turns a pad transition into a UI input and applies it to the UI state.
  // Left and right act when pressed. The middle pad acts when released:
  // Middle after a short touch, Hold after HOLD_MS or longer.
  ui_model::Result handle_touch(const TouchEvent &touch, uint64_t now_ms);

  const ui_model::State &state() const { return _state; }

private:
  Screen _screen = Screen::Diagnostic;
  ui_model::State _state;
  bool _select_down = false;
  uint64_t _select_down_ms = 0;
};

#endif // OOA_UI_MANAGER_H

/**
 * AirGradient OneOpenAir — UI manager
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_ui_manager.h"

DisplayValues UIManager::build_values(const Measures &readings, ui_model::Redraw redraw) const {
  switch (redraw) {
  case ui_model::Redraw::None:
    break;
  case ui_model::Redraw::Partial:
    return {_screen, readings, Refresh::Partial, true};
  case ui_model::Redraw::Fast:
    return {_screen, readings, Refresh::Fast, true};
  case ui_model::Redraw::Full:
    return {_screen, readings, Refresh::Full, true};
  }
  return {_screen, readings};
}

ui_model::Result UIManager::handle_touch(const TouchEvent &touch, uint64_t now_ms) {
  switch (touch.pad) {
  case TouchPad::Left:
    return touch.pressed ? ui_model::handle(_state, ui_model::Input::Left) : ui_model::Result{};
  case TouchPad::Right:
    return touch.pressed ? ui_model::handle(_state, ui_model::Input::Right) : ui_model::Result{};
  case TouchPad::Select:
    if (touch.pressed) {
      _select_down = true;
      _select_down_ms = now_ms;
      return {};
    }
    if (!_select_down) {
      return {};
    }
    _select_down = false;
    return ui_model::handle(_state, now_ms - _select_down_ms >= HOLD_MS ? ui_model::Input::Hold
                                                                        : ui_model::Input::Middle);
  }
  return {};
}

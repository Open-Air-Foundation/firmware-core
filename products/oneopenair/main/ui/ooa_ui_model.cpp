/**
 * AirGradient OneOpenAir — UI model
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_ui_model.h"

namespace ui_model {
namespace {

View step_view(View view, int offset) {
  const int next = (static_cast<int>(view) + offset + VIEW_COUNT) % VIEW_COUNT;
  return static_cast<View>(next);
}

} // namespace

Result handle(State &state, Input input) {
  switch (input) {
  case Input::Left:
    state.view = step_view(state.view, -1);
    return {Redraw::Fast};
  case Input::Right:
    state.view = step_view(state.view, 1);
    return {Redraw::Fast};
  case Input::Middle:
  case Input::Hold:
    break;
  }
  return {};
}

const char *level_name(air_quality::Co2Category category) {
  using air_quality::Co2Category;
  switch (category) {
  case Co2Category::Excellent:
    return "Excellent";
  case Co2Category::Acceptable:
    return "Acceptable";
  case Co2Category::NotIdeal:
    return "Not ideal";
  case Co2Category::ToBeAvoided:
    return "To be avoided";
  case Co2Category::Unhealthy:
    return "Unhealthy";
  case Co2Category::VeryUnhealthy:
    return "Very unhealthy";
  case Co2Category::Invalid:
    break;
  }
  return "";
}

const char *level_name(air_quality::UsAqiCategory category) {
  using air_quality::UsAqiCategory;
  switch (category) {
  case UsAqiCategory::Good:
    return "Good";
  case UsAqiCategory::Moderate:
    return "Moderate";
  case UsAqiCategory::UnhealthySensitive:
    return "Unhealthy (sensitive)";
  case UsAqiCategory::Unhealthy:
    return "Unhealthy";
  case UsAqiCategory::VeryUnhealthy:
    return "Very unhealthy";
  case UsAqiCategory::Hazardous:
    return "Hazardous";
  case UsAqiCategory::Invalid:
    break;
  }
  return "";
}

} // namespace ui_model

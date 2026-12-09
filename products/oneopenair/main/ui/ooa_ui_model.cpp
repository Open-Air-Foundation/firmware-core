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

// Upper limit of each level (inclusive), from the AirGradient LED bar
// documentation. Above the last limit is the last level.
constexpr int CO2_LIMITS[] = {600, 800, 1000, 1250, 1500, 1750, 2000, 3000};
constexpr float PM25_LIMITS[] = {5, 9, 20, 35.4f, 45, 55.4f, 100, 125.4f, 225.4f};
constexpr int CO2_LEVELS = sizeof(CO2_LIMITS) / sizeof(CO2_LIMITS[0]) + 1;    // 9
constexpr int PM25_LEVELS = sizeof(PM25_LIMITS) / sizeof(PM25_LIMITS[0]) + 1; // 10

// Level names by LED colour: green, yellow / orange, red, purple, and
// alternating purple-red.
constexpr const char *CO2_NAMES[CO2_LEVELS] = {"Good",      "Acceptable",     "Moderate",
                                               "Moderate",  "Moderate",       "Unhealthy",
                                               "Unhealthy", "Very unhealthy", "Hazardous"};
constexpr const char *PM25_NAMES[PM25_LEVELS] = {
    "Excellent", "Good",      "Moderate",  "Moderate",       "Moderate",
    "Moderate",  "Unhealthy", "Unhealthy", "Very unhealthy", "Hazardous"};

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

int co2_level(int ppm) {
  for (int i = 0; i < CO2_LEVELS - 1; ++i) {
    if (ppm <= CO2_LIMITS[i]) {
      return i + 1;
    }
  }
  return CO2_LEVELS;
}

int pm25_level(float ugm3) {
  for (int i = 0; i < PM25_LEVELS - 1; ++i) {
    if (ugm3 <= PM25_LIMITS[i]) {
      return i + 1;
    }
  }
  return PM25_LEVELS;
}

const char *co2_level_name(int level) {
  return level >= 1 && level <= CO2_LEVELS ? CO2_NAMES[level - 1] : "";
}

const char *pm25_level_name(int level) {
  return level >= 1 && level <= PM25_LEVELS ? PM25_NAMES[level - 1] : "";
}

} // namespace ui_model

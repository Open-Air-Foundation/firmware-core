/**
 * AirGradient OneOpenAir — UI model
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_UI_MODEL_H
#define OOA_UI_MODEL_H

#include <cstdint>

// Screen state and input handling, free of hardware so it can be host-tested.
namespace ui_model {

// Hold: the middle pad kept touched for UIManager::HOLD_MS.
enum class Input : uint8_t { Left, Middle, Right, Hold };

// Home views, in scroll order.
enum class View : uint8_t {
  Summary, // CO2 and PM2.5 side by side, the other readings below
  Co2,     // CO2 alone with its air quality level
  Pm25,    // PM2.5 alone with its air quality level
  Co2Trend,
  Pm25Trend,
  TempTrend,
  RhTrend,
  System, // serial number, model, firmware, uptime and last reset
  Count
};
inline constexpr int VIEW_COUNT = static_cast<int>(View::Count);

// How the panel should be updated after an input.
enum class Redraw : uint8_t { None, Partial, Fast, Full };

struct State {
  View view = View::Summary;
};

struct Result {
  Redraw redraw = Redraw::None;
};

// Applies one input to the state. Left and right step through the Home views
// and wrap around. Middle and Hold do nothing yet.
Result handle(State &state, Input input);

// Air quality level (1-based) from the LED bar ranges: CO2 1..9, PM2.5 1..10.
int co2_level(int ppm);
int pm25_level(float ugm3);
// Level name, for example "Moderate"; "" for a level out of range.
const char *co2_level_name(int level);
const char *pm25_level_name(int level);

} // namespace ui_model

#endif // OOA_UI_MODEL_H

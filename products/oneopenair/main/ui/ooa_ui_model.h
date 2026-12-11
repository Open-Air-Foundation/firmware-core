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

#include <cstddef>
#include <cstdint>

#include "air_quality.h"
#include "measures_types.h"

// Screen state and input handling, free of hardware so it can be host-tested.
namespace ui_model {

// Middle and Hold: a short and a long press of the middle pad.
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

// Name of an air quality category, for example "Moderate"; "" for Invalid.
const char *level_name(air_quality::Co2Category category);
const char *level_name(air_quality::UsAqiCategory category);

// Sensor status for the System view: "All OK", or "Check " and the sensors
// without a valid reading, for example "Check CO2, PM2.5". VOC counts as
// valid once the SGP41 reports a raw signal, before its index is ready.
void sensor_status(char *out, size_t size, const Measures &readings);

} // namespace ui_model

#endif // OOA_UI_MODEL_H

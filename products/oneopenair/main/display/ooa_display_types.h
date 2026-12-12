/**
 * AirGradient OneOpenAir — Display types
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_DISPLAY_TYPES_H
#define OOA_DISPLAY_TYPES_H

#include <cstdint>
#include <variant>

#include "measures_types.h"
#include "ooa_types.h"

enum class Screen : uint8_t {
  Summary,    // CO2 and PM2.5 side by side, the other readings below
  Co2Glance,  // CO2 alone with its air quality level
  Pm25Glance, // PM2.5 alone with its air quality level
  Co2Trend,   // CO2 over the plot span
  Pm25Trend,  // PM2.5 over the plot span
  TempTrend,  // temperature over the plot span
  RhTrend,    // humidity over the plot span
  System,     // serial number, model, firmware, uptime and last reset
};

// How the panel shows a frame, weakest first.
enum class Refresh : uint8_t {
  Partial, // differential against the image on the glass, no flash
  Fast,    // whole panel once, one flash
  Full,    // full waveform, flickers, clears afterimages
};

// Points of a trend view, oldest first. A point is the value times
// 10^decimals; GAP marks a bucket without samples.
struct Plot {
  static constexpr int POINTS = 180;
  static constexpr int16_t GAP = INT16_MIN;
  int16_t points[POINTS] = {};
  uint8_t count = 0;
  uint8_t decimals = 0;
  uint16_t axis_step = 1; // axis limits are multiples of this, in shown units
  uint16_t span_min = 60; // time from the oldest point to now, in minutes
};

// Data only some screens show, one kind per screen.
struct GlanceData {
  const char *level = ""; // air quality level name; a string literal
};
struct TrendData {
  Plot plot;
};
struct SystemData {
  DeviceInfo device;
  uint32_t uptime_min = 0;
  char sensors[48] = ""; // "All OK", or "Check " and the sensors to check
};
// Summary needs no data beyond the readings: std::monostate.
using ScreenData = std::variant<std::monostate, GlanceData, TrendData, SystemData>;

// What a screen shows.
struct DisplayValues {
  Screen screen;
  Measures readings;
  // Position of this view among the Home views, for the marks at the top.
  uint8_t page = 0;
  uint8_t page_count = 1;
  // The data of the glance, trend or System screen.
  ScreenData data;
};

// How and when the next frame is drawn.
struct RefreshRequest {
  // Interval updates ask for partial; RefreshPolicy makes it full when needed.
  Refresh refresh = Refresh::Partial;
  // Shown without waiting for the refresh interval.
  bool immediate = false;
};

// Copied by value from the UI manager through the orchestrator to the
// display worker.
struct DisplayUpdate {
  DisplayValues values;
  RefreshRequest refresh;
};

#endif // OOA_DISPLAY_TYPES_H

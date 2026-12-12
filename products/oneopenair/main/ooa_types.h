/**
 * AirGradient OneOpenAir — Shared product types
 *
 * Defines product modes, touch pad identifiers, and tagged sensor readings.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_TYPES_H
#define OOA_TYPES_H

#include <cstdint>

#include "measures_types.h"

enum class TemperatureUnit { Celsius = 0, Fahrenheit = 1 };
enum class PmStandard { ugm3 = 0, UsAqi = 1 };
enum class LedMode { Co2 = 0, Pm = 1, Iaqs = 2, Off = 3 };
enum class ConfigurationControl { Cloud = 0, Local = 1, Both = 2 };

enum class TouchPad : uint8_t { Left, Select, Right };

constexpr const char *touch_pad_name(TouchPad pad) {
  switch (pad) {
  case TouchPad::Left:
    return "Left";
  case TouchPad::Select:
    return "Select";
  case TouchPad::Right:
    return "Right";
  }
  return "Unknown";
}

// Pressed: the pad was touched. ShortPress and LongPress: the pad was
// released after less than or at least TouchService::LONG_PRESS_MS.
enum class TouchAction : uint8_t { Pressed, ShortPress, LongPress };

constexpr const char *touch_action_name(TouchAction action) {
  switch (action) {
  case TouchAction::Pressed:
    return "pressed";
  case TouchAction::ShortPress:
    return "short press";
  case TouchAction::LongPress:
    return "long press";
  }
  return "unknown";
}

enum class SensorType : uint8_t { CO2, PM, Gas, TempHum, Pressure };

struct SensorData {
  SensorType type = SensorType::CO2;
  union {
    CO2Data co2{};
    PMData pm;
    TVOCNOxData gas;
    TempHumData temp_hum;
    PressureData pressure;
  };
};

// Facts about the device that do not change while it runs.
struct DeviceInfo {
  char serial[16] = "";
  char firmware[32] = "";
  const char *model = "";      // a string literal
  const char *last_reset = ""; // a string literal
};

#endif // OOA_TYPES_H

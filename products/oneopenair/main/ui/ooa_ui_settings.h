/**
 * AirGradient OneOpenAir — UI settings
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_UI_SETTINGS_H
#define OOA_UI_SETTINGS_H

#include <cstdint>

// User settings changed on the Settings screen.
struct Settings {
  uint8_t frontlight = 0;  // index into kFrontlightLevels: Off, Low, Med, High
  bool fahrenheit = false; // temperature unit
  uint8_t refresh_idx = 2; // index into kRefreshSeconds
  bool dark = false;       // white ink on black
  uint8_t span_idx = 1;    // plot span, index into kSpanSeconds
  bool minimal = false;    // Minimal layout: less text, other summary design
  bool offline = false;    // offline mode: WiFi and the cloud stay off
  bool cloud = true;       // upload to and config from the AirGradient server
  uint8_t led_mode = 1;    // LED bar: index into kLedModeCount (Off, CO2, PM2.5, GO IAQS)
  uint8_t led_level = 2;   // LED bar brightness: index into kLedBrightness
  bool alert = true;       // air quality alert on Home
  uint8_t pad_led_idx = 0; // pad LED timeout: index into kPadLedSeconds
  uint8_t abc_idx = 1;     // S8 ABC period: index into kAbcDays
  bool us_aqi = false;     // PM2.5 shown as US AQI, else in ug/m3
};

// Frontlight levels: Off, Low, Med, High.
inline constexpr uint8_t kFrontlightLevels = 4;

// LED bar modes, in the order the Settings item cycles them.
inline constexpr uint8_t kLedModeOff = 0;
inline constexpr uint8_t kLedModeCo2 = 1;
inline constexpr uint8_t kLedModePm25 = 2;
inline constexpr uint8_t kLedModeGoIaqs = 3;
inline constexpr uint8_t kLedModeCount = 4;

// LED bar brightness: Low, Med, High, Max (20, 50, 75, 100%) on the WS2812
// 0..255 scale.
inline constexpr uint8_t kLedLevelCount = 4;
inline constexpr uint8_t kLedBrightness[kLedLevelCount] = {51, 128, 191, 255};

// S8 automatic baseline calibration period in days; 0 turns it off.
inline constexpr uint8_t kAbcCount = 6;
inline constexpr uint16_t kAbcDays[kAbcCount] = {1, 8, 30, 90, 180, 0};

// Pad LEDs go dark after this long without a touch; 0 keeps them lit.
inline constexpr uint8_t kPadLedCount = 4;
inline constexpr uint16_t kPadLedSeconds[kPadLedCount] = {0, 10, 30, 60};

inline constexpr uint8_t kRefreshCount = 4;
inline constexpr uint16_t kRefreshSeconds[kRefreshCount] = {5, 15, 30, 60};

// Plot spans: 1 h, 24 h, 7 d.
inline constexpr uint8_t kSpanCount = 3;
inline constexpr uint32_t kSpanSeconds[kSpanCount] = {3600, 86400, 604800};

#endif // OOA_UI_SETTINGS_H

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
  uint8_t frontlight = 0;  // index into FRONTLIGHT_LEVELS: Off, Low, Med, High
  bool fahrenheit = false; // temperature unit
  uint8_t refresh_idx = 2; // index into REFRESH_SECONDS
  bool dark = false;       // white ink on black
  uint8_t span_idx = 1;    // plot span, index into SPAN_SECONDS
  bool minimal = false;    // Minimal layout: less text, other summary design
  bool offline = false;    // offline mode: WiFi and the cloud stay off
  bool cloud = true;       // upload to and config from the AirGradient server
  uint8_t led_mode = 1;    // LED bar: index into LED_MODE_COUNT (Off, CO2, PM2.5, GO IAQS)
  uint8_t led_level = 2;   // LED bar brightness: index into LED_BRIGHTNESS
  bool alert = true;       // air quality alert on Home
  uint8_t pad_led_idx = 0; // pad LED timeout: index into PAD_LED_SECONDS
  uint8_t abc_idx = 1;     // S8 ABC period: index into ABC_DAYS
  bool us_aqi = false;     // PM2.5 shown as US AQI, else in ug/m3
};

// Frontlight levels: Off, Low, Med, High.
inline constexpr uint8_t FRONTLIGHT_LEVELS = 4;

// LED bar modes, in the order the Settings item cycles them.
inline constexpr uint8_t LED_MODE_OFF = 0;
inline constexpr uint8_t LED_MODE_CO2 = 1;
inline constexpr uint8_t LED_MODE_PM25 = 2;
inline constexpr uint8_t LED_MODE_GO_IAQS = 3;
inline constexpr uint8_t LED_MODE_COUNT = 4;

// LED bar brightness: Low, Med, High, Max (20, 50, 75, 100%) on the WS2812
// 0..255 scale.
inline constexpr uint8_t LED_LEVEL_COUNT = 4;
inline constexpr uint8_t LED_BRIGHTNESS[LED_LEVEL_COUNT] = {51, 128, 191, 255};

// S8 automatic baseline calibration period in days; 0 turns it off.
inline constexpr uint8_t ABC_COUNT = 6;
inline constexpr uint16_t ABC_DAYS[ABC_COUNT] = {1, 8, 30, 90, 180, 0};

// Pad LEDs go dark after this long without a touch; 0 keeps them lit.
inline constexpr uint8_t PAD_LED_COUNT = 4;
inline constexpr uint16_t PAD_LED_SECONDS[PAD_LED_COUNT] = {0, 10, 30, 60};

inline constexpr uint8_t REFRESH_COUNT = 4;
inline constexpr uint16_t REFRESH_SECONDS[REFRESH_COUNT] = {5, 15, 30, 60};

// Plot spans: 1 h, 24 h, 7 d.
inline constexpr uint8_t SPAN_COUNT = 3;
inline constexpr uint32_t SPAN_SECONDS[SPAN_COUNT] = {3600, 86400, 604800};

#endif // OOA_UI_SETTINGS_H

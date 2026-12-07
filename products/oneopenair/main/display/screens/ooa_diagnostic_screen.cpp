/**
 * AirGradient OneOpenAir — Diagnostic screen layout
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_diagnostic_screen.h"

#include <cstdio>

namespace {
void draw_field(u8g2_t &renderer, int x, int baseline, const char *label, double value, bool valid,
                int decimals, const char *unit) {
  char text[24] = "--";
  if (valid) {
    std::snprintf(text, sizeof(text), "%.*f%s", decimals, value, unit);
  }
  u8g2_DrawStr(&renderer, x, baseline, label);
  u8g2_DrawStr(&renderer, x + 48, baseline, text);
}

} // namespace

void draw_diagnostic_screen(u8g2_t &renderer, const Measures &readings) {
  u8g2_SetDrawColor(&renderer, 0);
  u8g2_SetFontMode(&renderer, 1);
  u8g2_DrawFrame(&renderer, 0, 0, u8g2_GetDisplayWidth(&renderer),
                 u8g2_GetDisplayHeight(&renderer));
  u8g2_SetFont(&renderer, u8g2_font_helvB12_tf);
  u8g2_DrawStr(&renderer, 4, 17, "ONE Gen 10");
  u8g2_SetFont(&renderer, u8g2_font_6x10_tr);

  constexpr int left = 4;
  constexpr int right = 132;
  const auto &pm = readings.pm_a;
  const auto &gas = readings.tvoc_nox;
  const auto &ambient = readings.temp_hum_a;
  draw_field(renderer, left, 36, "CO2", readings.co2.co2, readings.co2.is_valid(), 0, " ppm");
  draw_field(renderer, left, 55, "PM1", pm.pm_01, pm.is_pm_01_valid(), 1, " ug/m3");
  draw_field(renderer, left, 74, "PM2.5", pm.pm_25, pm.is_pm_25_valid(), 1, " ug/m3");
  draw_field(renderer, left, 93, "PM10", pm.pm_10, pm.is_pm_10_valid(), 1, " ug/m3");
  draw_field(renderer, right, 36, "Temp", ambient.temperature, ambient.is_temp_valid(), 1, " C");
  draw_field(renderer, right, 55, "RH", ambient.humidity, ambient.is_hum_valid(), 1, " %");
  draw_field(renderer, right, 74, "Press", readings.pressure.pressure,
             readings.pressure.is_pressure_valid(), 1, " hPa");
  draw_field(renderer, right, 93, "VOC raw", gas.tvoc_raw, gas.is_tvoc_raw_valid(), 0, "");
  draw_field(renderer, right, 112, "NOx raw", gas.nox_raw, gas.is_nox_raw_valid(), 0, "");
}

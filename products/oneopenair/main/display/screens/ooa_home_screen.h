/**
 * AirGradient OneOpenAir — Home screens
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_HOME_SCREEN_H
#define OOA_HOME_SCREEN_H

#include "display/ooa_display_types.h"
#include "u8g2.h"

// CO2 and PM2.5 side by side, then temperature, humidity, pressure, VOC and
// NOx in a strip of five cells.
void draw_summary_screen(u8g2_t &renderer, const DisplayValues &values);

// One reading, large enough to read across the room, with its air quality
// level in a band at the bottom. values.screen selects CO2 or PM2.5.
void draw_glance_screen(u8g2_t &renderer, const DisplayValues &values);

// One reading over the plot span: the name, its range and current value on
// top, the line below with the axis limits and time before now.
// values.screen selects CO2, PM2.5, temperature or humidity.
void draw_trend_screen(u8g2_t &renderer, const DisplayValues &values);

// Serial number, model, firmware, uptime and last reset reason.
void draw_system_screen(u8g2_t &renderer, const DisplayValues &values);

#endif // OOA_HOME_SCREEN_H

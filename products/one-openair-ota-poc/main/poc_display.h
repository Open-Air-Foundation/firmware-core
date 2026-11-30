/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef POC_DISPLAY_H
#define POC_DISPLAY_H

#include "driver/i2c_master.h"

// Values for one dashboard frame. Each field is ready-formatted text, or
// nullptr when the reading is missing or invalid (drawn as "-").
struct PocDisplayValues {
  const char *temp_c;  // "25.5"
  const char *hum_pct; // "52"
  const char *co2_ppm; // "757"
  const char *pm25;    // "0" or "12.5"
  const char *voc;     // VOC index "100"
  const char *nox;     // NOx index "1"
};

// Adds the ONE's 128x64 SH1106 OLED to the shared I2C bus, sets up the u8g2
// renderer and turns the panel on. False if the panel does not answer.
bool poc_display_init(i2c_master_bus_handle_t bus);

// Start-up screen: "ESP-IDF" and the firmware version, centred.
void poc_display_splash(const char *version);

// Draws the dashboard in the Arduino firmware's layout and sends it to the
// panel: temperature, "IDF" and humidity on top; CO2, PM2.5 and the
// VOC / NOx indices in three columns below. No-op when init failed.
void poc_display_show(const PocDisplayValues &v);

#endif // POC_DISPLAY_H

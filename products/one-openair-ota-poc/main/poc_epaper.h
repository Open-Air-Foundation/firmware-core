/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef POC_EPAPER_H
#define POC_EPAPER_H

#include "poc_display.h"

// Gen 10 e-paper: GDEY0213B74 (SSD1680), 122 x 250 visible, drawn as a
// 250 x 122 landscape canvas, on its own SPI bus. The SSD1680 command
// sequences are those of products/go (go_display.cpp driver block).

// Binds the pins and the SPI bus, then shows "IDF" and the firmware version
// with a full refresh. False if the panel does not answer (BUSY never drops).
bool poc_epaper_init(const char *version);

// Draws the readings (PM2.5 and CO2 large, with their bands; temperature,
// humidity, VOC and NOx indices below) and
// refreshes the panel, at most once per kEpaperRefreshMs. Fast refreshes, with
// a full refresh after every kEpaperMaxFastRefreshes. No-op when init failed.
void poc_epaper_show(const PocDisplayValues &v);

#endif // POC_EPAPER_H

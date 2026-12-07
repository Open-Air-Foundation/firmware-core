/**
 * AirGradient OneOpenAir — Landscape display service
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_DISPLAY_SERVICE_H
#define OOA_DISPLAY_SERVICE_H

#include "epaper_panel.h"
#include "rtos.h"
#include "u8g2.h"

class DisplayService {
public:
  // The board owns the panel and must call stop() before releasing it.
  bool init(EpaperPanel &panel);
  bool start();
  void stop();
  ~DisplayService() { stop(); }

private:
#ifdef TEST_HOST
  friend class DisplayServiceTestAccess;
#endif
  // Native portrait geometry. u8g2 rounds both dimensions up to 8-pixel tiles.
  static constexpr unsigned PANEL_WIDTH = 122;
  static constexpr unsigned PANEL_HEIGHT = 250;
  static constexpr unsigned TILE_COLUMNS = (PANEL_WIDTH + 7) / 8;
  static constexpr unsigned TILE_ROWS = (PANEL_HEIGHT + 7) / 8;
  static constexpr u8x8_display_info_t panel_geometry();
  static uint8_t setup_geometry(u8x8_t *display, uint8_t message, uint8_t, void *);
  static void task_entry(void *arg);
  bool show_test_frame();

  EpaperPanel *_panel = nullptr;
  u8g2_t _renderer{};
  uint8_t _frame[TILE_ROWS * 8 * TILE_COLUMNS]{};
  RtosBinarySemaphore _finished;
};

#endif // OOA_DISPLAY_SERVICE_H

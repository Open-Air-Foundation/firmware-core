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
#include "ooa_display_values.h"
#include "ooa_frontlight.h"
#include "rtos.h"
#include "u8g2.h"

class DisplayService {
public:
  // The board owns both drivers and must stop the service before releasing them.
  bool init(EpaperPanel &panel, Frontlight *frontlight = nullptr);
  // Called from the orchestrator task. Applies immediately, independently of screen updates.
  bool set_frontlight_brightness(uint8_t percent);
  bool start();
  // Called by the orchestrator. The worker owns all rendering and panel transfers.
  // Snapshots that arrive before the worker draws merge into the latest values.
  // An immediate request uses its own refresh, the strongest of the immediate
  // ones; interval updates merged with it do not change it.
  void update(const DisplayValues &values);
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
  uint32_t refresh_if_due();
  bool show_frame(const DisplayValues &values, Refresh refresh);

  EpaperPanel *_panel = nullptr;
  Frontlight *_frontlight = nullptr;
  u8g2_t _renderer{};
  uint8_t _frame[TILE_ROWS * 8 * TILE_COLUMNS]{};
  RtosMutex _values_mutex;
  DisplayValues _latest{};
  bool _dirty = false;
  Refresh _pending_refresh = Refresh::Partial;
  bool _pending_immediate = false;
  uint64_t _next_refresh_ms = 0;
  // Worker-only: whether an image is on the glass, and fast or partial
  // refreshes since the last full one.
  bool _has_image = false;
  unsigned _quick_refreshes = 0;
  RtosTaskHandle _task = nullptr;
  RtosBinarySemaphore _finished;
};

#endif // OOA_DISPLAY_SERVICE_H

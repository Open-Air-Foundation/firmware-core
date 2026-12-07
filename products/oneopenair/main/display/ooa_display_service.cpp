/**
 * AirGradient OneOpenAir — Gen 10 display bring-up
 *
 * Draws a landscape alignment frame and submits it from the display task.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_display_service.h"

#include "ag_log.h"

#include <cstring>

namespace {
constexpr char TAG[] = "DisplayService";
constexpr uint32_t TASK_STACK_BYTES = 4096;
constexpr uint32_t TASK_PRIORITY = 3;

void draw_landscape_line(u8g2_t *renderer, u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t length,
                         uint8_t direction) {
  // On the mounted panel, landscape (x, y) maps to RAM (y, x).
  // Swapping axes also swaps horizontal (0) and vertical (1) strokes.
  U8G2_R0->draw_l90(renderer, y, x, length, direction == 0 ? 1 : 0);
}

const u8g2_cb_t GEN10_LANDSCAPE{U8G2_R1->update_dimension, U8G2_R1->update_page_win,
                                draw_landscape_line};
} // namespace

constexpr u8x8_display_info_t DisplayService::panel_geometry() {
  u8x8_display_info_t geometry{};
  geometry.tile_width = TILE_COLUMNS;
  geometry.tile_height = TILE_ROWS;
  geometry.pixel_width = PANEL_WIDTH;
  geometry.pixel_height = PANEL_HEIGHT;
  return geometry;
}

uint8_t DisplayService::setup_geometry(u8x8_t *display, uint8_t message, uint8_t, void *) {
  static constexpr auto geometry = panel_geometry();
  if (message == U8X8_MSG_DISPLAY_SETUP_MEMORY) {
    u8x8_d_helper_display_setup_memory(display, &geometry);
  }
  return 1;
}

bool DisplayService::init(EpaperPanel &panel) {
  if (!panel.init()) {
    return false;
  }
  _panel = &panel;
  u8g2_SetupDisplay(&_renderer, setup_geometry, u8x8_dummy_cb, u8x8_dummy_cb, u8x8_dummy_cb);
  u8g2_SetupBuffer(&_renderer, _frame, TILE_ROWS, u8g2_ll_hvline_horizontal_right_lsb,
                   &GEN10_LANDSCAPE);
  return true;
}

bool DisplayService::start() {
  if (!_panel || _finished.is_created()) {
    return true;
  }
  if (!_finished.create()) {
    return false;
  }
  if (!RTOS::task_create(task_entry, "display_service", TASK_STACK_BYTES, this, TASK_PRIORITY,
                         nullptr)) {
    _finished.destroy();
    return false;
  }
  return true;
}

void DisplayService::stop() {
  if (_finished.is_created()) {
    _finished.take();
    _finished.destroy();
  }
}

void DisplayService::task_entry(void *arg) {
  auto &service = *static_cast<DisplayService *>(arg);
  if (!service.show_test_frame()) {
    AG_LOGW(TAG, "Display test frame refresh failed");
  }
  service._finished.give();
  RTOS::task_delete(nullptr);
}

bool DisplayService::show_test_frame() {
  const auto width = u8g2_GetDisplayWidth(&_renderer);
  const auto height = u8g2_GetDisplayHeight(&_renderer);
  constexpr int inset = 4;
  constexpr int top_baseline = 12;
  std::memset(_frame, 0xff, sizeof(_frame));
  u8g2_SetDrawColor(&_renderer, 0);
  u8g2_SetFontMode(&_renderer, 1);
  u8g2_DrawFrame(&_renderer, 0, 0, width, height);
  u8g2_SetFont(&_renderer, u8g2_font_6x10_tr);
  u8g2_DrawStr(&_renderer, inset, top_baseline, "TL");
  u8g2_DrawStr(&_renderer, width - inset - u8g2_GetStrWidth(&_renderer, "TR"), top_baseline, "TR");
  u8g2_DrawStr(&_renderer, inset, height - inset, "BL");
  u8g2_DrawStr(&_renderer, width - inset - u8g2_GetStrWidth(&_renderer, "BR"), height - inset,
               "BR");

  constexpr char title[] = "ONE Gen 10";
  u8g2_SetFont(&_renderer, u8g2_font_helvB12_tf);
  u8g2_DrawStr(&_renderer, (width - u8g2_GetStrWidth(&_renderer, title)) / 2,
               (height + u8g2_GetAscent(&_renderer)) / 2, title);

  // The panel takes 250 rows. The last u8g2 tile contains six extra rows.
  return _panel->refresh_full(_frame, PANEL_HEIGHT * TILE_COLUMNS);
}

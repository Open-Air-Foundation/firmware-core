/**
 * AirGradient OneOpenAir — Gen 10 display bring-up
 *
 * Renders the latest UI snapshot and refreshes the panel from its worker task.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_display_service.h"

#include "ag_log.h"
#include "screens/ooa_diagnostic_screen.h"

#include <algorithm>
#include <cstring>

namespace {
constexpr char TAG[] = "DisplayService";
constexpr uint32_t TASK_STACK_BYTES = 4096;
constexpr uint32_t TASK_PRIORITY = 3;
constexpr uint32_t REFRESH_INTERVAL_MS = 10000;
// Fast or partial refreshes in a row before a full one clears afterimages.
constexpr unsigned MAX_QUICK_REFRESHES = 20;
constexpr uint32_t MIN_WAIT_MS = 10; // One tick at the product's 100 Hz scheduler rate.
enum class Signal : uint32_t { Update, Stop };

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

bool DisplayService::init(EpaperPanel &panel, Frontlight *frontlight) {
  if (!panel.init()) {
    return false;
  }
  _panel = &panel;
  _frontlight = frontlight;
  u8g2_SetupDisplay(&_renderer, setup_geometry, u8x8_dummy_cb, u8x8_dummy_cb, u8x8_dummy_cb);
  u8g2_SetupBuffer(&_renderer, _frame, TILE_ROWS, u8g2_ll_hvline_horizontal_right_lsb,
                   &GEN10_LANDSCAPE);
  return true;
}

bool DisplayService::set_frontlight_brightness(uint8_t percent) {
  if (!_frontlight || percent > Frontlight::MAX_BRIGHTNESS_PERCENT) {
    return false;
  }
  return _frontlight->set_brightness(percent);
}

bool DisplayService::start() {
  if (!_panel || _task) {
    return true;
  }
  if (!_values_mutex.is_valid() || !_finished.create()) {
    return false;
  }
  _dirty = false;
  _pending_refresh = Refresh::Partial;
  _pending_immediate = false;
  _next_refresh_ms = 0;
  if (!RTOS::task_create(task_entry, "display_service", TASK_STACK_BYTES, this, TASK_PRIORITY,
                         &_task)) {
    _finished.destroy();
    return false;
  }
  return true;
}

void DisplayService::stop() {
  if (_task) {
    RTOS::task_notify_send(_task, static_cast<uint32_t>(Signal::Stop));
    _finished.take();
    _task = nullptr;
    _finished.destroy();
  }
}

void DisplayService::update(const DisplayValues &values) {
  if (!_task) {
    return;
  }
  _values_mutex.lock();
  _latest = values;
  const bool wake_worker = !_dirty || (values.immediate && !_pending_immediate);
  if (!_dirty || (values.immediate && !_pending_immediate)) {
    _pending_refresh = values.refresh;
  } else if (values.immediate == _pending_immediate) {
    _pending_refresh = std::max(_pending_refresh, values.refresh);
  }
  _pending_immediate = (_dirty && _pending_immediate) || values.immediate;
  _dirty = true;
  _values_mutex.unlock();
  if (wake_worker) {
    RTOS::task_notify_send(_task, static_cast<uint32_t>(Signal::Update));
  }
}

void DisplayService::task_entry(void *arg) {
  auto &service = *static_cast<DisplayService *>(arg);
  for (;;) {
    const uint32_t wait_ms = service.refresh_if_due();
    uint32_t signal;
    if (RTOS::task_notify_wait(&signal, wait_ms) && signal == static_cast<uint32_t>(Signal::Stop)) {
      break;
    }
  }
  service._finished.give();
  RTOS::task_delete(nullptr);
}

uint32_t DisplayService::refresh_if_due() {
  _values_mutex.lock();
  if (!_dirty) {
    _values_mutex.unlock();
    return UINT32_MAX;
  }
  const uint64_t now = RTOS::get_time_ms();
  if (!_pending_immediate && now < _next_refresh_ms) {
    _values_mutex.unlock();
    return std::max(MIN_WAIT_MS, static_cast<uint32_t>(_next_refresh_ms - now));
  }
  // Copy before rendering so an update during a transfer belongs to the next frame.
  const DisplayValues values = _latest;
  Refresh refresh = _pending_refresh;
  _dirty = false;
  _pending_immediate = false;
  _values_mutex.unlock();
  if (!_has_image || _quick_refreshes >= MAX_QUICK_REFRESHES) {
    refresh = Refresh::Full;
  }
  const bool ok = show_frame(values, refresh);
  _next_refresh_ms = RTOS::get_time_ms() + REFRESH_INTERVAL_MS;
  if (!ok) {
    AG_LOGW(TAG, "Display refresh failed");
    // The glass may hold a mix of two images: the retry is a full refresh.
    _has_image = false;
    _values_mutex.lock();
    _dirty = true;
    _values_mutex.unlock();
    return REFRESH_INTERVAL_MS;
  }
  _has_image = true;
  _quick_refreshes = refresh == Refresh::Full ? 0 : _quick_refreshes + 1;
  return UINT32_MAX;
}

bool DisplayService::show_frame(const DisplayValues &values, Refresh refresh) {
  std::memset(_frame, 0xff, sizeof(_frame));
  switch (values.screen) {
  case Screen::Diagnostic:
    draw_diagnostic_screen(_renderer, values.readings);
    break;
  }
  // Only the 250 visible rows of the tile-aligned framebuffer go to the panel.
  constexpr size_t frame_bytes = PANEL_HEIGHT * TILE_COLUMNS;
  switch (refresh) {
  case Refresh::Partial:
    return _panel->refresh_partial(
        {0, 0, static_cast<uint16_t>(TILE_COLUMNS * 8), static_cast<uint16_t>(PANEL_HEIGHT)},
        _frame, frame_bytes);
  case Refresh::Fast:
    return _panel->refresh_fast(_frame, frame_bytes);
  case Refresh::Full:
    break;
  }
  return _panel->refresh_full(_frame, frame_bytes);
}

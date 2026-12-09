/**
 * AirGradient OneOpenAir — UI manager
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_UI_MANAGER_H
#define OOA_UI_MANAGER_H

#include <cstddef>
#include <cstdint>

#include "display/ooa_display_types.h"
#include "ooa_events.h"
#include "ooa_trend.h"
#include "ooa_ui_model.h"

class UIManager {
public:
  // The middle pad held at least this long is a Hold.
  static constexpr uint64_t HOLD_MS = 1000;
  // The trend views show the last hour; each point covers 1/180 of it.
  static constexpr uint32_t PLOT_SPAN_MIN = 60;
  static constexpr uint64_t PLOT_SPAN_MS = PLOT_SPAN_MIN * 60ull * 1000;
  static constexpr uint64_t BUCKET_MS = PLOT_SPAN_MS / Trend::POINTS;

  // Shown on the System view.
  void set_device_info(const DeviceInfo &device) { _device = device; }

  // Adds a published sensor average to the trend history. Buckets whose time
  // has passed are closed first, as gaps when they had no samples.
  void add_sample(const SensorData &sample, uint64_t now_ms);

  // The current Home view and how to draw it. redraw None: a sensor update,
  // shown at the display's refresh interval. Otherwise the reply to an input,
  // shown at once with the matching refresh.
  DisplayUpdate build_update(const Measures &readings, uint64_t now_ms,
                             ui_model::Redraw redraw = ui_model::Redraw::None) const;

  // Turns a pad transition into a UI input and applies it to the UI state.
  // Left and right act when pressed. The middle pad acts when released:
  // Middle after a short touch, Hold after HOLD_MS or longer.
  ui_model::Result handle_touch(const TouchEvent &touch, uint64_t now_ms);

  const ui_model::State &state() const { return _state; }

private:
  enum class Metric : uint8_t { Co2, Pm25, Temp, Rh, Count };
  static constexpr size_t METRIC_COUNT = static_cast<size_t>(Metric::Count);

  Trend &trend(Metric metric) { return _trends[static_cast<size_t>(metric)]; }
  const Trend &trend(Metric metric) const { return _trends[static_cast<size_t>(metric)]; }

  void close_buckets(uint64_t now_ms);

  ui_model::State _state;
  bool _select_down = false;
  uint64_t _select_down_ms = 0;
  DeviceInfo _device;
  Trend _trends[METRIC_COUNT];
  uint64_t _bucket_end_ms = 0;
};

#endif // OOA_UI_MANAGER_H

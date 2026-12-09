/**
 * AirGradient OneOpenAir — UI manager
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_ui_manager.h"

#include <cmath>

namespace {

// Plot settings per trend view: decimals kept in Plot::points and the axis
// step in shown units.
struct PlotFormat {
  uint8_t decimals;
  uint16_t axis_step;
};
constexpr uint64_t MS_PER_MINUTE = 60 * 1000;
constexpr PlotFormat CO2_PLOT{0, 100};
constexpr PlotFormat PM25_PLOT{0, 5};
constexpr PlotFormat TEMP_PLOT{1, 1};
constexpr PlotFormat RH_PLOT{0, 5};

Screen screen_for(ui_model::View view) {
  switch (view) {
  case ui_model::View::Co2:
    return Screen::Co2Glance;
  case ui_model::View::Pm25:
    return Screen::Pm25Glance;
  case ui_model::View::Co2Trend:
    return Screen::Co2Trend;
  case ui_model::View::Pm25Trend:
    return Screen::Pm25Trend;
  case ui_model::View::TempTrend:
    return Screen::TempTrend;
  case ui_model::View::RhTrend:
    return Screen::RhTrend;
  case ui_model::View::System:
    return Screen::System;
  case ui_model::View::Summary:
  case ui_model::View::Count:
    break;
  }
  return Screen::Summary;
}

const char *level_name(ui_model::View view, const Measures &readings) {
  switch (view) {
  case ui_model::View::Co2:
    return readings.co2.is_valid() ? ui_model::co2_level_name(ui_model::co2_level(readings.co2.co2))
                                   : "";
  case ui_model::View::Pm25:
    return readings.pm_a.is_pm_25_valid()
               ? ui_model::pm25_level_name(ui_model::pm25_level(readings.pm_a.pm_25))
               : "";
  default:
    break;
  }
  return "";
}

Plot make_plot(const Trend &trend, PlotFormat format) {
  Plot plot;
  plot.decimals = format.decimals;
  plot.axis_step = format.axis_step;
  plot.span_min = UIManager::PLOT_SPAN_MIN;
  const float scale = std::pow(10.0f, format.decimals);
  plot.count = static_cast<uint8_t>(trend.size());
  for (int i = 0; i < trend.size(); ++i) {
    float value = 0;
    plot.points[i] =
        trend.at(i, value) ? static_cast<int16_t>(std::lround(value * scale)) : Plot::GAP;
  }
  return plot;
}

} // namespace

void UIManager::close_buckets(uint64_t now_ms) {
  if (_bucket_end_ms == 0) {
    _bucket_end_ms = now_ms + BUCKET_MS;
    return;
  }
  // After a long pause, at most one span of gaps is needed.
  int closed = 0;
  while (now_ms >= _bucket_end_ms && closed < Trend::POINTS) {
    for (Trend &trend : _trends) {
      trend.close_bucket();
    }
    _bucket_end_ms += BUCKET_MS;
    ++closed;
  }
  if (now_ms >= _bucket_end_ms) {
    _bucket_end_ms = now_ms + BUCKET_MS;
  }
}

void UIManager::add_sample(const SensorData &sample, uint64_t now_ms) {
  close_buckets(now_ms);
  switch (sample.type) {
  case SensorType::CO2:
    if (sample.co2.is_valid()) {
      trend(Metric::Co2).add(static_cast<float>(sample.co2.co2));
    }
    break;
  case SensorType::PM:
    if (sample.pm.is_pm_25_valid()) {
      trend(Metric::Pm25).add(sample.pm.pm_25);
    }
    break;
  case SensorType::TempHum:
    if (sample.temp_hum.is_temp_valid()) {
      trend(Metric::Temp).add(sample.temp_hum.temperature);
    }
    if (sample.temp_hum.is_hum_valid()) {
      trend(Metric::Rh).add(sample.temp_hum.humidity);
    }
    break;
  case SensorType::Gas:
  case SensorType::Pressure:
    break;
  }
}

DisplayUpdate UIManager::build_update(const Measures &readings, uint64_t now_ms,
                                      ui_model::Redraw redraw) const {
  DisplayUpdate update{};
  DisplayValues &values = update.values;
  values.screen = screen_for(_state.view);
  values.readings = readings;
  values.page = static_cast<uint8_t>(_state.view);
  values.page_count = static_cast<uint8_t>(ui_model::VIEW_COUNT);
  values.level = level_name(_state.view, readings);
  switch (_state.view) {
  case ui_model::View::Co2Trend:
    values.plot = make_plot(trend(Metric::Co2), CO2_PLOT);
    break;
  case ui_model::View::Pm25Trend:
    values.plot = make_plot(trend(Metric::Pm25), PM25_PLOT);
    break;
  case ui_model::View::TempTrend:
    values.plot = make_plot(trend(Metric::Temp), TEMP_PLOT);
    break;
  case ui_model::View::RhTrend:
    values.plot = make_plot(trend(Metric::Rh), RH_PLOT);
    break;
  case ui_model::View::System:
    values.device = _device;
    values.uptime_min = static_cast<uint32_t>(now_ms / MS_PER_MINUTE);
    break;
  default:
    break;
  }
  switch (redraw) {
  case ui_model::Redraw::None:
    break;
  case ui_model::Redraw::Partial:
    update.refresh = {Refresh::Partial, true};
    break;
  case ui_model::Redraw::Fast:
    update.refresh = {Refresh::Fast, true};
    break;
  case ui_model::Redraw::Full:
    update.refresh = {Refresh::Full, true};
    break;
  }
  return update;
}

ui_model::Result UIManager::handle_touch(const TouchEvent &touch, uint64_t now_ms) {
  switch (touch.pad) {
  case TouchPad::Left:
    return touch.pressed ? ui_model::handle(_state, ui_model::Input::Left) : ui_model::Result{};
  case TouchPad::Right:
    return touch.pressed ? ui_model::handle(_state, ui_model::Input::Right) : ui_model::Result{};
  case TouchPad::Select:
    if (touch.pressed) {
      _select_down = true;
      _select_down_ms = now_ms;
      return {};
    }
    if (!_select_down) {
      return {};
    }
    _select_down = false;
    return ui_model::handle(_state, now_ms - _select_down_ms >= HOLD_MS ? ui_model::Input::Hold
                                                                        : ui_model::Input::Middle);
  }
  return {};
}

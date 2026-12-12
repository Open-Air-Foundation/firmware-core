/**
 * AirGradient OneOpenAir — Home screens
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_home_screen.h"

#include <cmath>
#include <cstdio>

namespace {

constexpr uint8_t INK = 0;   // black
constexpr uint8_t PAPER = 1; // white
constexpr int MARGIN = 4;
constexpr int HOME_TOP = 15;        // first row below the rule under the view marks
constexpr int COLUMN_HEADER_H = 21; // Summary CO2 and PM2.5 header
constexpr int FIGURES_H = 64;       // Summary CO2 and PM2.5 columns
constexpr int STRIP_HEADER_H = 14;  // Summary reading strip header
constexpr int GLANCE_FOOT_Y = 99;   // top of the glance level band

const char *const UNIT_DEG_C = "\xc2\xb0"
                               "C";
const char *const UNIT_UGM3 = "\xc2\xb5g/m\xc2\xb3";

// The plot of a trend screen; an empty plot for other screens.
const Plot &plot_of(const DisplayValues &values) {
  static const Plot EMPTY_PLOT;
  const auto *trend = std::get_if<TrendData>(&values.data);
  return trend != nullptr ? trend->plot : EMPTY_PLOT;
}

int width(u8g2_t &r) { return u8g2_GetDisplayWidth(&r); }
int height(u8g2_t &r) { return u8g2_GetDisplayHeight(&r); }
int text_width(u8g2_t &r, const char *s) { return u8g2_GetUTF8Width(&r, s); }
void text(u8g2_t &r, int x, int baseline, const char *s) { u8g2_DrawUTF8(&r, x, baseline, s); }
void text_right(u8g2_t &r, int right, int baseline, const char *s) {
  text(r, right - text_width(r, s), baseline, s);
}
void text_centre(u8g2_t &r, int cx, int baseline, const char *s) {
  text(r, cx - text_width(r, s) / 2, baseline, s);
}

// Whole number, or "-" when the value is invalid.
void format_int(char *out, size_t size, bool valid, float value) {
  if (valid) {
    std::snprintf(out, size, "%d", static_cast<int>(std::lround(value)));
  } else {
    std::snprintf(out, size, "-");
  }
}

// One mark per Home view at the top centre: the current view a filled bar,
// the others outlined squares. A rule below spans the full width.
void view_marks(u8g2_t &r, const DisplayValues &values) {
  constexpr int SIZE = 8;
  constexpr int CURRENT_W = 2 * SIZE;
  constexpr int GAP = 4;
  constexpr int TOP = 2;
  const int count = values.page_count;
  const int total_w = (count - 1) * (SIZE + GAP) + CURRENT_W;
  int x = (width(r) - total_w) / 2;
  for (int i = 0; i < count; ++i) {
    if (i == values.page) {
      u8g2_DrawBox(&r, x, TOP, CURRENT_W, SIZE);
      x += CURRENT_W + GAP;
    } else {
      u8g2_DrawFrame(&r, x, TOP, SIZE, SIZE);
      x += SIZE + GAP;
    }
  }
  u8g2_DrawBox(&r, 0, HOME_TOP - 2, width(r), 2);
}

// Filled header bar; the caller draws its text in paper colour and sets the
// colour back to ink.
void header_bar(u8g2_t &r, int x, int y, int w, int h) {
  u8g2_DrawBox(&r, x, y, w, h);
  u8g2_SetDrawColor(&r, PAPER);
}

// CO2 or PM2.5 column: a header with the name and unit, the figure below.
void figure_column(u8g2_t &r, int x, int y, int w, const char *label, const char *unit,
                   const char *value) {
  header_bar(r, x, y, w, COLUMN_HEADER_H);
  u8g2_SetFont(&r, u8g2_font_logisoso16_tr);
  text(r, x + 6, y + 18, label);
  u8g2_SetFont(&r, u8g2_font_helvB08_tf);
  text_right(r, x + w - 6, y + 15, unit);
  u8g2_SetDrawColor(&r, INK);
  u8g2_SetFont(&r, u8g2_font_logisoso38_tn);
  text_centre(r, x + w / 2, y + FIGURES_H - 3, value);
}

// Five cells across the full width, split by 2 px gaps: a header with the
// name and unit, the value centred below.
void reading_strip(u8g2_t &r, int y, const Measures &m) {
  char temp[16] = "-";
  if (m.temp_hum_a.is_temp_valid()) {
    std::snprintf(temp, sizeof(temp), "%.1f", m.temp_hum_a.temperature);
  }
  char rh[16];
  char hpa[16];
  char voc[16];
  char nox[16];
  format_int(rh, sizeof(rh), m.temp_hum_a.is_hum_valid(), m.temp_hum_a.humidity);
  format_int(hpa, sizeof(hpa), m.pressure.is_pressure_valid(), m.pressure.pressure);
  format_int(voc, sizeof(voc), m.tvoc_nox.is_tvoc_index_valid(),
             static_cast<float>(m.tvoc_nox.tvoc_index));
  format_int(nox, sizeof(nox), m.tvoc_nox.is_nox_index_valid(),
             static_cast<float>(m.tvoc_nox.nox_index));
  char temp_label[16];
  std::snprintf(temp_label, sizeof(temp_label), "TEMP %s", UNIT_DEG_C);
  const char *const labels[] = {temp_label, "RH %", "hPa", "VOC", "NOx"};
  const char *const values[] = {temp, rh, hpa, voc, nox};
  constexpr int CELLS = 5;
  constexpr int GAP = 2;
  const int w_all = width(r);
  const int h_all = height(r);
  const int cell_w = (w_all - (CELLS - 1) * GAP) / CELLS;
  for (int i = 0; i < CELLS; ++i) {
    const int x = i * (cell_w + GAP);
    const int w = i == CELLS - 1 ? w_all - x : cell_w;
    header_bar(r, x, y, w, STRIP_HEADER_H);
    u8g2_SetFont(&r, u8g2_font_helvB08_tf);
    text_centre(r, x + w / 2, y + 11, labels[i]);
    u8g2_SetDrawColor(&r, INK);
    if (i > 0) {
      u8g2_DrawBox(&r, x - GAP, y + STRIP_HEADER_H, GAP, h_all - y - STRIP_HEADER_H);
    }
    u8g2_SetFont(&r, u8g2_font_logisoso16_tr);
    text_centre(r, x + w / 2, h_all - 5, values[i]);
  }
}

void begin(u8g2_t &r) {
  u8g2_SetFontMode(&r, 1);
  u8g2_SetDrawColor(&r, INK);
}

// Name, short name and unit of a trend view.
struct TrendLabels {
  const char *name;
  const char *short_name;
  const char *unit;
};

TrendLabels trend_labels(Screen screen) {
  switch (screen) {
  case Screen::Pm25Trend:
    return {"PM2.5", "PM2.5", UNIT_UGM3};
  case Screen::TempTrend:
    return {"Temperature", "Temp", UNIT_DEG_C};
  case Screen::RhTrend:
    return {"Humidity", "RH", "%"};
  default:
    break;
  }
  return {"CO2", "CO2", "ppm"};
}

// Current reading of a trend view, in the plot's decimals, or "-".
void trend_current(char *out, size_t size, const DisplayValues &values) {
  const Measures &m = values.readings;
  switch (values.screen) {
  case Screen::Pm25Trend:
    format_int(out, size, m.pm_a.is_pm_25_valid(), m.pm_a.pm_25);
    return;
  case Screen::TempTrend:
    if (m.temp_hum_a.is_temp_valid()) {
      std::snprintf(out, size, "%.1f", m.temp_hum_a.temperature);
    } else {
      std::snprintf(out, size, "-");
    }
    return;
  case Screen::RhTrend:
    format_int(out, size, m.temp_hum_a.is_hum_valid(), m.temp_hum_a.humidity);
    return;
  default:
    break;
  }
  format_int(out, size, m.co2.is_valid(), static_cast<float>(m.co2.co2));
}

// A plot point in shown units.
float plot_value(const Plot &plot, int i) {
  return static_cast<float>(plot.points[i]) / std::pow(10.0f, plot.decimals);
}

// Lowest and highest points of a plot; false when every point is a gap.
bool plot_range(const Plot &plot, float &lo, float &hi) {
  bool any = false;
  for (int i = 0; i < plot.count; ++i) {
    if (plot.points[i] == Plot::GAP) {
      continue;
    }
    const float v = plot_value(plot, i);
    lo = any && lo < v ? lo : v;
    hi = any && hi > v ? hi : v;
    any = true;
  }
  return any;
}

void format_plot_value(char *out, size_t size, const Plot &plot, float value) {
  std::snprintf(out, size, "%.*f", plot.decimals, static_cast<double>(value));
}

// Name, "(min x max y)" and the current value with its unit. When the row
// is too wide the name falls back to its short form, then the brackets drop
// their words, then they are left out.
void trend_header(u8g2_t &r, int base, const DisplayValues &values, bool have_data, float lo,
                  float hi) {
  const TrendLabels labels = trend_labels(values.screen);
  char current[16];
  trend_current(current, sizeof(current), values);
  const int w = width(r);
  u8g2_SetFont(&r, u8g2_font_helvB08_tf);
  const int unit_w = text_width(r, labels.unit);
  text_right(r, w - MARGIN, base, labels.unit);
  u8g2_SetFont(&r, u8g2_font_logisoso16_tr);
  const int current_w = text_width(r, current);
  text_right(r, w - MARGIN - unit_w - 3, base, current);
  const int room = w - 2 * MARGIN - unit_w - 3 - current_w - 10;

  char stats[2][40] = {"", ""};
  if (have_data) {
    char a[12];
    char b[12];
    format_plot_value(a, sizeof(a), plot_of(values), lo);
    format_plot_value(b, sizeof(b), plot_of(values), hi);
    std::snprintf(stats[0], sizeof(stats[0]), "(min %s max %s)", a, b);
    std::snprintf(stats[1], sizeof(stats[1]), "(%s-%s)", a, b);
  }
  const int name_w = text_width(r, labels.name);
  const int short_w = text_width(r, labels.short_name);
  u8g2_SetFont(&r, u8g2_font_helvR08_tr);
  const int stats_w[2] = {text_width(r, stats[0]), text_width(r, stats[1])};
  const char *name = labels.short_name;
  int shown_name_w = short_w;
  const char *shown = nullptr;
  if (name_w + stats_w[0] <= room) {
    name = labels.name;
    shown_name_w = name_w;
    shown = stats[0];
  } else if (short_w + stats_w[0] <= room) {
    shown = stats[0];
  } else if (short_w + stats_w[1] <= room) {
    shown = stats[1];
  }
  u8g2_SetFont(&r, u8g2_font_logisoso16_tr);
  text(r, MARGIN, base, name);
  if (shown != nullptr) {
    u8g2_SetFont(&r, u8g2_font_helvR08_tr);
    text(r, MARGIN + shown_name_w + 4, base, shown);
  }
}

// Draws the plot points as a 2 px line, the newest at x1 and the others
// x_step apart to its left. A point after a gap starts with a square.
void plot_line(u8g2_t &r, const Plot &plot, int x1, float x_step, int bottom, float axis_lo,
               float y_scale) {
  bool have_prev = false;
  int px = 0;
  int py = 0;
  for (int i = 0; i < plot.count; ++i) {
    if (plot.points[i] == Plot::GAP) {
      have_prev = false;
      continue;
    }
    const int x = x1 - static_cast<int>((plot.count - 1 - i) * x_step + 0.5f);
    const int y = bottom - static_cast<int>((plot_value(plot, i) - axis_lo) * y_scale + 0.5f);
    if (have_prev) {
      u8g2_DrawLine(&r, px, py - 1, x, y - 1);
      u8g2_DrawLine(&r, px, py, x, y);
    } else {
      u8g2_DrawBox(&r, x, y - 1, 2, 2);
    }
    have_prev = true;
    px = x;
    py = y;
  }
}

// Writes a time before now as "-N h" for whole hours, otherwise "-N min".
void format_time_ago(char *out, size_t size, unsigned minutes) {
  if (minutes >= 60 && minutes % 60 == 0) {
    std::snprintf(out, size, "-%u h", minutes / 60);
  } else {
    std::snprintf(out, size, "-%u min", minutes);
  }
}

// Writes the uptime as days and hours, hours and minutes, or minutes.
void format_uptime(char *out, size_t size, uint32_t minutes) {
  const unsigned long days = minutes / (24 * 60);
  const unsigned long hours = (minutes / 60) % 24;
  const unsigned long mins = minutes % 60;
  if (days > 0) {
    std::snprintf(out, size, "%lu d %lu h", days, hours);
  } else if (hours > 0) {
    std::snprintf(out, size, "%lu h %02lu min", hours, mins);
  } else {
    std::snprintf(out, size, "%lu min", mins);
  }
}

} // namespace

void draw_summary_screen(u8g2_t &renderer, const DisplayValues &values) {
  begin(renderer);
  view_marks(renderer, values);
  const Measures &m = values.readings;
  char co2[16];
  char pm25[16];
  format_int(co2, sizeof(co2), m.co2.is_valid(), static_cast<float>(m.co2.co2));
  format_int(pm25, sizeof(pm25), m.pm_a.is_pm_25_valid(), m.pm_a.pm_25);
  const int w = width(renderer);
  const int half = (w - 2) / 2;
  figure_column(renderer, 0, HOME_TOP, half, "CO2", "ppm", co2);
  figure_column(renderer, half + 2, HOME_TOP, w - half - 2, "PM2.5", UNIT_UGM3, pm25);
  u8g2_DrawBox(&renderer, half, HOME_TOP + COLUMN_HEADER_H, 2, FIGURES_H - COLUMN_HEADER_H);
  reading_strip(renderer, HOME_TOP + FIGURES_H + 1, m);
}

void draw_glance_screen(u8g2_t &renderer, const DisplayValues &values) {
  constexpr int VALUE_BASE = 92;
  constexpr int LABEL_BASE = 58; // name top level with the top of a 58 px figure
  begin(renderer);
  view_marks(renderer, values);
  const Measures &m = values.readings;
  const bool co2 = values.screen == Screen::Co2Glance;
  const char *label = co2 ? "CO2" : "PM2.5";
  const char *unit = co2 ? "ppm" : UNIT_UGM3;
  const bool valid = co2 ? m.co2.is_valid() : m.pm_a.is_pm_25_valid();
  char value[16];
  format_int(value, sizeof(value), valid, co2 ? static_cast<float>(m.co2.co2) : m.pm_a.pm_25);

  u8g2_SetFont(&renderer, u8g2_font_logisoso24_tr);
  const int label_w = text_width(renderer, label);
  text(renderer, MARGIN, LABEL_BASE, label);
  u8g2_SetFont(&renderer, u8g2_font_helvB12_tf);
  const int unit_w = text_width(renderer, unit);
  text(renderer, MARGIN, VALUE_BASE, unit);

  const int w = width(renderer);
  const int area_x = MARGIN + (label_w > unit_w ? label_w : unit_w) + 8;
  const int area_cx = area_x + (w - MARGIN - area_x) / 2;
  u8g2_SetFont(&renderer, u8g2_font_logisoso58_tn);
  if (text_width(renderer, value) > w - MARGIN - area_x) {
    u8g2_SetFont(&renderer, u8g2_font_logisoso38_tn);
  }
  text_centre(renderer, area_cx, VALUE_BASE, value);

  const auto *glance = std::get_if<GlanceData>(&values.data);
  const char *level_text = glance != nullptr ? glance->level : "";
  if (!valid || level_text[0] == '\0') {
    u8g2_DrawBox(&renderer, MARGIN, GLANCE_FOOT_Y, w - 2 * MARGIN, 2);
    return;
  }
  // Level name in capitals, in paper colour on a filled band.
  char level[24];
  size_t i = 0;
  for (; level_text[i] != '\0' && i + 1 < sizeof(level); ++i) {
    const char c = level_text[i];
    level[i] = c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
  }
  level[i] = '\0';
  u8g2_DrawBox(&renderer, 0, GLANCE_FOOT_Y, w, height(renderer) - GLANCE_FOOT_Y);
  u8g2_SetDrawColor(&renderer, PAPER);
  u8g2_SetFont(&renderer, u8g2_font_helvB12_tf);
  // A name wider than the value area is centred on the panel instead.
  const int level_cx = text_width(renderer, level) > w - MARGIN - area_x ? w / 2 : area_cx;
  text_centre(renderer, level_cx, height(renderer) - 6, level);
  u8g2_SetDrawColor(&renderer, INK);
}

void draw_trend_screen(u8g2_t &renderer, const DisplayValues &values) {
  constexpr int LABEL_BASE = HOME_TOP + 18;
  constexpr int X0 = 30;
  constexpr int Y0 = LABEL_BASE + 6;
  constexpr int Y1 = 109; // axis 2 px above the time labels
  constexpr int TICKS = 5;
  begin(renderer);
  view_marks(renderer, values);
  const Plot &plot = plot_of(values);
  float lo = 0;
  float hi = 0;
  const bool have_data = plot_range(plot, lo, hi);
  trend_header(renderer, LABEL_BASE, values, have_data, lo, hi);

  const int w = width(renderer);
  const int h = height(renderer);
  const int x1 = w - MARGIN - 1;
  u8g2_DrawVLine(&renderer, X0, Y0, Y1 - Y0 + 1);
  u8g2_DrawHLine(&renderer, X0, Y1, x1 - X0 + 1);
  for (int x = X0 + 4; x <= x1; x += 4) {
    u8g2_DrawPixel(&renderer, x, Y0);
    u8g2_DrawPixel(&renderer, x, (Y0 + Y1) / 2);
  }
  u8g2_SetFont(&renderer, u8g2_font_helvR08_tr);
  for (int i = 0; i < TICKS; ++i) {
    const int x = X0 + i * (x1 - X0) / (TICKS - 1);
    if (i == TICKS - 1) {
      text_right(renderer, x, h - 2, "now");
      continue;
    }
    char tick[12];
    format_time_ago(tick, sizeof(tick), plot.span_min * (TICKS - 1 - i) / (TICKS - 1));
    if (i == 0) {
      text(renderer, x, h - 2, tick);
      continue;
    }
    u8g2_DrawVLine(&renderer, x, Y1 - 3, 3);
    for (int y = Y0 + 4; y < Y1 - 3; y += 4) {
      u8g2_DrawPixel(&renderer, x, y);
    }
    text_centre(renderer, x, h - 2, tick);
  }

  if (!have_data) {
    u8g2_SetFont(&renderer, u8g2_font_helvB12_tf);
    text_centre(renderer, (X0 + x1) / 2, (Y0 + Y1) / 2 + 5, "Collecting data");
    return;
  }
  // Axis limits: the range rounded out to multiples of the axis step.
  const float step = plot.axis_step;
  const float axis_lo = std::floor(lo / step) * step;
  float axis_hi = std::ceil(hi / step) * step;
  if (axis_hi - axis_lo < step) {
    axis_hi = axis_lo + step;
  }
  char limit[16];
  std::snprintf(limit, sizeof(limit), "%.0f", static_cast<double>(axis_hi));
  text_right(renderer, X0 - 3, Y0 + 7, limit);
  std::snprintf(limit, sizeof(limit), "%.0f", static_cast<double>(axis_lo));
  text_right(renderer, X0 - 3, Y1, limit);

  const float x_step = static_cast<float>(x1 - X0 - 2) / (Plot::POINTS - 1);
  const float y_scale = static_cast<float>(Y1 - 2 - Y0) / (axis_hi - axis_lo);
  plot_line(renderer, plot, x1, x_step, Y1 - 2, axis_lo, y_scale);
}

void draw_system_screen(u8g2_t &renderer, const DisplayValues &values) {
  constexpr int FIRST_BASE = HOME_TOP + 12;
  constexpr int ROW_H = 15;
  constexpr int ROWS = 6;
  begin(renderer);
  view_marks(renderer, values);
  char uptime[24];
  const auto *system = std::get_if<SystemData>(&values.data);
  const SystemData empty_system;
  const SystemData &data = system != nullptr ? *system : empty_system;
  format_uptime(uptime, sizeof(uptime), data.uptime_min);
  const DeviceInfo &device = data.device;
  const char *const rows[ROWS][2] = {
      {"S/N", device.serial}, {"Model", device.model},           {"Firmware", device.firmware},
      {"Uptime", uptime},     {"Last reset", device.last_reset}, {"Sensors", data.sensors},
  };
  const int w = width(renderer);
  for (int i = 0; i < ROWS; ++i) {
    const int base = FIRST_BASE + i * ROW_H;
    u8g2_SetFont(&renderer, u8g2_font_helvR08_tr);
    const int label_w = text_width(renderer, rows[i][0]);
    text(renderer, MARGIN, base, rows[i][0]);
    u8g2_SetFont(&renderer, u8g2_font_helvB08_tf);
    const char *value = rows[i][1][0] != '\0' ? rows[i][1] : "-";
    const int value_w = text_width(renderer, value);
    text_right(renderer, w - MARGIN, base, value);
    // Dot leader from the label to the value.
    for (int x = MARGIN + label_w + 6; x <= w - MARGIN - value_w - 6; x += 3) {
      u8g2_DrawPixel(&renderer, x, base);
    }
  }
}

/**
 * AirGradient OneOpenAir — UI model
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_ui_model.h"

namespace ui_model {
namespace {

constexpr const char *FRONTLIGHT_NAMES[FRONTLIGHT_LEVELS] = {"Off", "Low", "Med", "High"};
constexpr const char *REFRESH_NAMES[REFRESH_COUNT] = {"5 s", "15 s", "30 s", "1 min"};
constexpr const char *SPAN_NAMES[SPAN_COUNT] = {"1 h", "24 h", "7 d"};
constexpr const char *LED_MODE_NAMES[LED_MODE_COUNT] = {"Off", "CO2", "PM2.5", "GO IAQS"};
constexpr const char *LED_LEVEL_NAMES[LED_LEVEL_COUNT] = {"Low", "Med", "High", "Max"};
constexpr const char *PAD_LED_NAMES[PAD_LED_COUNT] = {"Always on", "10 s", "30 s", "60 s"};
constexpr const char *ABC_NAMES[ABC_COUNT] = {"1 day",   "8 days",   "30 days",
                                              "90 days", "180 days", "Off"};

Redraw change(Item item, Settings &s) {
  switch (item) {
  case Item::Frontlight:
    s.frontlight = static_cast<uint8_t>((s.frontlight + 1) % FRONTLIGHT_LEVELS);
    return Redraw::Partial;
  case Item::LedBar:
    s.led_mode = static_cast<uint8_t>((s.led_mode + 1) % LED_MODE_COUNT);
    return Redraw::Partial;
  case Item::LedLevel:
    s.led_level = static_cast<uint8_t>((s.led_level + 1) % LED_LEVEL_COUNT);
    return Redraw::Partial;
  case Item::Alert:
    s.alert = !s.alert;
    return Redraw::Partial;
  case Item::TempUnit:
    s.fahrenheit = !s.fahrenheit;
    return Redraw::Partial;
  case Item::Refresh:
    s.refresh_idx = static_cast<uint8_t>((s.refresh_idx + 1) % REFRESH_COUNT);
    return Redraw::Partial;
  case Item::PlotSpan:
    s.span_idx = static_cast<uint8_t>((s.span_idx + 1) % SPAN_COUNT);
    return Redraw::Partial;
  case Item::Theme:
    s.dark = !s.dark;
    return Redraw::Full; // every pixel flips; a partial refresh would ghost
  case Item::Layout:
    s.minimal = !s.minimal;
    return Redraw::Fast; // the legend changes shape
  case Item::Wifi:
    s.offline = !s.offline;
    return Redraw::Partial;
  case Item::Cloud:
    s.cloud = !s.cloud;
    return Redraw::Partial;
  case Item::PadLeds:
    s.pad_led_idx = static_cast<uint8_t>((s.pad_led_idx + 1) % PAD_LED_COUNT);
    return Redraw::Partial;
  case Item::Co2Abc:
    s.abc_idx = static_cast<uint8_t>((s.abc_idx + 1) % ABC_COUNT);
    return Redraw::Partial;
  case Item::PmUnit:
    s.us_aqi = !s.us_aqi;
    return Redraw::Partial;
  default:
    return Redraw::None;
  }
}

} // namespace

int item_count(const State &state) {
  switch (state.group) {
  case Group::Display:
    return DISPLAY_COUNT;
  case Group::Network:
    return NETWORK_COUNT;
  case Group::Maintenance:
    return MAINTENANCE_COUNT;
  default:
    return MAIN_COUNT;
  }
}

Item item_at(const State &state, int index) {
  const int i = wrap(index, 0, item_count(state));
  switch (state.group) {
  case Group::Display:
    return DISPLAY_ITEMS[i];
  case Group::Network:
    return NETWORK_ITEMS[i];
  case Group::Maintenance:
    return MAINTENANCE_ITEMS[i];
  default:
    return MAIN_ITEMS[i];
  }
}

const char *group_title(const State &state) {
  switch (state.group) {
  case Group::Display:
    return "Display";
  case Group::Network:
    return "Network";
  case Group::Maintenance:
    return "Maintenance";
  default:
    return "Settings";
  }
}

int wrap(int item, int offset, int count) { return ((item + offset) % count + count) % count; }

bool view_shown(View view, const Settings &s) {
  return view != View::Score || s.led_mode == LED_MODE_GO_IAQS;
}

View wrap_view(View view, int offset, const Settings &s) {
  const int n = VIEW_COUNT;
  const int dir = offset < 0 ? -1 : 1;
  int v = static_cast<int>(view);
  for (int left = offset < 0 ? -offset : offset; left > 0; --left) {
    do {
      v = ((v + dir) % n + n) % n;
    } while (!view_shown(static_cast<View>(v), s));
  }
  return static_cast<View>(v);
}

Result handle(State &state, Input input) {
  Result r;
  if (input == Input::Hold) {
    if (state.screen == Screen::Home) {
      // On Home: back to the first view (Summary), refreshing the whole panel
      // to clear ghosting.
      state.view = View::Summary;
      r.redraw = Redraw::Full;
      return r;
    }
    if (state.screen == Screen::TouchTest) {
      state.screen = Screen::Settings;
      r.redraw = Redraw::Fast;
      return r;
    }
    r.close_portal = state.screen == Screen::WifiSetup;
    state.screen = Screen::Home;
    r.redraw = Redraw::Fast;
    return r;
  }
  if (state.screen == Screen::Home) {
    if (input == Input::Middle) {
      state.screen = Screen::Settings;
      state.item = 0;
      state.group = Group::Main;
    } else {
      state.view = wrap_view(state.view, input == Input::Right ? 1 : -1, state.settings);
    }
    r.redraw = Redraw::Fast;
    return r;
  }
  if (state.screen == Screen::Settings && (input == Input::Left || input == Input::Right)) {
    state.item = wrap(state.item, input == Input::Right ? 1 : -1, item_count(state));
    r.redraw = Redraw::Partial;
    return r;
  }
  if (state.screen == Screen::WifiSetup) {
    if (input == Input::Middle) {
      state.screen = Screen::Settings;
      r.close_portal = true;
    } else {
      state.setup_hotspot = !state.setup_hotspot;
      r.switch_portal = !state.settings.offline;
    }
    r.redraw = Redraw::Fast;
    return r;
  }
  if (state.screen == Screen::TouchTest) {
    const int pad = input == Input::Left ? 0 : input == Input::Middle ? 1 : 2;
    ++state.touch_counts[pad];
    r.redraw = Redraw::Partial;
    return r;
  }
  if (state.screen == Screen::Status) {
    if (input == Input::Middle) {
      state.screen = Screen::Settings;
      r.leave_calibration = state.status_item == Item::Co2Calibration;
      r.redraw = Redraw::Fast;
    }
    return r;
  }
  if (state.screen == Screen::Confirm) {
    if (input != Input::Middle) {
      state.confirm_yes = input == Input::Right;
      r.redraw = Redraw::Partial;
      return r;
    }
    state.screen = Screen::Settings;
    r.redraw = Redraw::Fast;
    if (!state.confirm_yes) {
      return r;
    }
    switch (state.confirm_item) {
    case Item::Co2Calibration:
    case Item::FirmwareUpdate:
      state.screen = Screen::Status;
      state.status_item = state.confirm_item;
      r.start_calibration = state.confirm_item == Item::Co2Calibration;
      r.start_update = state.confirm_item == Item::FirmwareUpdate;
      break;
    case Item::FactoryReset:
      r.factory_reset = true;
      break;
    default: {
      const Redraw redraw = change(state.confirm_item, state.settings);
      r.settings_changed = redraw != Redraw::None;
      if (redraw == Redraw::Full) {
        r.redraw = Redraw::Full;
      }
      r.restart = state.confirm_item == Item::Wifi;
      break;
    }
    }
    return r;
  }
  if (state.screen == Screen::SetupChoice) {
    if (input != Input::Middle) {
      state.setup_hotspot = input == Input::Right;
      r.redraw = Redraw::Partial;
      return r;
    }
    state.screen = Screen::WifiSetup;
    r.open_portal = !state.settings.offline;
    r.redraw = Redraw::Fast;
    return r;
  }
  const Item item = item_at(state, state.item);
  if (needs_confirm(item)) {
    state.screen = Screen::Confirm;
    state.confirm_item = item;
    state.confirm_yes = false;
    r.redraw = Redraw::Fast;
    return r;
  }
  if (item == Item::WifiSetup) {
    state.screen = Screen::SetupChoice;
    state.setup_hotspot = false;
    r.redraw = Redraw::Fast;
    return r;
  }
  if (item == Item::Exit) {
    state.screen = Screen::Home;
    r.redraw = Redraw::Fast;
    return r;
  }
  if (item == Item::Display || item == Item::Network || item == Item::Maintenance) {
    state.group = item == Item::Display   ? Group::Display
                  : item == Item::Network ? Group::Network
                                          : Group::Maintenance;
    state.item = 0;
    r.redraw = Redraw::Fast;
    return r;
  }
  if (item == Item::Back) {
    // Back lands on the item that opened the group.
    const Item opener = state.group == Group::Display   ? Item::Display
                        : state.group == Group::Network ? Item::Network
                                                        : Item::Maintenance;
    state.group = Group::Main;
    state.item = 0;
    for (int i = 0; i < MAIN_COUNT; ++i) {
      if (MAIN_ITEMS[i] == opener) {
        state.item = i;
      }
    }
    r.redraw = Redraw::Fast;
    return r;
  }
  if (item == Item::TouchTest) {
    state.screen = Screen::TouchTest;
    state.touch_counts[0] = state.touch_counts[1] = state.touch_counts[2] = 0;
    r.redraw = Redraw::Fast;
    return r;
  }
  r.redraw = change(item, state.settings);
  r.settings_changed = r.redraw != Redraw::None;
  if (!view_shown(state.view, state.settings)) {
    state.view = View::Summary;
  }
  return r;
}

bool needs_confirm(Item item) {
  return item == Item::Wifi || item == Item::Cloud || item == Item::Layout ||
         item == Item::Co2Calibration || item == Item::FirmwareUpdate || item == Item::FactoryReset;
}

const char *confirm_question(Item item, const Settings &s) {
  switch (item) {
  case Item::Wifi:
    return s.offline ? "Go online?" : "Go offline?";
  case Item::Cloud:
    return s.cloud ? "Disable cloud?" : "Enable cloud?";
  case Item::Layout:
    return s.minimal ? "Switch to Full layout?" : "Switch to Simple layout?";
  case Item::Co2Calibration:
    return "Calibrate CO2?";
  case Item::FirmwareUpdate:
    return "Check for update?";
  case Item::FactoryReset:
    return "Factory reset?";
  default:
    return "";
  }
}

const char *confirm_detail(Item item, const Settings &s) {
  switch (item) {
  case Item::Wifi:
    return s.offline ? "WiFi and cloud on. The monitor restarts."
                     : "WiFi and cloud off. The monitor restarts.";
  case Item::Cloud:
    return s.cloud ? "Readings stay on this monitor." : "Readings go to AirGradient.";
  case Item::Layout:
    return s.minimal ? "Names and units on every view." : "Less text, larger figures.";
  case Item::Co2Calibration:
    return "Put it outdoors; it starts after 60 s.";
  case Item::FirmwareUpdate:
    return s.offline ? "Needs WiFi: the monitor is offline." : "Restarts if a new one is found.";
  case Item::FactoryReset:
    return "Erases WiFi and settings, then restarts.";
  default:
    return "";
  }
}

const char *item_name(Item item) {
  switch (item) {
  case Item::Exit:
    return "Exit";
  case Item::Frontlight:
    return "Frontlight";
  case Item::LedBar:
    return "LED bar";
  case Item::LedLevel:
    return "LED brightness";
  case Item::Alert:
    return "Unhealthy alert";
  case Item::TempUnit:
    return "Temp unit";
  case Item::Refresh:
    return "Update every";
  case Item::PlotSpan:
    return "Graph range";
  case Item::Theme:
    return "Theme";
  case Item::Layout:
    return "Layout";
  case Item::Display:
    return "Display";
  case Item::Wifi:
    return "Connection";
  case Item::Cloud:
    return "Cloud";
  case Item::WifiSetup:
    return "WiFi setup";
  case Item::PadLeds:
    return "Pad light";
  case Item::Network:
    return "Network";
  case Item::Maintenance:
    return "Maintenance";
  case Item::Back:
    return "Settings";
  case Item::TouchTest:
    return "Touch test";
  case Item::Co2Calibration:
    return "CO2 calibration";
  case Item::FirmwareUpdate:
    return "Firmware update";
  case Item::FactoryReset:
    return "Factory reset";
  case Item::Co2Abc:
    return "CO2 ABC";
  case Item::PmUnit:
    return "PM unit";
  default:
    return "";
  }
}

const char *item_value(Item item, const Settings &s) {
  switch (item) {
  case Item::Exit:
    return "";
  case Item::Frontlight:
    return FRONTLIGHT_NAMES[s.frontlight % FRONTLIGHT_LEVELS];
  case Item::LedBar:
    return LED_MODE_NAMES[s.led_mode % LED_MODE_COUNT];
  case Item::LedLevel:
    return LED_LEVEL_NAMES[s.led_level % LED_LEVEL_COUNT];
  case Item::Alert:
    return s.alert ? "On" : "Off";
  case Item::TempUnit:
    return s.fahrenheit ? "\xc2\xb0"
                          "F"
                        : "\xc2\xb0"
                          "C";
  case Item::Refresh:
    return REFRESH_NAMES[s.refresh_idx % REFRESH_COUNT];
  case Item::PlotSpan:
    return SPAN_NAMES[s.span_idx % SPAN_COUNT];
  case Item::Theme:
    return s.dark ? "Dark" : "Light";
  case Item::Layout:
    return s.minimal ? "Simple" : "Full";
  case Item::Wifi:
    return s.offline ? "Offline" : "Online";
  case Item::Cloud:
    return s.cloud ? "On" : "Off";
  case Item::WifiSetup:
  case Item::TouchTest:
    return "Open";
  case Item::PadLeds:
    return PAD_LED_NAMES[s.pad_led_idx % PAD_LED_COUNT];
  case Item::Co2Abc:
    return ABC_NAMES[s.abc_idx % ABC_COUNT];
  case Item::PmUnit:
    return s.us_aqi ? "US AQI" : "\xc2\xb5g/m\xc2\xb3";
  case Item::Co2Calibration:
    return "Start";
  case Item::FirmwareUpdate:
    return "Check";
  case Item::FactoryReset:
    return "";
  default:
    return "";
  }
}

} // namespace ui_model

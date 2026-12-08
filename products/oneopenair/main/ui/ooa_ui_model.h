/**
 * AirGradient OneOpenAir — UI model
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_UI_MODEL_H
#define OOA_UI_MODEL_H

#include <cstdint>

#include "ooa_ui_settings.h"

// Screen state and pad handling, free of hardware so it can be host-tested.
namespace ui_model {

enum class Screen : uint8_t { Home, Settings, SetupChoice, WifiSetup, Confirm, Status, TouchTest };
// Hold: the middle pad kept touched for UIManager::kHoldMs.
enum class Input : uint8_t { Left, Middle, Right, Hold };

// Settings items. The carousel shows kMainItems, or the items of the group
// opened from it (Display, Network, Maintenance).
enum class Item : uint8_t {
  Exit,
  Frontlight,
  LedBar,
  LedLevel,
  Alert, // blink and show Summary when CO2 or PM2.5 turns unhealthy
  TempUnit,
  Refresh,
  PlotSpan,
  Theme,
  Layout, // Full or Simple
  Wifi,   // Online, or Offline (WiFi and cloud off), shown as Connection
  Cloud,  // AirGradient server connection
  WifiSetup,
  PadLeds,        // pad LED timeout: Always, 10 s, 30 s, 60 s
  Display,        // opens the Display items
  Network,        // opens the Network items
  Maintenance,    // opens the Maintenance items
  Back,           // leaves a group for the main items; shown as "Settings"
  TouchTest,      // counts the touches of each pad
  Co2Calibration, // baseline calibration to 400 ppm
  FirmwareUpdate, // update check now
  FactoryReset,   // erases WiFi and settings, then restarts
  Co2Abc,         // S8 automatic baseline calibration period
  PmUnit,         // PM2.5 in ug/m3 or US AQI
  Count
};
inline constexpr int kItemCount = static_cast<int>(Item::Count);

// Carousel order of the main Settings items and of each group.
inline constexpr Item kMainItems[] = {Item::Exit, Item::Display, Item::Network, Item::Maintenance};
inline constexpr Item kDisplayItems[] = {
    Item::Back,    Item::Theme, Item::Layout,   Item::Frontlight, Item::LedBar,  Item::LedLevel,
    Item::PadLeds, Item::Alert, Item::TempUnit, Item::PmUnit,     Item::Refresh, Item::PlotSpan};
inline constexpr Item kNetworkItems[] = {Item::Back, Item::WifiSetup, Item::Wifi, Item::Cloud};
inline constexpr Item kMaintenanceItems[] = {Item::Back,           Item::FirmwareUpdate,
                                             Item::Co2Calibration, Item::Co2Abc,
                                             Item::TouchTest,      Item::FactoryReset};
inline constexpr int kMainCount = sizeof(kMainItems) / sizeof(kMainItems[0]);
inline constexpr int kDisplayCount = sizeof(kDisplayItems) / sizeof(kDisplayItems[0]);
inline constexpr int kNetworkCount = sizeof(kNetworkItems) / sizeof(kNetworkItems[0]);
inline constexpr int kMaintenanceCount = sizeof(kMaintenanceItems) / sizeof(kMaintenanceItems[0]);

// The carousel shown on the Settings screen.
enum class Group : uint8_t { Main, Display, Network, Maintenance };

// Home views, in scroll order.
enum class View : uint8_t {
  Summary,
  Score, // GO IAQS Score
  Co2,
  Pm25,
  Co2Trend,
  Pm25Trend,
  TempTrend,
  RhTrend,
  System,
  Count
};
inline constexpr int kViewCount = static_cast<int>(View::Count);

// How the panel should be updated after an input.
enum class Redraw : uint8_t { None, Partial, Fast, Full };

struct State {
  Screen screen = Screen::Home;
  View view = View::Summary;      // Home view, kept while Settings is open
  int item = 0;                   // centre slot of the carousel, index into its list
  Group group = Group::Main;      // the carousel shown
  bool setup_hotspot = false;     // WiFi setup over the hotspot, else over BLE (app);
                                  // also the choice on the SetupChoice page
  Item confirm_item = Item::Exit; // the change the Confirm page asks about
  bool confirm_yes = false;       // Yes highlighted, else No
  Item status_item = Item::Exit;  // the action the Status page follows
  int touch_counts[3] = {};       // Touch test: left, middle, right
  Settings settings;
};

struct Result {
  Redraw redraw = Redraw::None;
  bool settings_changed = false;
  bool open_portal = false;       // start WiFi setup (State::setup_hotspot picks how)
  bool close_portal = false;      // stop it
  bool switch_portal = false;     // stop it and start the other way
  bool restart = false;           // offline mode changed: save and restart
  bool start_calibration = false; // start a CO2 baseline calibration
  bool leave_calibration = false; // left its Status page: cancel it if still waiting
  bool start_update = false;      // check for a firmware update now
  bool factory_reset = false;     // erase WiFi and settings, then restart
};

// Home: left / right step through the views and wrap around; middle opens
// Settings. Settings: left / right scroll the carousel and wrap around; middle
// changes the centre item's value, returns to the Home view on Exit, opens
// the Display, Network or Maintenance items (Back returns to the main ones), or opens
// a page to choose App or Hotspot on WiFi setup: left picks App (the
// default), right Hotspot, middle opens the WiFi setup page that way (nothing
// opens in offline mode). On that page left / right switch between the app
// and the hotspot, middle closes setup and returns to Settings. Changing
// offline mode asks for a restart. WiFi, Cloud and Layout ask first on a Confirm
// page: left picks No (the default), right picks Yes, middle applies the
// choice and returns to Settings. CO2 calibration and Firmware update ask the
// same way, then open a Status page that follows the action; middle there
// returns to Settings while the action goes on. Factory reset asks, then
// resets. Touch test opens a page that counts each pad's touches; Hold leaves
// it for Settings. Pages opened from a group return to it. Hold
// on any other page goes back to the Home view (closing WiFi setup, dropping
// an open Confirm); Hold on Home goes back to the first view (Summary) with a
// full refresh.
Result handle(State &state, Input input);

// True for the items that change only after a Confirm page.
bool needs_confirm(Item item);

// Question and detail line of the Confirm page for `item` with the current
// settings, e.g. "Enable offline mode?" / "WiFi and cloud off. The monitor
// restarts.".
const char *confirm_question(Item item, const Settings &s);
const char *confirm_detail(Item item, const Settings &s);

// Number of items in the carousel shown, and the item at `index` of it.
int item_count(const State &state);
// Title of the carousel shown: "Settings", "Display", "Network" or "Maintenance".
const char *group_title(const State &state);
Item item_at(const State &state, int index);

// Item index offset steps from `item`, wrapped into a carousel of `count`.
int wrap(int item, int offset, int count);

// Whether a Home view is in the scroll order. Score is only there while the
// LED bar shows GO IAQS, as is the score on Summary.
bool view_shown(View view, const Settings &s);

// View offset steps from `view`, wrapped into the Home views shown.
View wrap_view(View view, int offset, const Settings &s);

const char *item_name(Item item);
// Current value text of an item ("Med", "\xc2\xb0" "C", "30 s", ...); empty
// for Exit, Factory reset, Back and the groups, which show their name only.
const char *item_value(Item item, const Settings &s);

} // namespace ui_model

#endif // OOA_UI_MODEL_H

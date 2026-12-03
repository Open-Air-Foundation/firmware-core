#ifndef GO_DISPLAY_H
#define GO_DISPLAY_H

#include <atomic>
#include <cstdint>

#include "go_display_geometry.h"
#include "go_display_refresh.h"
#include "go_types.h"
#include "measures_types.h"
#include "rtos.h"
#include "services/provisioning_qr.h"

// ---------------------------------------------------------------------------
// Host-compatible types (no ESP-IDF dependency)
// ---------------------------------------------------------------------------

enum class Screen : uint8_t {
  Home,
  MainMenu,
  TrackingMenu,
  Settings,
  WifiSettings,
  Operations,
  DisplayTouch,
  SettingsChoice,
  TagList,
  About,
  Confirm,
  ShutdownUser,           ///< Goodbye screen for user-initiated power-off
  ShutdownDischarge,      ///< Safety-trip shutdown — battery critically low (OverDischarge)
  ShutdownTemperature,    ///< Safety-trip shutdown — battery overheated
  ShutdownTemperatureLow, ///< Safety-trip shutdown — battery temperature too low
  PairingPasskey,         ///< Shows 6-digit BLE pairing passkey
  Provisioning,           ///< Stationary Wi-Fi provisioning page (QR + status + actions)
  ProvisioningConfirm,    ///< Yes/No confirmation overlay for Provisioning actions
  Info,                   ///< Generic single-text presentation surface (bring-up narration, etc.)
  GettingStarted,         ///< One-time first-boot guide (setup QR + single action row)
  HardwareTest,           ///< Hardware Test submenu (diagnostics, FG learning, melody preview)
  PeripheralTest,         ///< Guided actuator steps + bulk AQ sensor test + summary
  GpsTest,                ///< Live GPS status: TTFF, fix, satellites, HDOP, position, UTC
  AccelTest,              ///< Live accelerometer: WHO_AM_I, X/Y/Z, magnitude, pass/fail

  // --- Fuel-gauge learning (factory path) ---
  FgLearnCharging,   ///< Learning: charging to full
  FgLearnResting,    ///< Learning: charge off, capturing OCV1
  FgLearnUnplug,     ///< Learning: unplug charger to discharge
  DischargeComplete, ///< Learning: EDV reached, final frame before ship
  FgLearnVerifying,  ///< Learning: re-plugged, checking pass criteria
  FgLearnComplete,   ///< Learning: verified pass (terminal)
  FgLearnFailed,     ///< Learning: rejected (terminal, sticky)
  ShutdownCharging,  ///< USB-powered cold boot; application remains off
  ShutdownCharged,   ///< Charging-only mode; charger reports charge complete
  TrackingStatus,    ///< Read-only current-session and GPS details
};

inline constexpr uint8_t MAX_LIST_ROWS = 10;

// More frequent PM operation heats the enclosure enough to bias ambient T/RH.
inline constexpr int DISPLAY_TEMP_HUM_MIN_INTERVAL_SECONDS = 300;
inline constexpr uint8_t DISPLAY_CHART_BUF_SIZE = 16;

inline constexpr bool display_temp_hum_for_interval(int interval_seconds) {
  return interval_seconds >= DISPLAY_TEMP_HUM_MIN_INTERVAL_SECONDS;
}

struct ListRow {
  char text[48];
  bool disabled = false;
};

// ---------------------------------------------------------------------------
// Fuel-gauge learning dashboard (factory path)
// ---------------------------------------------------------------------------

/// Compile-time design capacity used for the FCC-drift label (avoids a
/// per-paint read). Confirm against the configured cell on the shipped board.
inline constexpr uint16_t FG_LEARNING_DESIGN_CAPACITY_MAH = 2000;

/// Full-refresh heartbeat for the learning dashboard. The runner also paints
/// on every stage transition.
inline constexpr uint32_t FG_LEARNING_DISPLAY_REFRESH_MS = 60000; // 60 s

/// Host-safe aggregate built directly by FgLearningRunner (no UIManager) and
/// rendered by DisplayService::_draw_fg_learning_dashboard().
struct FgLearningDashboardData {
  bool valid = false; ///< false -> render "FG: NO DATA"
  uint8_t cycle = 0;  ///< 1-based current cycle
  uint8_t cycle_target = 0;
  uint8_t soc_pct = 0;
  uint16_t voltage_mv = 0;
  int16_t current_ma = 0; ///< signed: + charging, - discharging
  uint16_t remaining_mah = 0;
  uint16_t full_charge_mah = 0;
  uint16_t design_capacity_mah = 0;
  float temperature_c = 0.0f;
  bool flag_fc = false;
  bool flag_chg = false;
  bool flag_dsg = false;
  bool qmax_up = false;
  bool res_up = false;
  bool ocv_taken = false;
  uint16_t charge_current_ma = 0;      ///< programmed ICHG
  uint8_t bms_charging_state = 0;      ///< BmsChargingState raw enum value
  uint32_t stage_elapsed_ms = 0;       ///< wall-clock in the current stage (this boot)
  bool external_input_present = false; ///< charger plugged (drives Unplug vs Discharging banner)
  const char *fail_reason = nullptr;   ///< static string; shown on Failed/Complete, nullptr if none
};

struct BatteryStatus {
  uint8_t pct = 0xFF; // 0xFF = no data
  bool is_charging = false;
  bool is_plugged_in = false;
};

struct ConnectivityStatus {
  bool ble_enabled = false;
  bool ble_connected = false;
  bool wifi_enabled = false;
  bool wifi_connected = false;
  bool gps_enabled = false;
  bool gps_fix = false;
};

struct DisplayHeader {
  BatteryStatus battery{};
  // Preserve the display's startup default; BuildContext supplies runtime state.
  ConnectivityStatus connectivity{.gps_enabled = true};
  bool locked = true;
  TrackingState tracking_state = TrackingState::Idle;
  bool datetime_valid = false;
  bool logging_active = false;
};

struct DisplayPreferences {
  bool use_fahrenheit = false;
  bool use_feet = false;
  bool pm_use_usaqi = false;
};

struct DisplayReadings {
  // Corrected sensor readings (channel A), before display-unit conversion.
  int co2_ppm = MeasuresInvalid::CO2;
  float pm25_ugm3 = MeasuresInvalid::PM;
  float temperature_c = MeasuresInvalid::TEMPERATURE;
  float humidity_pct = MeasuresInvalid::HUMIDITY;
  int tvoc_index = MeasuresInvalid::TVOC;
  int nox_index = MeasuresInvalid::NOX;
  float pressure_hpa = MeasuresInvalid::PRESSURE;
  float altitude_m = MeasuresInvalid::ALTITUDE;
};

struct DisplayChartData {
  /// Borrowed samples; the caller owns the buffer through display submission.
  const float *samples = nullptr;
  uint8_t count = 0;
  float min = 0.0f;
  float max = 0.0f;
};

struct HomeContent {
  DisplayReadings readings{};
  bool display_off = false;
  Metric active_metric = Metric::None;
  bool show_temp_hum = true;
  Metric pinned_chart = Metric::Pm25;
  DisplayChartData chart{};
};

struct ListContent {
  // Row text is owned by the frame, unlike the borrowed text below.
  ListRow rows[MAX_LIST_ROWS] = {};
  uint8_t row_count = 0;
  /// Row selection, or No/Yes button index (0/1) on ProvisioningConfirm.
  uint8_t selected_row = 0;
  bool show_separator_after_back = false;
};

struct AboutContent {
  // Borrowed identity strings, owned by UIManager or static storage.
  const char *title = nullptr;
  const char *firmware = nullptr;
  const char *serial = nullptr;
  const char *hardware = nullptr;
};

struct ProvisioningContent {
  /// Borrowed, already-formatted status/instructions from UIManager.
  const char *status = nullptr;
  uint8_t transport = 0; ///< ProvisioningTransport value
  /// Borrowed captive-portal credentials. Null -> renderer placeholder.
  const char *ap_ssid = nullptr;
  const char *ap_password = nullptr;
};

/// Values needed to render a frame. Borrowed pointers must remain valid and
/// unchanged until init/update/update_sync returns. Submit before rebuilding
/// UI-owned backing buffers; the display worker consumes the rendered pixels.
struct DisplayValues {
  Screen screen = Screen::Home;
  DisplayHeader header{};
  DisplayPreferences preferences{};
  HomeContent home{};
  ListContent list{};
  AboutContent about{};
  ProvisioningContent provisioning{};

  /// Borrowed snackbar text; null/empty hides the message.
  const char *snackbar_text = nullptr;
  /// Borrowed ASCII text for Info; newlines are honored, null/empty is blank.
  const char *info_text = nullptr;
  /// Borrowed QR for Provisioning / GettingStarted. Null/empty skips the area.
  const AirgradientProvisioning::QrCode *qr = nullptr;

  uint32_t ble_passkey = 0; ///< 6-digit passkey for PairingPasskey
  bool getting_started_from_boot = false;
  bool show_fg_dashboard = false;
  FgLearningDashboardData fg_dashboard{};

  bool metric_available(Metric metric) const {
    return is_chart_metric_valid(static_cast<int>(metric)) &&
           (home.show_temp_hum || (metric != Metric::Temp && metric != Metric::Humidity));
  }

  bool browsing_chart() const {
    return !header.locked && home.active_metric != Metric::None &&
           metric_available(home.active_metric);
  }

  Metric chart_metric() const {
    const Metric metric = browsing_chart() ? home.active_metric : home.pinned_chart;
    return metric_available(metric) ? metric : Metric::None;
  }

  bool show_pinned_chart_hint() const {
    // At longer intervals, pressure and altitude occupy the unused chart row.
    return !home.show_temp_hum && home.pinned_chart == Metric::None && !browsing_chart();
  }
};

// ---------------------------------------------------------------------------
// RTC display snapshot — saved before deep sleep, loaded on button wake.
// Scalar data only; no pointers.  Estimated size: ~50 bytes.
// ---------------------------------------------------------------------------

struct RtcDisplaySnapshot {
  // Sensor values
  int co2_ppm;
  float pm25_ugm3;
  float temperature_c;
  float humidity_pct;
  int tvoc_index;
  int nox_index;
  float pressure_hpa;
  float altitude_m;

  // Battery
  uint8_t battery_pct;
  bool is_battery_charging;
  bool is_plugged_in = false;

  // Status flags
  bool gps_enabled;
  bool gps_fix;
  TrackingState tracking_state;
  bool ble_enabled;
  bool logging_active = false;

  // Rendering settings
  bool use_fahrenheit;
  bool use_feet;
  bool pm_use_usaqi;
  bool show_temp_hum = true;
  Metric pinned_chart = Metric::Pm25;
};

// ---------------------------------------------------------------------------
// DisplayService (hardware-dependent, excluded from host builds)
// ---------------------------------------------------------------------------

#ifndef TEST_HOST

#include "airgradient_gpio.h"
#include <driver/spi_master.h>

extern "C" {
#include "u8g2.h"
}

class DisplayService {
public:
  struct Config {
    // SPI
    spi_host_device_t spi_host;
    int pin_cs;
    int pin_dc;
    int pin_rst;
    int pin_busy;
    // Optional borrowed HAL; the board configures pin_dc before init().
    // nullptr uses native GPIO, configured by the display driver.
    const gpio::Hal *dc_gpio = nullptr;
    int clock_hz = 4000000;

    // Worker task
    uint16_t task_stack_size = 4096;
    uint8_t task_priority = 4;

    // Refresh limits
    uint8_t max_partial_ops = DisplayRefreshPolicy::DEFAULT_MAX_PARTIAL_OPS;
    uint32_t expensive_refresh_cooldown_ms = DisplayRefreshPolicy::DEFAULT_COOLDOWN_MS;
  };

  explicit DisplayService(const Config &config);

  /// Initialize display hardware and start worker task.
  ///
  /// When defer_refresh is false (default): performs a synchronous full
  /// refresh, then starts the async worker task.  Unchanged behavior for
  /// run_full_boot() and run_fast_path().
  ///
  /// When defer_refresh is true: renders into the software buffer, starts
  /// the worker task, and posts the initial full refresh as the worker's
  /// first job.  Returns in ~10 ms without waiting for the e-paper refresh.
  /// The worker holds the SPI bus for the duration (~3 s), naturally
  /// serializing any other SPI device (NAND) without explicit coordination.
  /// skip_initial_refresh preserves the physical image until the first update.
  bool init(const DisplayValues &initial, bool defer_refresh = false,
            bool skip_initial_refresh = false);

  /// Submit a new frame for display.
  /// Renders into framebuffer (fast), then signals worker task.
  /// wait=false and worker busy: returns false (skipped).
  /// wait=true: blocks until worker finishes previous refresh.
  bool update(const DisplayValues &values, bool wait = false);

  /// Synchronous one-shot update for fast-path boot.
  /// Renders and drives SPI inline (blocking). Does not use worker task.
  void update_sync(const DisplayValues &values);

  /// Wait until the most-recently-queued frame has finished painting.
  /// Returns immediately when the worker is idle. Polls once per RTOS tick.
  ///
  /// Must NOT be called from the display worker task itself
  /// (self-deadlocks because _worker_busy clears only when the worker
  /// returns to its loop).  Safe from any other task, including the
  /// orchestrator task — the only caller in this product.
  void flush();

  /// Clear display to white (full refresh). Blocking.
  void clear();

  /// Put EPD controller into deep sleep mode.
  void deep_sleep();

  /// Stop worker task. Call before entering ESP deep sleep.
  void stop();

private:
  // Previous frame metadata used for refresh selection. Completion counters and
  // cooldown timing belong to DisplayRefreshPolicy; no render payload is retained.
  struct DisplayRefreshState {
    Screen screen = Screen::Home;
    DisplayHeader header{};
  };

  static constexpr int BUF_TILE_HEIGHT = static_cast<int>(go_display_geometry::RENDER_ROWS / 8);
  static constexpr size_t BUF_SIZE = go_display_geometry::RENDER_BYTES;
  static constexpr uint32_t WORKER_POLL_MS = 10;

  Config _config;

  // u8g2 instance and render buffer
  u8g2_t _u8g2;
  uint8_t _render_buf[BUF_SIZE];

  // Refresh state
  DisplayRefreshState _prev_state;
  DisplayRefreshPolicy _refresh_policy;
  RefreshMode _pending_mode = RefreshMode::Full;
  bool _pending_full_canvas_partial = false;
  bool _menu_exited = false;
  bool _initial_refresh_pending = false;

  // Worker task
  RtosTaskHandle _task_handle = nullptr;
  std::atomic<bool> _running{false};
  std::atomic<bool> _worker_busy{false};

  bool _claim_framebuffer(bool wait);
  void _release_framebuffer();

  // Render methods
  void _render_frame(const DisplayValues &v);
  bool _is_header_changed(const DisplayHeader &a, const DisplayHeader &b) const;

  void _draw_status_bar(const DisplayHeader &header);
  void _draw_home(const DisplayValues &v);
  void _draw_menu_overlay(const ListContent &list);
  void _draw_full_screen_list(const DisplayValues &v);
  void _draw_snackbar(const char *text);
  void _draw_shutdown(Screen s);
  void _draw_pairing_passkey(uint32_t passkey);
  void _draw_chart(const DisplayChartData &chart);
  void _draw_chart_details(const DisplayValues &v);
  void _draw_info(const char *text);
  void _draw_provisioning(const ProvisioningContent &provisioning, const ListContent &list,
                          const AirgradientProvisioning::QrCode *qr);
  void _draw_provisioning_confirm(const ListContent &list);
  void _draw_getting_started(const ListContent &list, const AirgradientProvisioning::QrCode *qr,
                             bool from_boot);
  void _draw_fg_learning_dashboard(Screen screen, const FgLearningDashboardData &d);

  // Worker
  static void _worker_entry(void *arg);
  void _worker_loop();
};

// ---------------------------------------------------------------------------
// Free functions — RTC display snapshot persistence (non-TEST_HOST only)
// ---------------------------------------------------------------------------

/// Save display values to RTC memory as a snapshot for the next button wake.
/// Called from prepare_for_sleep() after the final display update.
void save_rtc_display_snapshot(const DisplayValues &values);

/// Load the RTC display snapshot saved before the last deep sleep.
/// Returns true and fills *snapshot_out when a valid snapshot exists.
/// Returns false when no valid snapshot is present (first power-on).
bool load_rtc_display_snapshot(RtcDisplaySnapshot *snapshot_out);

#else // TEST_HOST

// ---------------------------------------------------------------------------
// Host-test stub — no-op implementations so the Orchestrator compiles
// without conditional compilation in its own source files.
// ---------------------------------------------------------------------------

class DisplayService {
public:
  struct Config {};

  explicit DisplayService(const Config &) {}

  bool init(const DisplayValues &values, bool defer_refresh = false,
            bool skip_initial_refresh = false) {
    ++spy_init_count;
    spy_last_screen = values.screen;
    spy_last_init_deferred = defer_refresh;
    spy_last_init_skipped = skip_initial_refresh;
    if (spy_on_init != nullptr)
      spy_on_init(values);
    RTOS::delay_ms(spy_init_delay_ms);
    return true;
  }

  bool update(const DisplayValues &values, bool wait = false) {
    ++spy_update_count;
    spy_last_update_wait = wait;
    if (spy_worker_busy && !wait) {
      return false;
    }
    spy_worker_busy = false;
    spy_last_screen = values.screen;
    spy_last_update_has_snackbar = values.snackbar_text != nullptr;
    spy_last_update_locked = values.header.locked;
    spy_last_update_connectivity = values.header.connectivity;
    spy_last_update_readings = values.home.readings;
    spy_last_update_battery = values.header.battery;
    return true;
  }

  void update_sync(const DisplayValues &values) {
    ++spy_sync_update_count;
    spy_last_screen = values.screen;
  }
  void flush() { ++spy_flush_count; }
  void clear() {}
  void deep_sleep() { spy_deep_sleep_called = true; }
  void stop() {}

  // Test spies — reset via test_spy::reset() in stubs.
  inline static bool spy_deep_sleep_called = false;
  inline static uint32_t spy_init_count = 0;
  inline static uint32_t spy_init_delay_ms = 0;
  inline static uint32_t spy_update_count = 0;
  inline static uint32_t spy_sync_update_count = 0;
  inline static uint32_t spy_flush_count = 0;
  inline static Screen spy_last_screen = Screen::Home;
  inline static bool spy_last_init_deferred = false;
  inline static bool spy_last_init_skipped = false;
  inline static bool spy_last_update_wait = false;
  inline static bool spy_last_update_has_snackbar = false;
  inline static bool spy_last_update_locked = true;
  inline static ConnectivityStatus spy_last_update_connectivity{};
  inline static DisplayReadings spy_last_update_readings{};
  inline static BatteryStatus spy_last_update_battery{};
  inline static bool spy_worker_busy = false;
  inline static void (*spy_on_init)(const DisplayValues &) = nullptr;
};

// Stub implementations for host builds.
inline void save_rtc_display_snapshot(const DisplayValues &) {}
inline bool load_rtc_display_snapshot(RtcDisplaySnapshot *) { return false; }

#endif // !TEST_HOST

#endif // GO_DISPLAY_H

/**
 * AirGradient Go — Orchestrator
 *
 * Central event loop that consumes typed events from producers, updates
 * state machines (app state, UI state, power policy), and calls consumers
 * directly.  See ARCHITECTURE.md §3 for the high-level design.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#pragma once

#include "accel/accel_sanity.h"
#include "accel/accel_sensor.h"
#include "accel/accel_service.h"
#include "config_store.h"
#include "go_ble.h"
#include "buzzer/go_buzzer.h"
#include "go_cloud.h"
#include "go_display.h"
#include "go_events.h"
#include "go_input.h"
#include "led/go_led.h"
#include "go_ota.h"
#include "go_power.h"
#include "go_sensor_producer.h"
#include "go_settings.h"
#include "go_storage.h"
#include "go_types.h"
#include "tracking/go_tracking_session.h"
#include "go_runtime_policy.h"
#include "go_ui.h"
#include "go_board_capabilities.h"
#include "go_ulp.h"
#include "gps/gps_service.h"
#include "rtos.h"
#include "serial_command/serial_command.h"
#include "go_wifi.h"
#include "types/local_server_result.h"

#include <cstdint>

struct GoBoard;
class GoLocalApiService;

class Orchestrator {
public:
  /// References to all product services.  All referenced objects must outlive
  /// the Orchestrator instance.
  struct Services {
    SensorProducer &sensor_producer;
    GpsService &gps_service;
    InputService &input_service;
    DisplayService &display_service;
    LedService &led_service;
    BuzzerService &buzzer_service;
    StorageService &storage_service;
    PowerService &power_service;
    UIManager &ui_manager;
    BleService &ble_service;
    WifiService &wifi;
    CloudService &cloud;
    GoLocalApiService &local_api;
    SerialCommandService &serial_command;
    GoBoard &board;  // borrowed for init_wifi_subsystem() in Stationary entry
    OtaService &ota; // per-mode OTA wiring (BLE push / WiFi pull)
    AccelService &accel_service;
  };

  /// Construct the orchestrator.
  ///
  /// @param event_queue  RTOS queue handle for the central event queue.
  /// @param services     References to all product services.
  /// @param settings     Product settings (owned copy — orchestrator may
  ///                     update on SettingsChanged events).
  /// @param config_store Config store for persisting setting changes.
  /// @param serial       Device serial string (e.g., "AABBCCDDEEFF"),
  ///                     used for BLE advertising name.  Must remain
  ///                     valid for the lifetime of the Orchestrator.
  Orchestrator(RtosQueueHandle event_queue, const Services &services, GoSettings settings,
               ConfigStore &config_store, const char *serial);

  /// Set initial state from boot context and perform first-boot actions.
  /// Call once before run().
  ///
  /// @param cause   Wake cause from PowerService::get_wake_cause().
  /// @param handoff Boot-to-runtime handoff describing what boot has
  ///                already done. Default is a fresh power-on.
  void init(WakeCause cause, const BootHandoff &handoff = {});

  /// Main event loop.  Does not return.
  void run();

private:
#ifdef TEST_HOST
  friend class OrchestratorTestAccess;
#endif

  RtosQueueHandle _event_queue;
  Services _svc;
  const BoardCapabilities _capabilities;
  GoSettings _settings;
  ConfigStore &_config_store;
  const char *_serial; ///< Device serial string for BLE advertising

  // --- Application state ---
  // Connectivity ownership and handoffs; BLE ownership may retain connected Wi-Fi.
  enum class ConnectivityState : uint8_t {
    Uninitialized,      // Boot has not selected an owner.
    Off,                // No connectivity owner.
    Wifi,               // Wi-Fi owns network services.
    DelayToBle,         // Unlock delay before preparing BLE ownership.
    PreparingForBle,    // Drain services; tracking also stops and releases Wi-Fi.
    PreparingForOff,    // Drain services and stop Wi-Fi before relinquishing ownership.
    RetryCleanupForBle, // Retry failed cleanup before BLE ownership.
    RetryCleanupForOff, // Retry failed cleanup before relinquishing ownership.
    Ble,                // BLE owns connectivity; network services stay suspended.
    RetryBle,           // Retry BLE initialization or advertising.
    DelayToWifi,        // Return delay after the last BLE ownership reason ends.
    ReleaseBle,         // Allow the explicit release acknowledgement to drain.
  };
  ConnectivityState _connectivity = ConnectivityState::Uninitialized;
  uint32_t _connectivity_deadline_ms = 0;
  // Auto-lock grace; Pending waits for BLE readiness.
  enum class BleWindow : uint8_t { Closed, Pending, Open };
  BleWindow _ble_window = BleWindow::Closed;
  uint32_t _ble_window_deadline_ms = 0;
  uint32_t _ble_idle_since_ms = 0; // Zero means the idle timer is inactive.
  bool _co2_calibration_pending = false;
  bool _wifi_fallback = false;
  bool _wifi_setup_pending = false;

  Behavior _behavior = Behavior::Idle;
  LockState _lock_state = LockState::Locked;
  bool _gps_enabled = true;
  TrackingSession _tracking{_svc.storage_service};

  // --- Cached data ---
  MeasuresAGo _raw_measures{};       ///< Authoritative sensor results for cloud/storage
  MeasuresAGo _corrected_measures{}; ///< Derived user-facing measurement view
  GpsData _latest_gps{};
  PowerSnapshot _latest_power{};

  // --- Timer tracking (millisecond timestamps) ---
  uint32_t _last_measurement_ms = 0;
  uint32_t _last_bms_poll_ms = 0;
  uint32_t _last_bms_status_poll_ms = 0;
  uint32_t _last_ext_wdt_ms = 0;
  uint32_t _last_input_ms = 0; ///< Inactivity baseline: input or explicit UI exit
  bool _shutting_down = false;
  uint32_t _snackbar_refresh_deadline_ms = 0; ///< 0 = inactive; non-zero = absolute deadline
  bool _display_feedback_pending = false;     ///< Current UI state still needs an accepted frame.
  uint32_t _display_feedback_retry_ms = 0;    ///< Absolute uptime deadline for a Home retry.
  bool _display_has_snackbar = false; ///< Last accepted frame, including an in-flight refresh
  bool _first_measurement_done = false;
  bool _tracking_status_was_visible = false; ///< Detect Status exit once; not RTC-persisted
  bool _tracking_status_refresh_armed = false;
  uint32_t _tracking_status_refresh_deadline_ms = 0; ///< Zero is valid when armed

  // --- OTA ---
  /// BLE start-edge poll baseline (Portable, 2 s). Cloud owns Wi-Fi check timing.
  uint32_t _last_ota_check_ms = 0;
  /// True once a transfer has committed — the full enter_ota() quiesce +
  /// "Updating firmware…" paint ran (BLE always; WiFi once a download started).
  /// Gates exit_ota()'s full-resume + queue-drain vs the lightweight cloud
  /// re-arm, and the Screen::Home restore.  Reset at each OTA poll branch.
  bool _ota_committed = false;
  ConfigAccess _local_api_access_before_ota = ConfigAccess::Disabled;
  bool _local_api_access_gated_for_ota = false;

  // --- PM sensor sleep (Portable mode power-cycling) ---
  enum class PmState { Preparing, Ready, Sleeping, Asleep };
  PmState _pm_state = PmState::Preparing; ///< Producer starts with boot warmup.
  bool _measurement_pending = false; ///< Normal measurement or peripheral sweep is outstanding.
  bool _sensor_test_pending = false; ///< Sweep retains ownership after leaving Hardware Test.
  bool _refresh_pending = false;     ///< Physical shake owns the buzzer and progress feedback.
  bool _ble_refresh_pending = false;
  bool _ble_pm_hold_active = false;
  uint32_t _ble_pm_hold_deadline_ms = 0;        ///< Zero is valid when active.
  bool _recheck_pm_sleep_after_prepare = false; ///< BLE hold ended while PM was warming.

  // --- PM sensor recovery (boost-kill power cycle on persistent failure) ---
  uint32_t _pm_first_fail_ms = 0; ///< 0 = no failure in progress

  // --- Stationary networking ---
  bool _provisioning_sensitive_services_paused = false;
  uint32_t _local_api_activation_retry_deadline_ms = 0;

  /// True between the entering-session boundary (Screen::Info on Stationary
  /// entry, or Screen::Provisioning on post-online auth_failed) and the
  /// leaving-session boundary (Home or Portable).  Gates power-button
  /// short-press suppression, auto-lock suppression, touch-driven
  /// post-input drop-free renders, background-update suppression, and
  /// (transitively via _provisioning_sensitive_services_paused) the
  /// sensor/BMS deadline gating.
  bool _setup_session_active = false;

  /// True while Screen::Info shows the STA-attempt narration text; lets
  /// on_wifi_connected() distinguish the on-Info success path (show
  /// "Connected!" then Home) from the post-online reconnect path (snackbar
  /// on Home, no page transition).
  bool _bring_up_pending = false;

  /// True until init() opens the first-use guide, or until the first sensor
  /// measurement arrives on an onboarded cold boot.
  /// Gates the Info -> Home transition in on_sensor_data() and suppresses
  /// the power short-press lock toggle while the boot splash is on screen.
  bool _boot_splash_active = false;

  /// Set on Stationary entry, consumed by on_wifi_connected().
  /// true → first cloud arm fires immediately; reconnects pass false.
  bool _cloud_first_post_pending = false;

  /// True once the boot-button manufacturing shortcut entered ephemeral
  /// Stationary (onboarding skipped, nothing persisted). On shutdown this
  /// clears test state while retaining active measurement corrections.
  bool _manufacturing_mode = false;

  // --- Peripheral (hardware) test flow ---
  struct PeripheralTestState {
    bool active = false;
    enum class Step : uint8_t {
      BackLed,
      TouchLed,
      Buzzer,
      WaitingForSensors,
      Testing,
      Summary,
    } step = Step::BackLed;
    bool back_led = false;
    bool touch_led = false;
    bool buzzer = false;
    SensorTestResults sensors{};
  };
  PeripheralTestState _periph;

  // --- GPS (hardware) test flow ---
  // TTFF (time-to-first-fix) is two numbers: an entry reference and a latched
  // result. _gps_ttff_ms == GPS_TTFF_PENDING means "no fix yet" (also the
  // "fixed?" flag). Active-state is derived from the current screen; whether
  // the test started the receiver is reconciled against settings on exit.
  static constexpr uint32_t GPS_TTFF_PENDING = UINT32_MAX;
  uint32_t _gps_test_entry_ms = 0;
  uint32_t _gps_ttff_ms = GPS_TTFF_PENDING;

  // --- Accelerometer (hardware) test flow ---
  // AccelService's worker owns the hardware. The orchestrator caches test
  // results and classifies them with the pure accel_sanity helpers.
  AccelReading _accel_reading{};
  uint8_t _accel_who_am_i = 0;
  bool _accel_id_ok = false;
  bool _accel_read_ok = false;
  bool _accel_pass = false;
  uint16_t _accel_magnitude_mg = 0;
  uint32_t _last_accel_poll_ms = 0;

  // --- Display buffers (mutable for const build_context) ---
  mutable Measures _display_measures{};
  mutable MeasuresAGo _cache_buf[UI_CHART_BUF_SIZE]{};

  // --- Constants ---
  static constexpr uint32_t BMS_POLL_INTERVAL_MS = 30000;
  static constexpr uint32_t BMS_STATUS_POLL_INTERVAL_MS = 5000;
  static constexpr uint32_t EXT_WDT_INTERVAL_MS = 60000;
  static constexpr uint32_t MAX_REASONABLE_TIMEOUT_MS = 3600000;
  static constexpr uint32_t PM_RECOVERY_TIMEOUT_MS = 30000;
  static constexpr uint32_t BLE_COMMAND_RESULT_DELAY_MS = 200;
  static constexpr uint32_t BLE_REFRESH_PM_HOLD_MS = 30000;
  /// Post-paint dwell before cutting power.  DisplayService::flush() already
  /// waits for e-paper completion; this intentionally slows final shutdown so
  /// the user sees the reason screen and BLE disconnect notice can drain.
  static constexpr uint32_t SHUTDOWN_POWER_OFF_SETTLE_MS = 500;
  /// Post-paint dwell for the STA bring-up result Info frame (Connected!
  /// on success, "Wi-Fi failed" on failure) before leaving the page.
  static constexpr uint32_t STA_RESULT_HOLD_MS = 1000;
  /// GPS posting cadence while the live GPS test screen is open, so it
  /// refreshes ~1 Hz. Restored to the settings cadence on exit.
  static constexpr uint32_t GPS_TEST_POSTING_INTERVAL_MS = 1000;
  /// Back-LED green breathe period for the GPS-fix acquired cue.
  static constexpr uint32_t GPS_TEST_FIX_BREATHE_MS = 2000;
  /// Live accelerometer test poll cadence (~2 Hz X/Y/Z refresh).
  static constexpr uint32_t ACCEL_TEST_POLL_INTERVAL_MS = 500;
  static constexpr uint32_t LOCAL_API_ACTIVATION_RETRY_MS = 5000;
  static constexpr uint32_t TRACKING_STATUS_REFRESH_INTERVAL_MS = 5000;
  static constexpr uint32_t TRACKING_STATUS_REFRESH_RETRY_MS = 100;
  static constexpr uint32_t DISPLAY_FEEDBACK_RETRY_MS = 100;
  static constexpr uint32_t SNACKBAR_CLEAR_GRACE_MS = 200;

  // --- Event dispatch ---
  void dispatch(const Event &event);
  void handle_cloud_action_requests(const FetchConfigEventPayload &payload);
  void on_local_api_request(uint32_t event_epoch);
  void handle_serial_command(const SerialCommandRequest &request);
  void apply_config_update(const GoConfigUpdate &update, GoConfigSource source);

  // --- Event handlers ---
  void update_back_led_indicator();
  void on_sensor_data(const MeasuresAGo &data,
                      MeasurementOrigin origin = MeasurementOrigin::Scheduled);
  void on_pm_event(EventType type);
  void prepare_pm();
  void start_measurement(MeasurementOrigin origin);
  void start_refresh_measurement();
  void try_refresh();
  void clear_refresh();
  bool request_ble_refresh();
  void clear_ble_refresh();
  void update_refresh_display();
  void on_gps_fix(const GpsData &data);
  void on_input(const InputEventData &input);
  void on_shake_detected(uint32_t detected_ms);
  void on_co2_calibration_done(Co2CalibrationResult result);
  void on_co2_abc_period_done(Co2AbcPeriodResult result);
  void on_tvoc_nox_learning_offset_done(TvocNoxLearningOffsetResult result);

  // --- BLE event handlers ---
  void on_ble_connected();
  void on_ble_disconnected();
  void on_ble_config_write();
  void on_ble_history_write();
  void on_ble_pairing_request(uint32_t passkey);
  void on_ble_auth_complete(bool success);

  // --- State transitions ---
  void lock(bool automatic = false);
  void unlock();
  /// Start tracking, restarting first if GPS would take too long to wake.
  bool start_tracking(uint16_t duration_minutes = 0);
  /// GPS worker must be stopped. Returns false if pending intent cannot be cleared.
  bool restart_for_tracking_if_needed(uint16_t duration_minutes);
  /// Open the route and initialize session state for interactive start or silent boot.
  bool begin_tracking_session(uint16_t duration_minutes = 0);
  bool set_tracking_duration(uint16_t minutes);
  void notify_tracking_status();
  bool pause_tracking();
  bool resume_tracking();
  void stop_tracking(TrackingStopReason reason = TrackingStopReason::User);
  void check_tracking_deadline();
  /// Boot-button manufacturing shortcut: skip onboarding and enter
  /// Stationary ephemerally (no NVS persist) for production testing.
  void enter_manufacturing_mode();
  /// Persist a fuel-gauge learning run (stage=Charge, cycle=1) and reboot into
  /// the dedicated factory path after Hardware Test menu confirmation.
  /// Never returns on hardware.
  void arm_fg_learning();
  /// Persist the onboarding flag on first engagement. Idempotent (no
  /// redundant NVS write).
  bool mark_onboarding_done();
  bool activate_settings_candidate(const GoSettings &candidate, bool persist = true,
                                   bool force_persist = false);
  void apply_settings_runtime_delta(const GoSettings &previous_settings);
  void apply_settings_change();
  bool clear_data();
  bool factory_reset(bool preserve_corrections = false);
  void save_tag(uint8_t tag_index, const char *tag_label);
  void shutdown(ShipModeRequest reason = ShipModeRequest::None);

  // --- Timer management ---
  /// Shared inactivity eligibility; elapsed-time checks remain with the timer.
  bool auto_lock_allowed() const;
  bool tracking_status_refresh_allowed() const;
  void sync_tracking_status_lifecycle();
  void refresh_tracking_status();
  uint32_t compute_queue_timeout_ms() const;
  void check_timers();
  bool ble_idle_timeout_allowed() const;
  void reset_ble_idle_timer();
  void check_ble_idle_timeout();
  void on_bms_timer();
  void on_bms_status_timer();
  void update_charging_feedback();
  void on_inactivity_timeout();
  void reschedule_sensor_timer(const GoSettings &previous_settings);

  // --- Display ---
  bool update_display();
  /// Drop-free render variant.  Forwards to DisplayService::update(values,
  /// wait); when wait=true the new frame is queued without being dropped
  /// even if the worker is mid-paint on a prior frame.  Paired with
  /// DisplayService::flush() at call sites that need post-paint guarantees.
  /// Returns whether the frame was accepted, not whether painting has finished.
  bool update_display(bool wait);
  /// Gated background render (skips focus/menu/session screens). wait=true for
  /// fire-once edges (charging / BLE state) so a worker-busy drop can't leave
  /// the screen stale until touch.
  void request_background_display_update(bool wait = false);
  bool background_display_update_allowed() const;
  BuildContext build_context() const;

  // --- Sleep ---
  void try_enter_sleep();
  void prepare_for_sleep(uint32_t sleep_duration_ms);

  // --- BLE ---
  void init_ble_if_available();
  static constexpr size_t BLE_WRITE_BUF_SIZE = 256;

  // --- OTA ---
  bool wifi_ota_allowed() const;
  void on_wifi_ota_available();
  /// Full quiesce around a committed transfer: pause sensitive services
  /// (sensor / GPS / PM rail), stop cloud (Wi-Fi), feed the external
  /// watchdog once.  No display work.  Called up front for BLE, lazily for
  /// WiFi (on_ota_download_started).
  void enter_ota();
  /// Non-rebooting terminal resume.  Branches on _ota_committed: committed →
  /// drain queue + resume services + reconcile cloud + snackbar/Home render;
  /// not committed → guarded no-op resume + cloud re-arm + optional snackbar.
  /// snackbar == nullptr is silent.
  void exit_ota(const char *snackbar);
  /// Terminal dispatcher: Ok → "Restarting…" + reboot(); else exit_ota() with
  /// the matching snackbar.  Only place reboot-vs-resume is decided.
  void finish_ota(OtaStatus status);
  /// Paint the Screen::Info "Updating firmware…" frame, blocking (wait + flush).
  void paint_updating_firmware();
  /// WiFi commit edge (first Downloading tick): enter_ota() + paint + set
  /// _ota_committed.  Wired into run_wifi_check() via a thin forwarder.
  void on_ota_download_started();

  // --- Wi-Fi ---
  void enter_wifi();
  void on_wifi_connected(uint32_t ip);
  void on_wifi_disconnected(WifiDisconnectReason reason);
  void on_wifi_suspend_complete(bool success);
  void on_cloud_stopped();
  void on_provisioning_state_changed(const ProvisioningEventPayload &payload);
  bool activate_local_endpoint();
  void publish_local_snapshots();
  void publish_local_wifi_snapshot();
  void discard_local_requests(const char *reason);
  void pause_provisioning_sensitive_services();
  void resume_provisioning_sensitive_services();

  // --- Setup-session helpers (Wi-Fi bring-up + provisioning) ---

  /// Idempotent session-entry preamble: silent unlock + snackbar clear.
  /// No-op when _setup_session_active is already true.  Called by both
  /// enter_wifi() and enter_provisioning_page().
  void begin_session_if_needed();

  /// Open Screen::Provisioning, pause sensitive services, start the
  /// requested transport, and render wait=true. Normal mode only: called
  /// without saved credentials or after initial saved-network failure.
  void enter_provisioning_page(ProvisioningTransport transport);

  /// Session-leave helpers.  Both poll the battery once for a fresh
  /// icon, resume services if needed, rebase periodic clocks, and end
  /// with a drop-free wait=true render + flush() so the leaving frame is
  /// painted before the helper returns.
  void leave_session_to_home();
  void cancel_wifi_setup();

  /// Rebase the sensor measurement / BMS / BMS-status deadlines to now,
  /// so post-resume timers do not fire back-to-back catching up on
  /// missed cycles.
  void rebase_periodic_clocks();

  // --- LED test ---
  /// Exercise every mapped LED group, then restore configured LED behavior.
  /// Requests received on an interactive hardware-test screen are ignored.
  void run_led_test();

  // --- Peripheral (hardware) test flow ---
  /// Begin the guided actuator + AQ peripheral test. Wakes PM, resets state,
  /// drives the first actuator, and pushes the first step view.
  void start_peripheral_test();
  /// Record the operator's Pass/Fail for the current actuator step and advance
  /// to the next actuator, or into the automatic AQ sweep.
  void peripheral_step_result(bool pass);
  /// Start the sweep once PM is ready and the producer has finished any measurement.
  void try_start_peripheral_sensor_test();
  /// Consume the bulk AQ self-test result, compute overall pass/fail, fire the
  /// success/alert cue, and show the summary.
  void on_sensor_test_done(const SensorTestResults &results);
  /// Leave the flow: restore PM sleep policy and LED/buzzer settings.
  void finish_peripheral_test();
  /// Drive the actuator for the current step and push its prompt view.
  void drive_peripheral_actuator();
  /// Resume PM sleep when no measurement or peripheral test owns the sensor.
  void sleep_pm_if_idle();

  /// Enter the live GPS test: reset the TTFF timer, ungate the receiver if
  /// settings leave GPS inactive, speed up posting for a ~1 Hz refresh, render.
  void start_gps_test();
  /// Open and start the GPS test unless it is already open or another live
  /// hardware test owns the UI.
  void trigger_gps_test();
  /// Leave the GPS test: restore the settings posting cadence and reconcile the
  /// receiver against settings (stop it if the test ungated it).
  void finish_gps_test();

  /// Request unfiltered readings from the worker, classify the first sample,
  /// and fire the one-shot pass/fail cue.
  void start_accel_test();
  /// Re-sample the accelerometer and re-render (periodic ~2 Hz refresh). No cue.
  void poll_accel_test();
  /// Cache and classify a worker reply without accessing the driver.
  void classify_accel(const AccelService::TestReading &reading, bool available);
  /// Leave the accelerometer test: restore the back LED brightness + live AQI.
  void finish_accel_test();

  // --- Helpers ---
  bool is_gps_active() const;
  GoRuntimePolicy runtime_policy() const;
  uint32_t gps_sleep_interval_ms() const;
  bool wifi_active() const;
  bool wifi_cleanup_pending() const;
  bool connectivity_timer_active() const;
  bool releasing_ble() const;
  bool ble_needed() const;
  bool wifi_services_allowed() const;
  bool wifi_connection_allowed() const;
  void start_wifi_services();
  bool ble_provisioning_allowed() const;
  bool connectivity_paused() const;
  void reconcile_ble_window();
  void reconcile_connectivity(const char *saved_ssid = nullptr);
  void start_wifi_cleanup(bool for_ble);
  void continue_wifi_cleanup();
  void activate_ble();
  void begin_ble_return();
  void resume_wifi(const char *saved_ssid);
  void enter_wifi_fallback();
  void request_ble_release();
  void stop_ble();
  void reconcile_runtime(bool reset_cadence);
  void activate_gps();
  void deactivate_gps();

  RtcAppState snapshot_state() const;
};

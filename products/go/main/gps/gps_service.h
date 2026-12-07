/**
 * AirGradient Go — GPS Service
 *
 * Runs as an independent RTOS task that calls GpsDriver::read() in a loop,
 * updates the latest fix, synchronizes the clock and announces completion,
 * and posts GpsFixUpdate events to the orchestrator event queue at the
 * configured interval.
 *
 * NMEA parsing and serial I/O are fully delegated to GpsDriver.  This service
 * only orchestrates the task lifecycle and event posting.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#pragma once

#include "gps/gps_driver.h"
#include "gps/gps_types.h"
#include "go_types.h"
#include "rtos.h"

#include <cstdint>
#include <atomic>

inline constexpr int GPS_POSTING_INTERVAL_MS_DEFAULT = 5000;

class GpsService {
public:
  struct Config {
    int baud_rate = GpsDriver::MODULE_ACTIVE_BAUD;
    int posting_interval_ms = GPS_POSTING_INTERVAL_MS_DEFAULT;
    uint16_t task_stack_size = 4096;
    uint8_t task_priority = 3; // must be below display worker (4)
    int expected_baud = GpsDriver::MODULE_DEFAULT_BAUD;
    uint64_t wake_deadline_ms = 0;      // restored from RtcAppState after deep sleep
    bool fast_path_sleep_probe = false; // expect 9600 first after timer wake
  };

  /// Construct the service.  Does not start the task.
  ///
  /// @param driver      GPS driver (GpsDriver).  Must outlive this service.
  /// @param event_queue  Orchestrator event queue.  Must be created before
  ///                     start() is called.
  /// @param config       Runtime configuration (baud rate, interval, ...).
  GpsService(GpsDriver &driver, RtosQueueHandle event_queue, const Config &config);
  ~GpsService();

  /// Create the GPS task with its initial job: zero acquires, nonzero maintains
  /// sleep for that interval. Call at initialization or after explicit stop().
  /// An already running task is left unchanged. Does not confirm GPS readiness.
  /// UINT32_MAX - 1 is reserved for stop and rejected as an initial interval.
  /// Lifecycle and job requests require one owning caller.
  bool start(uint32_t initial_sleep_interval_ms = 0);

  /// Request acquisition on the existing task. Never creates a task.
  /// Repeated requests are idempotent unless activation failed.
  /// Activation failures retry automatically until acquisition succeeds or the job changes.
  /// If sleeping, the task waits for the expected wake before acquisition setup.
  /// Returns false if stopped; success means request accepted, not GPS readiness.
  bool acquire();

  /// Keep GPS inactive while ESP is awake. The worker sends sleep, waits for
  /// its deadline, and repeats. acquire() changes back to acquisition; stop()
  /// cancels maintenance. A sleeping receiver keeps its existing deadline.
  /// Job changes return immediately; setup or an acquisition iteration may finish
  /// before the worker applies the request.
  /// Latest request wins. Returns false if stopped, interval is zero, or
  /// interval is UINT32_MAX - 1 (reserved for stop). Never creates a task.
  bool maintain_sleep(uint32_t interval_ms);

  /// Stop GPS task and close UART. Does not send GNSS stop.
  /// Used when entering ESP32 deep sleep while GPS is active (preserves
  /// TAU1113 tracking for hot-start).
  void stop();

  /// Stop acquisition, transmit CFG-SLEEP at the expected baud and close UART.
  /// Zero duration is rejected without changing anything. An already sleeping
  /// GPS keeps its original deadline; pending activation is cancelled.
  /// True means TX completed, not confirmed module sleep. False means no new
  /// request or transport failure. A failed request does not create a deadline.
  [[nodiscard]] bool request_sleep(uint32_t duration_ms);

  /// Expected time remaining, not hardware-confirmed sleep status.
  /// External callers must stop the task before reading either sleep value.
  uint32_t sleep_remaining_ms() const;
  uint64_t sleep_deadline_ms() const;

  /// Return the most recent parsed fix (thread-safe copy).
  GpsData get_latest_fix() const;

  /// Update the posting interval at runtime (e.g. when settings change).
  void set_posting_interval_ms(int interval_ms);

  /// Provide A-GNSS aiding data for injection.  Thread-safe: may be called
  /// before start() or while the task is running (e.g. when new data arrives
  /// via BLE).  The data is forwarded to GpsDriver::inject_aiding() on the
  /// next task-loop iteration. The caller owns system-clock updates; receiver
  /// injection does not reapply aiding time to the system clock.
  void set_aiding_data(const GpsAidingData &data);

#ifdef TEST_HOST
  friend class GpsServiceTestAccess;
#endif

private:
  GpsDriver &_driver;
  RtosQueueHandle _event_queue;
  Config _config;

  GpsData _latest_fix; // protected by _mutex
  std::atomic<bool> _running{false};
  RtosTaskHandle _task_handle = nullptr;
  mutable RtosMutex _mutex;
  RtosBinarySemaphore _done_sem; // signalled by task before self-delete
  GpsAidingData _aiding_data;    // protected by _mutex
  bool _aiding_pending = false;  // protected by _mutex
  // Worker owns baud while running; lifecycle caller joins before accessing it.
  int _baud_rate;
  uint64_t _wake_deadline_ms; // worker-owned; external reads only after stop()
  // Initialized before task creation, then owned exclusively by the worker.
  uint32_t _sleep_interval_ms = 0; // zero: acquire; nonzero: repeat sleep

  static void task_entry(void *arg); // RTOS task entry point
  void run();                        // actual task loop
  bool request_job(uint32_t sleep_interval_ms);
  void run_acquisition();
  void run_sleep_loop(uint32_t interval_ms);
  bool wait_for_job_change(uint32_t timeout_ms);
  bool wait_for_wake();
  bool send_sleep(uint32_t duration_ms, bool maintenance = false);
  bool activate_receiver(); // cancellable wait, then acquisition setup

  void update_latest_fix(const GpsData &data); // writes under mutex
  void post_fix_event();                       // post GpsData to event queue
  bool sync_system_clock(const GpsTimestamp &ts, ClockSyncSample &sample);
  bool post_time_synced_event(const ClockSyncSample &sample);
};

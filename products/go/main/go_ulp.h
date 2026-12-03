/**
 * AirGradient Go -- LP Core program interface
 *
 * The LP core pulses the external watchdog GPIO during deep sleep, keeping
 * the hardware watchdog alive.  On V3 it is also the sensor reader: it runs
 * from boot, reads the low-power sensors every second over LP I2C, shares the
 * bus with the HP core, and during deep sleep averages the reads into records
 * and wakes the HP core on touch, motion and charger events (see
 * ulp/lp_monitor.c and lp_monitor.h).
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef GO_ULP_H
#define GO_ULP_H

#include <cstdint>

#include "lp_monitor.h"

/// Select the watchdog GPIO the LP Core pulses (an LP GPIO; default
/// PIN_EXT_WDT).  Call before ulp_wdt_start().
void ulp_wdt_set_pin(int pin);

/// Start the LP Core watchdog feed program.
///
/// Loads the LP Core binary, switches the watchdog GPIO to RTCIO mode, and
/// starts the LP Core with a 60 s periodic timer.  Call after the final
/// main-CPU watchdog pulse, just before enter_sleep().  With the monitor
/// running it does nothing: ulp_monitor_enter_sleep() hands over instead.
void ulp_wdt_start();

/// Stop the LP Core watchdog feed program.
///
/// Waits briefly for any in-progress watchdog pulse to complete, then
/// halts the LP Core and clears its wakeup sources.  Safe to call when
/// the LP Core is not running (no-op).
///
/// Does NOT switch the watchdog GPIO back to regular GPIO mode -- that happens
/// naturally when init_ext_watchdog() is called later in the boot path.
void ulp_wdt_stop();

struct UlpMonitorConfig {
  int wdt_pin;
  int exp_int_pin;
  int sda_pin; ///< LP I2C pads (GPIO2/GPIO3 on the ESP32-C5)
  int scl_pin;
  uint32_t i2c_scl_hz;
  uint32_t read_period_ms;
  uint32_t wake_mask; ///< LP_WAKE_* events allowed to wake the HP core
};

/// Boot, before the HP core uses I2C (V3).  After a deep-sleep wake with an LP
/// session in LP SRAM the LP core keeps running: the HP core takes the bus
/// back through the shared lock and returns true.  Otherwise the LP core is
/// stopped, the pads are returned, and the caller starts it with
/// ulp_monitor_begin() once the HP I2C bus exists.
bool ulp_monitor_resume(const UlpMonitorConfig &config);

/// Load and start the LP core program; from here on every HP-core I2C call
/// takes the shared bus lock.
bool ulp_monitor_begin(const UlpMonitorConfig &config);

/// Sampling for the next ulp_monitor_enter_sleep() only.
void ulp_monitor_set_plan(const LpSamplingPlan &plan);

/// Last step before deep sleep: arm the LP core's sleep duties (records,
/// event wake, watchdog).  The HP core must not use I2C afterwards.
bool ulp_monitor_enter_sleep();

/// Stop the LP core for good (shutdown) and return the pads.
void ulp_monitor_stop();

/// Results of the last monitored deep sleep; nullptr after power-on or when the
/// last sleep was not monitored.
const lp_shared_t *ulp_monitor_results();

/// Log why ulp_monitor_results() has nothing (reset reason and LP state).
void ulp_monitor_log_unavailable();

/// LP_WAKE_* events that made the LP core wake the HP core (0 when none).
uint32_t ulp_monitor_wake_reasons();

/// Mark the last sleep's records as consumed.
void ulp_monitor_clear_records();

/// The LP core's last read; false when the LP core is not running or has
/// stopped producing reads.
bool ulp_monitor_latest(lp_record_t &out);

/// SPL07-003 coefficients the LP core read; nullptr until it has them.
const uint8_t *ulp_monitor_spl07_coef();

#endif // GO_ULP_H

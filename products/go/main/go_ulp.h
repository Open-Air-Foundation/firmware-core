/**
 * AirGradient Go -- LP Core Watchdog Interface
 *
 * Start/stop the LP Core watchdog feed program that pulses the external
 * watchdog GPIO during deep sleep, keeping the hardware watchdog alive.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef GO_ULP_H
#define GO_ULP_H

/// Select the watchdog GPIO the LP Core pulses (an LP GPIO; default
/// PIN_EXT_WDT).  Call before ulp_wdt_start().
void ulp_wdt_set_pin(int pin);

/// Start the LP Core watchdog feed program.
///
/// Loads the LP Core binary, switches the watchdog GPIO to RTCIO mode, and
/// starts the LP Core with a 60 s periodic timer.  Call after the final
/// main-CPU watchdog pulse, just before enter_sleep().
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

#endif // GO_ULP_H

/**
 * AirGradient Go -- LP Core Watchdog Feed
 *
 * Minimal LP Core program: pulse the external hardware watchdog GPIO
 * (LP IO set by the main CPU in wdt_lp_io) HIGH for 20 ms, then LOW.  Runs
 * periodically on the LP timer during deep sleep to keep the watchdog alive.
 *
 * The LP Core startup code calls main(), re-arms the LP timer, and halts.
 * On the next LP timer tick the LP Core wakes and runs main() again.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ulp_lp_core.h"
#include "ulp_lp_core_gpio.h"
#include "ulp_lp_core_utils.h"

#define WDT_PULSE_US 20000

// Written by the main CPU (ulp_wdt_lp_io) after loading the binary.
volatile uint32_t wdt_lp_io = LP_IO_NUM_2;

int main(void) {
  const lp_io_num_t io = (lp_io_num_t)wdt_lp_io;
  ulp_lp_core_gpio_init(io);
  ulp_lp_core_gpio_output_enable(io);
  ulp_lp_core_gpio_set_level(io, 1);
  ulp_lp_core_delay_us(WDT_PULSE_US);
  ulp_lp_core_gpio_set_level(io, 0);
  return 0;
}

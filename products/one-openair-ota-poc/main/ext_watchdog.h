/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef POC_EXT_WATCHDOG_H
#define POC_EXT_WATCHDOG_H

// Feeds the external watchdog of the ONE and Open Air boards (GPIO2, about
// 5 min timeout) through airgradient-watchdog: once now, then from a task
// every poc::kExtWatchdogFeedIntervalMs.
void ext_watchdog_start();

#endif // POC_EXT_WATCHDOG_H

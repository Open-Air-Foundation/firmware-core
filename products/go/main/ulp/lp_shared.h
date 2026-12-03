/**
 * AirGradient Go -- LP Core / HP Core shared memory layout
 *
 * One instance (`lp_shared` in the LP program, `ulp_lp_shared` on the HP
 * core) lives in LP SRAM.  On V3 the LP core runs from boot onwards: it
 * reads the low-power sensors every second, awake or asleep, and shares the
 * I2C bus with the HP core through the two-party lock below.  During deep
 * sleep it also averages the reads into records and wakes the HP core on
 * events.  Plain C so both cores compile it.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef LP_SHARED_H
#define LP_SHARED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Written by the HP core when it loads the program; LP SRAM is undefined after power-on.
#define LP_SHARED_MAGIC 0x4C504D32u // "LPM2"

#define LP_RECORD_CAPACITY 16
#define LP_SPL07_COEF_LEN 21

// Parties of the bus lock (Peterson's algorithm; no interrupts are masked).
#define LP_PARTY_LP 0u
#define LP_PARTY_HP 1u

// Events that make the LP core wake the HP core.
#define LP_WAKE_TOUCH (1u << 0)
#define LP_WAKE_MOTION (1u << 1)
#define LP_WAKE_CHARGER (1u << 2)

// Fields an lp_record_t carries.
#define LP_REC_TEMP_HUM (1u << 0)
#define LP_REC_PRESSURE (1u << 1)
#define LP_REC_CO2 (1u << 2)
#define LP_REC_BATTERY (1u << 3)

typedef struct {
  uint16_t valid;            // LP_REC_* bits
  uint16_t co2_ppm;          // S12
  uint16_t sht_t_raw;        // SHT4x temperature ticks
  uint16_t sht_rh_raw;       // SHT4x humidity ticks
  int32_t pressure_raw;      // SPL07-003, sign-extended 24-bit
  int32_t pressure_temp_raw; // SPL07-003, sign-extended 24-bit
  uint16_t battery_mv;       // BQ27742 Voltage()
  uint16_t battery_soc;      // BQ27742 StateOfCharge(), percent
  uint16_t reads;            // one-second reads averaged into this record
  uint16_t reserved;
} lp_record_t;

typedef struct {
  // --- Written by the HP core at load ---
  uint32_t magic;
  uint32_t wdt_lp_io;     // TPL5010 DONE
  uint32_t exp_int_lp_io; // TCA6408A /INT
  uint32_t sda_lp_io;     // pads the LP core switches to LP I2C while it holds the bus
  uint32_t scl_lp_io;
  uint64_t read_period_ticks; // LP timer ticks between sensor reads
  uint64_t feed_period_ticks;
  uint64_t led_test_period_ticks; // test build only: LED heartbeat in sleep, 0 = off

  // --- Bus lock: both cores ---
  volatile uint32_t bus_flag[2];
  volatile uint32_t bus_turn;

  // --- Written by the HP core under the bus lock ---
  uint32_t hp_asleep;
  uint32_t session; // incremented at every deep-sleep entry
  uint32_t wake_mask;
  uint32_t samples_wanted; // <= LP_RECORD_CAPACITY
  uint64_t first_sample_ticks;
  uint64_t sample_period_ticks;

  // --- LP core state ---
  uint32_t started;
  uint32_t seen_session;
  uint32_t expander_inputs; // last TCA6408A input port read
  uint32_t charger_vbus;    // last BQ25628 VBUS_STAT
  uint32_t spl07_coef_valid;
  uint8_t spl07_coef[LP_SPL07_COEF_LEN + 3]; // padded to a word
  uint64_t next_read_ticks;
  uint64_t last_feed_ticks;
  uint64_t next_sample_ticks;
  uint64_t next_led_ticks;
  // Sums of the reads since the last record, each with its own count.
  uint32_t acc_reads;
  uint32_t acc_th_n, acc_t, acc_rh;
  uint32_t acc_p_n;
  int64_t acc_p, acc_pt;
  uint32_t acc_co2_n, acc_co2;
  uint32_t acc_batt_n, acc_mv, acc_soc;

  // --- Written by the LP core ---
  uint32_t wake_reasons; // LP_WAKE_* that caused the HP wake
  uint32_t hp_woken;
  uint32_t i2c_errors;
  uint32_t runs;                // LP program runs since load
  uint32_t io_wakes;            // runs started by the expander /INT
  uint32_t feeds;               // watchdog pulses
  uint32_t reads;               // sensor read cycles
  uint32_t bus_busy;            // read cycles skipped because the HP core held the bus
  volatile uint32_t latest_seq; // odd while `latest` is being written
  lp_record_t latest;           // the last read cycle
  uint32_t record_count;
  lp_record_t records[LP_RECORD_CAPACITY];
} lp_shared_t;

#ifdef __cplusplus
}
#endif

#endif // LP_SHARED_H

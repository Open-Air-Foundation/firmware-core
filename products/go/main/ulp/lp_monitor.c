/**
 * AirGradient Go -- LP Core program
 *
 * Watchdog only (V1/V2, magic not set): pulse the external hardware watchdog
 * (TPL5010 DONE) every LP timer period so it does not reset the chip during
 * deep sleep.
 *
 * Monitor (V3, LP I2C on GPIO2/GPIO3), from boot onwards:
 *  - read SHT4x, SPL07-003, S12 and BQ27742 every second, awake or asleep,
 *    publishing the last read in lp_shared.latest;
 *  - share the I2C bus with the HP core: the LP core switches the two pads to
 *    LP I2C only while it holds the bus lock, and back afterwards;
 *  - while the HP core sleeps: feed the watchdog, average the reads into one
 *    record per measurement interval, and wake the HP core when the TCA6408A
 *    /INT line or the charger status reports a touch, motion or charger event.
 *
 * Register sequences follow the HP drivers (sht40.cpp, spl07_003.cpp, s12.cpp,
 * bq27742.cpp, bq25629.cpp, cap1203.cpp, lis2dh12.cpp, tca6408a.cpp).
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hal/i2c_ll.h"
#include "hal/lp_core_ll.h"
#include "hal/rtc_io_ll.h"
#include "soc/lp_i2c_reg.h"
#include "ulp_lp_core.h"
#include "ulp_lp_core_gpio.h"
#include "ulp_lp_core_i2c.h"
#include "ulp_lp_core_lp_timer_shared.h"
#include "ulp_lp_core_utils.h"

#include "lp_shared.h"

#define WDT_PULSE_US 20000

// Covers the BQ27742's clock stretch (up to 144 ms); counted in LP CPU cycles.
#define I2C_TIMEOUT_CYCLES 4000000
// A STOP is one bit time; this only bounds the wait if the controller is stuck.
#define I2C_STOP_TIMEOUT_CYCLES 20000

// A sensor that fails this many read cycles in a row (not fitted, or not
// answering) is tried again only every ABSENT_RETRY_READS read cycles.
#define ABSENT_AFTER_FAILS 3
#define ABSENT_RETRY_READS 60

// How long the LP core waits for the HP core to release the bus before it
// skips this read cycle.
#define BUS_WAIT_STEP_US 1000
#define BUS_WAIT_STEPS 100

#define TCA6408A_ADDR 0x20
#define TCA6408A_REG_INPUT 0x00
#define EXP_BIT_TOUCH (1u << 4)  // CAP1203 ALERT, active low
#define EXP_BIT_MOTION (1u << 5) // LIS2DH12 INT1, active high, latched

#define CAP1203_ADDR 0x28
#define CAP1203_REG_MAIN_CONTROL 0x00
#define CAP1203_MAIN_INT 0x01

#define LIS2DH12_ADDR 0x18
#define LIS2DH12_REG_INT1_SRC 0x31

#define BQ25628_ADDR 0x6A
#define BQ25628_REG_STATUS1 0x1E
#define BQ25628_VBUS_STAT_MASK 0x07

#define SHT4X_ADDR 0x44
#define SHT4X_CMD_MEASURE_HIGH 0xFD
#define SHT4X_MEASURE_US 10000

#define SPL07_ADDR 0x77
#define SPL07_REG_PSR 0x00
#define SPL07_REG_MEAS_CFG 0x08
#define SPL07_REG_COEF 0x10
#define SPL07_DATA_READY 0x30

#define S12_ADDR 0x68
#define S12_REG_CO2 0x06
#define S12_TRIES 5
#define S12_RETRY_US 10000

#define BQ27742_ADDR 0x55
#define BQ27742_CMD_VOLTAGE 0x08
#define BQ27742_CMD_SOC 0x2C
#define BQ27742_MAX_MV 6000
#define BQ27742_MAX_SOC 100

// LED test (test builds): LED1 on LP5036 OUT0..OUT2 = blue, green, red.
#define LP5036_ADDR 0x33
#define LP5036_REG_DEVICE_CONFIG0 0x00
#define LP5036_CHIP_EN 0x40
#define LP5036_REG_OUT0_COLOR 0x14
#define LED_HEARTBEAT_US 30000
#define LED_RESULT_US 300000
#define LED_FULL 0xFF

#define U16_MAX 0xFFFFu

volatile lp_shared_t lp_shared;

// --- Bus lock -------------------------------------------------------------
//
// Peterson's algorithm between the two cores; the fences order the flag and
// turn stores before the reads of the other party's state.

static bool bus_acquire(void) {
  lp_shared.bus_flag[LP_PARTY_LP] = 1;
  lp_shared.bus_turn = LP_PARTY_HP;
  __sync_synchronize();
  for (int step = 0; lp_shared.bus_flag[LP_PARTY_HP] != 0 && lp_shared.bus_turn == LP_PARTY_HP;
       ++step) {
    if (step >= BUS_WAIT_STEPS) {
      lp_shared.bus_flag[LP_PARTY_LP] = 0;
      __sync_synchronize();
      lp_shared.bus_busy++;
      return false;
    }
    ulp_lp_core_delay_us(BUS_WAIT_STEP_US);
  }
  // SCL first, as lp_core_i2c.c does, so the switch cannot look like a START.
  rtcio_ll_function_select((int)lp_shared.scl_lp_io, RTCIO_LL_FUNC_RTC);
  rtcio_ll_function_select((int)lp_shared.sda_lp_io, RTCIO_LL_FUNC_RTC);
  return true;
}

static void bus_release(void) {
  rtcio_ll_function_select((int)lp_shared.sda_lp_io, RTCIO_LL_FUNC_DIGITAL);
  rtcio_ll_function_select((int)lp_shared.scl_lp_io, RTCIO_LL_FUNC_DIGITAL);
  __sync_synchronize();
  lp_shared.bus_flag[LP_PARTY_LP] = 0;
}

// --- I2C -------------------------------------------------------------------

// The ESP-IDF LP I2C driver returns on a NACK without a STOP, which leaves the
// bus mid-transaction: the next transfer, the HP core's or the LP core's own
// after a pad switch, then fails. Send the STOP the driver left out (the HP
// driver does the same after a NACK).
static void i2c_fail(void) {
  lp_shared.i2c_errors++;
  i2c_dev_t *const hw = I2C_LL_GET_HW(LP_I2C_NUM_0);
  const uint32_t done = 1u << LP_I2C_TRANS_COMPLETE_INT_ST_S;
  const i2c_ll_hw_cmd_t stop = {.op_code = I2C_LL_CMD_STOP};
  i2c_ll_clear_intr_mask(hw, done);
  i2c_ll_master_write_cmd_reg(hw, stop, 0);
  i2c_ll_update(hw);
  i2c_ll_start_trans(hw);
  uint32_t raw = 0;
  for (uint32_t i = 0; i < I2C_STOP_TIMEOUT_CYCLES && (raw & done) == 0; ++i) {
    ulp_lp_core_delay_cycles(1);
    i2c_ll_get_intr_raw_mask(hw, &raw);
  }
  i2c_ll_clear_intr_mask(hw, done);
}

static bool i2c_write(uint8_t addr, const uint8_t *data, size_t len) {
  if (lp_core_i2c_master_write_to_device(LP_I2C_NUM_0, addr, data, len, I2C_TIMEOUT_CYCLES) ==
      ESP_OK) {
    return true;
  }
  i2c_fail();
  return false;
}

static bool i2c_read(uint8_t addr, uint8_t *data, size_t len) {
  if (lp_core_i2c_master_read_from_device(LP_I2C_NUM_0, addr, data, len, I2C_TIMEOUT_CYCLES) ==
      ESP_OK) {
    return true;
  }
  i2c_fail();
  return false;
}

static bool i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *data, size_t len) {
  if (lp_core_i2c_master_write_read_device(LP_I2C_NUM_0, addr, &reg, 1, data, len,
                                           I2C_TIMEOUT_CYCLES) == ESP_OK) {
    return true;
  }
  i2c_fail();
  return false;
}

// --- Sensor presence -----------------------------------------------------------

typedef struct {
  uint8_t fails; // consecutive failed read cycles, capped at ABSENT_AFTER_FAILS
  uint8_t skip;  // read cycles left before the next try
} presence_t;

static presence_t s_sht4x;
static presence_t s_spl07;
static presence_t s_s12;
static presence_t s_gauge;

static bool presence_due(presence_t *p) {
  if (p->skip == 0) {
    return true;
  }
  p->skip--;
  return false;
}

// ok: the read gave a value, or it saw no bus error (the SPL07 may simply have
// no new data yet).
static void presence_update(presence_t *p, bool ok) {
  if (ok) {
    p->fails = 0;
    return;
  }
  if (p->fails < ABSENT_AFTER_FAILS) {
    p->fails++;
  }
  if (p->fails >= ABSENT_AFTER_FAILS) {
    p->skip = ABSENT_RETRY_READS;
  }
}

// --- Watchdog --------------------------------------------------------------

static void pulse_watchdog(void) {
  const lp_io_num_t io = (lp_io_num_t)lp_shared.wdt_lp_io;
  ulp_lp_core_gpio_set_level(io, 1);
  ulp_lp_core_delay_us(WDT_PULSE_US);
  ulp_lp_core_gpio_set_level(io, 0);
  lp_shared.feeds++;
}

static void claim_watchdog_pin(void) {
  const lp_io_num_t io = (lp_io_num_t)lp_shared.wdt_lp_io;
  ulp_lp_core_gpio_init(io);
  ulp_lp_core_gpio_output_enable(io);
}

// --- Event sources (HP core asleep) ----------------------------------------

static bool read_expander(uint8_t *inputs) {
  // Reading the input port also releases the expander's /INT.
  return i2c_read_reg(TCA6408A_ADDR, TCA6408A_REG_INPUT, inputs, 1);
}

static void clear_touch_interrupt(void) {
  uint8_t control = 0;
  if (!i2c_read_reg(CAP1203_ADDR, CAP1203_REG_MAIN_CONTROL, &control, 1)) {
    return;
  }
  if ((control & CAP1203_MAIN_INT) != 0) {
    const uint8_t cmd[2] = {CAP1203_REG_MAIN_CONTROL, (uint8_t)(control & ~CAP1203_MAIN_INT)};
    (void)i2c_write(CAP1203_ADDR, cmd, sizeof(cmd));
  }
}

static void ack_motion_interrupt(void) {
  uint8_t src = 0;
  (void)i2c_read_reg(LIS2DH12_ADDR, LIS2DH12_REG_INT1_SRC, &src, 1);
}

static bool read_vbus_stat(uint32_t *vbus) {
  uint8_t status = 0;
  if (!i2c_read_reg(BQ25628_ADDR, BQ25628_REG_STATUS1, &status, 1)) {
    return false;
  }
  *vbus = status & BQ25628_VBUS_STAT_MASK;
  return true;
}

// The charger's 256 us /INT pulse may be missed, so its status is also polled
// every read cycle: any VBUS_STAT change (plug, unplug, source type) counts.
static uint32_t poll_charger(void) {
  uint32_t vbus = 0;
  if (!read_vbus_stat(&vbus) || vbus == lp_shared.charger_vbus) {
    return 0;
  }
  lp_shared.charger_vbus = vbus;
  return LP_WAKE_CHARGER;
}

static uint32_t expander_events(void) {
  uint8_t inputs = 0;
  if (!read_expander(&inputs)) {
    return 0;
  }
  const uint32_t changed = (inputs ^ lp_shared.expander_inputs) & 0xFFu;
  uint32_t events = 0;
  if ((changed & EXP_BIT_TOUCH) != 0 && (inputs & EXP_BIT_TOUCH) == 0) {
    events |= LP_WAKE_TOUCH;
    clear_touch_interrupt();
  }
  if ((changed & EXP_BIT_MOTION) != 0 && (inputs & EXP_BIT_MOTION) != 0) {
    events |= LP_WAKE_MOTION;
    ack_motion_interrupt();
  }
  if (events != 0) {
    // The cleared sources release their lines; take that as the new baseline.
    (void)read_expander(&inputs);
  }
  lp_shared.expander_inputs = inputs;
  return events;
}

// --- LED test ----------------------------------------------------------------

static bool led_test_enabled(void) { return lp_shared.led_test_period_ticks != 0; }

// Call with the bus held. A visible blink proves that the LP core runs and
// that LP I2C works during deep sleep.
static void led_flash(uint8_t blue, uint8_t green, uint8_t red, uint32_t on_us) {
  const uint8_t enable[2] = {LP5036_REG_DEVICE_CONFIG0, LP5036_CHIP_EN};
  if (!i2c_write(LP5036_ADDR, enable, sizeof(enable))) {
    return;
  }
  const uint8_t on[3] = {blue, green, red};
  for (uint8_t i = 0; i < 3; ++i) {
    const uint8_t cmd[2] = {(uint8_t)(LP5036_REG_OUT0_COLOR + i), on[i]};
    (void)i2c_write(LP5036_ADDR, cmd, sizeof(cmd));
  }
  ulp_lp_core_delay_us(on_us);
  for (uint8_t i = 0; i < 3; ++i) {
    const uint8_t cmd[2] = {(uint8_t)(LP5036_REG_OUT0_COLOR + i), 0};
    (void)i2c_write(LP5036_ADDR, cmd, sizeof(cmd));
  }
}

// Green: every sensor read; yellow: some; red: none.
static void led_show_record(uint16_t valid) {
  const uint16_t all = LP_REC_TEMP_HUM | LP_REC_PRESSURE | LP_REC_CO2 | LP_REC_BATTERY;
  if (valid == all) {
    led_flash(0, LED_FULL, 0, LED_RESULT_US);
  } else if (valid != 0) {
    led_flash(0, LED_FULL, LED_FULL, LED_RESULT_US);
  } else {
    led_flash(0, 0, LED_FULL, LED_RESULT_US);
  }
}

// --- Sensors (bus held) ----------------------------------------------------

// SHT4x CRC-8: polynomial 0x31, init 0xFF, no final XOR.
static uint8_t sht_crc(const uint8_t *data) {
  uint8_t crc = 0xFF;
  for (int i = 0; i < 2; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x80) != 0 ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
  }
  return crc;
}

static bool sht4x_start(void) {
  const uint8_t cmd = SHT4X_CMD_MEASURE_HIGH;
  return i2c_write(SHT4X_ADDR, &cmd, 1);
}

static void sht4x_finish(lp_record_t *rec) {
  uint8_t raw[6];
  if (!i2c_read(SHT4X_ADDR, raw, sizeof(raw)) || sht_crc(&raw[0]) != raw[2] ||
      sht_crc(&raw[3]) != raw[5]) {
    return;
  }
  rec->sht_t_raw = (uint16_t)((raw[0] << 8) | raw[1]);
  rec->sht_rh_raw = (uint16_t)((raw[3] << 8) | raw[4]);
  rec->valid |= LP_REC_TEMP_HUM;
}

static int32_t sign_extend_24(uint32_t value) {
  return (value & 0x800000u) != 0 ? (int32_t)value - 0x1000000 : (int32_t)value;
}

static void read_spl07_coefficients(void) {
  uint8_t coef[LP_SPL07_COEF_LEN];
  if (!i2c_read_reg(SPL07_ADDR, SPL07_REG_COEF, coef, sizeof(coef))) {
    return;
  }
  for (int i = 0; i < LP_SPL07_COEF_LEN; ++i) {
    lp_shared.spl07_coef[i] = coef[i];
  }
  lp_shared.spl07_coef_valid = 1;
}

// The HP core leaves the SPL07-003 in continuous 1 Hz pressure + temperature mode.
static void read_spl07(lp_record_t *rec) {
  if (!lp_shared.spl07_coef_valid) {
    read_spl07_coefficients();
  }
  uint8_t status = 0;
  if (!i2c_read_reg(SPL07_ADDR, SPL07_REG_MEAS_CFG, &status, 1) ||
      (status & SPL07_DATA_READY) != SPL07_DATA_READY) {
    return;
  }
  uint8_t raw[6];
  if (!i2c_read_reg(SPL07_ADDR, SPL07_REG_PSR, raw, sizeof(raw))) {
    return;
  }
  rec->pressure_raw = sign_extend_24(((uint32_t)raw[0] << 16) | ((uint32_t)raw[1] << 8) | raw[2]);
  rec->pressure_temp_raw =
      sign_extend_24(((uint32_t)raw[3] << 16) | ((uint32_t)raw[4] << 8) | raw[5]);
  rec->valid |= LP_REC_PRESSURE;
}

// The S12 measures continuously; it may NACK while waking, so retry.
static void read_s12(lp_record_t *rec) {
  uint8_t raw[2];
  for (int attempt = 0; attempt < S12_TRIES; ++attempt) {
    if (attempt > 0) {
      ulp_lp_core_delay_us(S12_RETRY_US);
    }
    if (i2c_read_reg(S12_ADDR, S12_REG_CO2, raw, sizeof(raw))) {
      rec->co2_ppm = (uint16_t)((raw[0] << 8) | raw[1]);
      rec->valid |= LP_REC_CO2;
      return;
    }
  }
}

static bool read_gauge_word(uint8_t cmd, uint16_t *value) {
  uint8_t raw[2];
  if (!i2c_read_reg(BQ27742_ADDR, cmd, raw, sizeof(raw))) {
    return false;
  }
  *value = (uint16_t)(raw[0] | (raw[1] << 8));
  return true;
}

static void read_gauge(lp_record_t *rec) {
  uint16_t mv = 0;
  uint16_t soc = 0;
  if (!read_gauge_word(BQ27742_CMD_VOLTAGE, &mv) || !read_gauge_word(BQ27742_CMD_SOC, &soc) ||
      mv == 0 || mv > BQ27742_MAX_MV || soc > BQ27742_MAX_SOC) {
    return;
  }
  rec->battery_mv = mv;
  rec->battery_soc = soc;
  rec->valid |= LP_REC_BATTERY;
}

// --- Records -----------------------------------------------------------------

static void store_record(volatile lp_record_t *dst, const lp_record_t *src) {
  dst->valid = src->valid;
  dst->co2_ppm = src->co2_ppm;
  dst->sht_t_raw = src->sht_t_raw;
  dst->sht_rh_raw = src->sht_rh_raw;
  dst->pressure_raw = src->pressure_raw;
  dst->pressure_temp_raw = src->pressure_temp_raw;
  dst->battery_mv = src->battery_mv;
  dst->battery_soc = src->battery_soc;
  dst->reads = src->reads;
  dst->reserved = 0;
}

// Seqlock: the HP core reads `latest` without the bus lock and retries while
// the sequence is odd or changes under it.
static void publish_latest(const lp_record_t *rec) {
  lp_shared.latest_seq++;
  __sync_synchronize();
  store_record(&lp_shared.latest, rec);
  __sync_synchronize();
  lp_shared.latest_seq++;
}

static void reset_window(void) {
  lp_shared.acc_reads = 0;
  lp_shared.acc_th_n = 0;
  lp_shared.acc_t = 0;
  lp_shared.acc_rh = 0;
  lp_shared.acc_p_n = 0;
  lp_shared.acc_p = 0;
  lp_shared.acc_pt = 0;
  lp_shared.acc_co2_n = 0;
  lp_shared.acc_co2 = 0;
  lp_shared.acc_batt_n = 0;
  lp_shared.acc_mv = 0;
  lp_shared.acc_soc = 0;
}

static void accumulate(const lp_record_t *rec) {
  lp_shared.acc_reads++;
  if ((rec->valid & LP_REC_TEMP_HUM) != 0) {
    lp_shared.acc_th_n++;
    lp_shared.acc_t += rec->sht_t_raw;
    lp_shared.acc_rh += rec->sht_rh_raw;
  }
  if ((rec->valid & LP_REC_PRESSURE) != 0) {
    lp_shared.acc_p_n++;
    lp_shared.acc_p += rec->pressure_raw;
    lp_shared.acc_pt += rec->pressure_temp_raw;
  }
  if ((rec->valid & LP_REC_CO2) != 0) {
    lp_shared.acc_co2_n++;
    lp_shared.acc_co2 += rec->co2_ppm;
  }
  if ((rec->valid & LP_REC_BATTERY) != 0) {
    lp_shared.acc_batt_n++;
    lp_shared.acc_mv += rec->battery_mv;
    lp_shared.acc_soc += rec->battery_soc;
  }
}

static uint32_t rounded_mean(uint32_t sum, uint32_t n) { return (sum + n / 2) / n; }

// One record: the mean of every read since the last record, field by field.
static uint16_t close_window(void) {
  lp_record_t rec = {0};
  rec.reads = (uint16_t)(lp_shared.acc_reads < U16_MAX ? lp_shared.acc_reads : U16_MAX);
  if (lp_shared.acc_th_n > 0) {
    rec.sht_t_raw = (uint16_t)rounded_mean(lp_shared.acc_t, lp_shared.acc_th_n);
    rec.sht_rh_raw = (uint16_t)rounded_mean(lp_shared.acc_rh, lp_shared.acc_th_n);
    rec.valid |= LP_REC_TEMP_HUM;
  }
  if (lp_shared.acc_p_n > 0) {
    rec.pressure_raw = (int32_t)(lp_shared.acc_p / (int64_t)lp_shared.acc_p_n);
    rec.pressure_temp_raw = (int32_t)(lp_shared.acc_pt / (int64_t)lp_shared.acc_p_n);
    rec.valid |= LP_REC_PRESSURE;
  }
  if (lp_shared.acc_co2_n > 0) {
    rec.co2_ppm = (uint16_t)rounded_mean(lp_shared.acc_co2, lp_shared.acc_co2_n);
    rec.valid |= LP_REC_CO2;
  }
  if (lp_shared.acc_batt_n > 0) {
    rec.battery_mv = (uint16_t)rounded_mean(lp_shared.acc_mv, lp_shared.acc_batt_n);
    rec.battery_soc = (uint16_t)rounded_mean(lp_shared.acc_soc, lp_shared.acc_batt_n);
    rec.valid |= LP_REC_BATTERY;
  }
  store_record(&lp_shared.records[lp_shared.record_count], &rec);
  lp_shared.record_count++;
  reset_window();
  return rec.valid;
}

// --- Cycles ----------------------------------------------------------------

static bool hp_asleep(void) { return lp_shared.hp_asleep != 0 && lp_shared.hp_woken == 0; }

// Deep-sleep entry seen: baseline the event sources and start a new window.
static bool start_session(uint64_t now) {
  if (!bus_acquire()) {
    return false; // retried on the next run
  }
  lp_shared.seen_session = lp_shared.session;
  reset_window();
  lp_shared.next_sample_ticks = now + lp_shared.first_sample_ticks;
  lp_shared.last_feed_ticks = now; // the HP core fed the watchdog before sleeping
  lp_shared.next_led_ticks = now;
  claim_watchdog_pin();

  // Release latched sources so the next event changes the expander input.
  clear_touch_interrupt();
  ack_motion_interrupt();
  uint8_t inputs = 0;
  if (read_expander(&inputs)) {
    lp_shared.expander_inputs = inputs;
  }
  uint32_t vbus = 0;
  if (read_vbus_stat(&vbus)) {
    lp_shared.charger_vbus = vbus;
  }
  ulp_lp_core_gpio_clear_intr_status();
  bus_release();
  return true;
}

// Returns the LP_WAKE_* events found (only while the HP core sleeps).
static uint32_t read_cycle(uint64_t now) {
  lp_record_t rec = {0};
  rec.reads = 1;

  // The SHT4x measures for ~8 ms; the bus is free for the HP core meanwhile.
  const bool sht_due = presence_due(&s_sht4x);
  uint32_t errors = lp_shared.i2c_errors;
  bool sht_started = false;
  if (sht_due) {
    if (!bus_acquire()) {
      return 0;
    }
    sht_started = sht4x_start();
    bus_release();
    ulp_lp_core_delay_us(SHT4X_MEASURE_US);
  }
  if (!bus_acquire()) {
    return 0;
  }
  if (sht_started) {
    sht4x_finish(&rec);
  }
  if (sht_due) {
    presence_update(&s_sht4x, (rec.valid & LP_REC_TEMP_HUM) != 0 || lp_shared.i2c_errors == errors);
  }
  if (presence_due(&s_spl07)) {
    errors = lp_shared.i2c_errors;
    read_spl07(&rec);
    presence_update(&s_spl07, (rec.valid & LP_REC_PRESSURE) != 0 || lp_shared.i2c_errors == errors);
  }
  if (presence_due(&s_s12)) {
    errors = lp_shared.i2c_errors;
    read_s12(&rec);
    presence_update(&s_s12, (rec.valid & LP_REC_CO2) != 0 || lp_shared.i2c_errors == errors);
  }
  if (presence_due(&s_gauge)) {
    errors = lp_shared.i2c_errors;
    read_gauge(&rec);
    presence_update(&s_gauge, (rec.valid & LP_REC_BATTERY) != 0 || lp_shared.i2c_errors == errors);
  }
  publish_latest(&rec);
  lp_shared.reads++;

  uint32_t events = 0;
  if (hp_asleep() && lp_shared.seen_session == lp_shared.session) {
    accumulate(&rec);
    if (lp_shared.record_count < lp_shared.samples_wanted && now >= lp_shared.next_sample_ticks) {
      const uint16_t valid = close_window();
      lp_shared.next_sample_ticks += lp_shared.sample_period_ticks;
      if (led_test_enabled()) {
        led_show_record(valid);
      }
    }
    events |= poll_charger();
  }
  bus_release();
  return events;
}

static void run_monitor(void) {
  const uint32_t cause = ulp_lp_core_get_wakeup_cause();
  uint64_t now = ulp_lp_core_lp_timer_get_cycle_count();

  lp_shared.runs++;
  if ((cause & LP_CORE_LL_WAKEUP_SOURCE_LP_IO) != 0) {
    lp_shared.io_wakes++;
  }
  if (!lp_shared.started) {
    lp_shared.started = 1;
    lp_shared.next_read_ticks = now;
  }
  if (lp_shared.hp_asleep != 0 && lp_shared.seen_session != lp_shared.session) {
    (void)start_session(now);
  }
  const bool in_session = hp_asleep() && lp_shared.seen_session == lp_shared.session;

  if (in_session && now - lp_shared.last_feed_ticks >= lp_shared.feed_period_ticks) {
    pulse_watchdog();
    lp_shared.last_feed_ticks = now;
  }

  uint32_t events = 0;
  if ((cause & LP_CORE_LL_WAKEUP_SOURCE_LP_IO) != 0) {
    if (in_session && bus_acquire()) {
      events |= expander_events();
      bus_release();
    }
    ulp_lp_core_gpio_clear_intr_status();
  }

  if (now >= lp_shared.next_read_ticks) {
    events |= read_cycle(now);
    while (lp_shared.next_read_ticks <= now) {
      lp_shared.next_read_ticks += lp_shared.read_period_ticks;
    }
  }

  events &= lp_shared.wake_mask;
  if (in_session && events != 0) {
    if (led_test_enabled() && bus_acquire()) {
      led_flash(LED_FULL, LED_FULL, LED_FULL, LED_RESULT_US);
      bus_release();
    }
    lp_shared.wake_reasons |= events;
    lp_shared.hp_woken = 1;
    ulp_lp_core_wakeup_main_processor();
  }

  if (in_session && led_test_enabled() && now >= lp_shared.next_led_ticks && bus_acquire()) {
    led_flash(LED_FULL, 0, 0, LED_HEARTBEAT_US);
    bus_release();
    while (lp_shared.next_led_ticks <= now) {
      lp_shared.next_led_ticks += lp_shared.led_test_period_ticks;
    }
  }

  // Next timer wake: the next read, or a watchdog feed or LED blink if earlier.
  uint64_t next = lp_shared.next_read_ticks;
  if (in_session) {
    const uint64_t feed = lp_shared.last_feed_ticks + lp_shared.feed_period_ticks;
    if (feed < next) {
      next = feed;
    }
    if (led_test_enabled() && lp_shared.next_led_ticks < next) {
      next = lp_shared.next_led_ticks;
    }
  }
  now = ulp_lp_core_lp_timer_get_cycle_count();
  ulp_lp_core_lp_timer_set_wakeup_ticks(next > now ? next - now : 1);
}

int main(void) {
  if (lp_shared.magic == LP_SHARED_MAGIC) {
    run_monitor();
  } else {
    // Watchdog only: the LP timer restarts this program every period.
    claim_watchdog_pin();
    pulse_watchdog();
  }
  return 0;
}

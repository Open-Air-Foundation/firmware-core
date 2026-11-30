/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "poc_sensors.h"

#include <cstdio>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ag_i2c.h"
#include "airgradient_uart.h"
#include "drivers/pms5003/pms5003.h"
#include "drivers/pms5003/pms5003t.h"
#include "drivers/s8/s8.h"
#include "drivers/sgp41/sgp41.h"
#include "drivers/sht40/sht40.h"
#include "drivers/sps30/sps30.h"

#include "esp_app_desc.h"
#include "sensirion_gas_index_algorithm.h"

#include "poc_config.h"
#include "poc_display.h"
#include "poc_epaper.h"
#include "wifi_sta.h"

static constexpr const char *TAG = "poc_meas";

namespace {

struct UartPins {
  int port;
  int rx;
  int tx;
};
constexpr UartPins kUart1 = {UART_NUM_1, poc::kUart1Rx, poc::kUart1Tx};
constexpr UartPins kUart0 = {UART_NUM_0, poc::kUart0Rx, poc::kUart0Tx};
constexpr UartPins kGen10Co2Uart = {UART_NUM_1, poc::kGen10Co2Rx, poc::kGen10Co2Tx};
constexpr UartPins kGen10PmUart = {UART_NUM_0, poc::kGen10PmRx, poc::kGen10PmTx};

struct Board {
  bool one = false;
  bool gen10 = false;
  bool display = false;
  i2c_master_bus_handle_t i2c = nullptr;
  SHT40 *sht = nullptr;
  SGP41 *sgp = nullptr;
  S8 *s8 = nullptr;
  PMSensor *pm[2] = {nullptr, nullptr};
  const char *pm_port[2] = {"-", "-"};
};

Board s_board;

AirgradientUART *open_uart(const UartPins &p) {
  auto *uart = new AirgradientUART(p.port, p.rx, p.tx);
  if (!uart->begin(poc::kSensorBaud)) {
    delete uart;
    return nullptr;
  }
  return uart;
}

// Returns the S8 if one answers on this port; frees the port otherwise.
S8 *probe_s8(const UartPins &p) {
  AirgradientUART *uart = open_uart(p);
  if (uart == nullptr) {
    return nullptr;
  }
  auto *s8 = new S8(*uart);
  if (s8->init()) {
    return s8;
  }
  delete s8;
  uart->end();
  delete uart;
  return nullptr;
}

PMSensor *probe_pm(const UartPins &p, bool pms5003t) {
  AirgradientUART *uart = open_uart(p);
  if (uart == nullptr) {
    return nullptr;
  }
  PMSensor *pm = pms5003t ? static_cast<PMSensor *>(new PMS5003T(*uart))
                          : static_cast<PMSensor *>(new PMS5003(*uart));
  if (pm->init()) {
    return pm;
  }
  delete pm;
  uart->end();
  delete uart;
  return nullptr;
}

const char *board_name() {
  if (s_board.gen10) {
    return "gen10";
  }
  return s_board.one ? "one" : "openair";
}

void detect() {
  // The gen 10 has no expansion power switch (its GPIO4 is a UART RX); the
  // ONE and Open Air power their sensors through GPIO4.
  s_board.gen10 = poc::kGen10Hw;
  if (!s_board.gen10) {
    gpio_reset_pin(static_cast<gpio_num_t>(poc::kExpansionPowerGpio));
    gpio_set_direction(static_cast<gpio_num_t>(poc::kExpansionPowerGpio), GPIO_MODE_OUTPUT);
    gpio_set_level(static_cast<gpio_num_t>(poc::kExpansionPowerGpio), 1);
  }

  i2c_master_bus_config_t cfg = {};
  cfg.i2c_port = I2C_NUM_0;
  cfg.sda_io_num = static_cast<gpio_num_t>(poc::kI2cSda);
  cfg.scl_io_num = static_cast<gpio_num_t>(poc::kI2cScl);
  cfg.clk_source = I2C_CLK_SRC_DEFAULT;
  cfg.glitch_ignore_cnt = 7;
  cfg.flags.enable_internal_pullup = true;
  if (i2c_new_master_bus(&cfg, &s_board.i2c) != ESP_OK) {
    ESP_LOGE(TAG, "I2C bus init failed");
    s_board.i2c = nullptr;
  }
  vTaskDelay(pdMS_TO_TICKS(poc::kSensorPowerUpMs));

  if (s_board.gen10) {
    s_board.display = poc_epaper_init(esp_app_get_description()->version);
  }
  if (s_board.i2c != nullptr) {
    s_board.one = !s_board.gen10 &&
                  i2c_device_present(s_board.i2c, poc::kOledAddr, poc::kI2cProbeTimeoutMs);
    s_board.display = s_board.display || (s_board.one && poc_display_init(s_board.i2c));
    if (s_board.one && s_board.display) {
      poc_display_splash(esp_app_get_description()->version);
      vTaskDelay(pdMS_TO_TICKS(poc::kSplashMs));
    }
    if (i2c_device_present(s_board.i2c, SHT40::ADDRESS_DEFAULT, poc::kI2cProbeTimeoutMs)) {
      s_board.sht = new SHT40(s_board.i2c);
      if (!s_board.sht->init()) {
        delete s_board.sht;
        s_board.sht = nullptr;
      }
    }
    if (i2c_device_present(s_board.i2c, SGP41::ADDRESS, poc::kI2cProbeTimeoutMs)) {
      s_board.sgp = new SGP41(s_board.i2c);
      if (!s_board.sgp->init()) {
        delete s_board.sgp;
        s_board.sgp = nullptr;
      }
    }
  }

  // Gen 10: Senseair CO2 (S88 or S12, Modbus at 0xFE) on UART1 routed to
  // GPIO 4/5; PM from an SPS30 on I2C, else a PMS5003 on UART0.
  if (s_board.gen10) {
    s_board.s8 = probe_s8(kGen10Co2Uart);
    const char *pm_type = "none";
    if (s_board.i2c != nullptr &&
        i2c_device_present(s_board.i2c, poc::kSps30Addr, poc::kI2cProbeTimeoutMs)) {
      auto *sps = new SPS30(s_board.i2c);
      if (sps->init()) {
        s_board.pm[0] = sps;
        pm_type = "SPS30";
      } else {
        delete sps;
      }
    }
    if (s_board.pm[0] == nullptr) {
      s_board.pm[0] = probe_pm(kGen10PmUart, false);
      if (s_board.pm[0] != nullptr) {
        pm_type = "PMS5003";
      }
    }
    ESP_LOGI(TAG, "board=gen10 epaper=%d sht40=%d sgp41=%d co2=%s pm=%s",
             s_board.display ? 1 : 0, s_board.sht ? 1 : 0, s_board.sgp ? 1 : 0,
             s_board.s8 ? "senseair" : "none", pm_type);
    return;
  }

  // S8 on UART1, then UART0; PM sensors on the ports S8 does not use.
  const bool pms5003t = !s_board.one;
  bool uart0_free = true;
  bool uart1_free = true;
  s_board.s8 = probe_s8(kUart1);
  if (s_board.s8 != nullptr) {
    uart1_free = false;
  } else {
    s_board.s8 = probe_s8(kUart0);
    if (s_board.s8 != nullptr) {
      uart0_free = false;
    }
  }
  int n = 0;
  if (uart0_free) {
    s_board.pm[n] = probe_pm(kUart0, pms5003t);
    if (s_board.pm[n] != nullptr) {
      s_board.pm_port[n++] = "uart0";
    }
  }
  if (uart1_free) {
    s_board.pm[n] = probe_pm(kUart1, pms5003t);
    if (s_board.pm[n] != nullptr) {
      s_board.pm_port[n++] = "uart1";
    }
  }

  ESP_LOGI(TAG, "board=%s oled=%d sht40=%d sgp41=%d s8=%s pm=%s%s%s pm_type=%s",
           s_board.one ? "one" : "openair", s_board.one ? 1 : 0, s_board.sht ? 1 : 0,
           s_board.sgp ? 1 : 0, s_board.s8 ? (uart1_free ? "uart0" : "uart1") : "none",
           s_board.pm_port[0], s_board.pm[1] ? "+" : "", s_board.pm[1] ? s_board.pm_port[1] : "",
           pms5003t ? "PMS5003T" : "PMS5003");
}

void fmt_float(char *buf, size_t len, bool valid, float v) {
  if (valid) {
    snprintf(buf, len, "%.1f", static_cast<double>(v));
  } else {
    snprintf(buf, len, "-");
  }
}

void fmt_int(char *buf, size_t len, bool valid, int v) {
  if (valid) {
    snprintf(buf, len, "%d", v);
  } else {
    snprintf(buf, len, "-");
  }
}

// VOC / NOx index state, fed once per kSgpSampleIntervalMs.
GasIndexAlgorithmParams s_voc_params;
GasIndexAlgorithmParams s_nox_params;
TVOCNOxData s_voc;
bool s_voc_ok = false;

void sample_sgp41() {
  if (s_board.sgp == nullptr) {
    return;
  }
  TVOCNOxData raw;
  if (!s_board.sgp->read(raw) || !raw.is_tvoc_raw_valid() || !raw.is_nox_raw_valid()) {
    return;
  }
  s_voc = raw;
  int32_t voc_index = 0;
  int32_t nox_index = 0;
  GasIndexAlgorithm_process(&s_voc_params, raw.tvoc_raw, &voc_index);
  GasIndexAlgorithm_process(&s_nox_params, raw.nox_raw, &nox_index);
  // The algorithm reports 0 until its start-up phase is over.
  s_voc.tvoc_index = voc_index > 0 ? static_cast<int>(voc_index) : MeasuresInvalid::TVOC;
  s_voc.nox_index = nox_index > 0 ? static_cast<int>(nox_index) : MeasuresInvalid::NOX;
  s_voc_ok = true;
}

void read_and_log() {
  CO2Data co2;
  PMData pm;
  TempHumData th;
  const bool co2_ok = s_board.s8 != nullptr && s_board.s8->read(co2) && co2.is_valid();
  const bool pm_ok = s_board.pm[0] != nullptr && s_board.pm[0]->read(pm) && pm.is_pm_25_valid();
  bool th_ok = false;
  if (s_board.sht != nullptr) {
    th_ok = s_board.sht->read(th);
  } else if (pm_ok && s_board.pm[0]->supports_temp_hum()) {
    th = s_board.pm[0]->temp_hum_data();
    th_ok = true;
  }
  th_ok = th_ok && th.is_temp_valid() && th.is_hum_valid();
  if (s_board.sgp != nullptr && th_ok) {
    s_board.sgp->set_compensation(th.temperature, th.humidity);
  }

  char c[12], p[12], t[12], h[12], hi[12], vi[12], ni[12], vr[12], nr[12];
  fmt_int(c, sizeof(c), co2_ok, co2.co2);
  fmt_float(p, sizeof(p), pm_ok, pm.pm_25);
  fmt_float(t, sizeof(t), th_ok, th.temperature);
  fmt_float(h, sizeof(h), th_ok, th.humidity);
  fmt_int(hi, sizeof(hi), th_ok, static_cast<int>(th.humidity + 0.5f));
  fmt_int(vi, sizeof(vi), s_voc_ok && s_voc.is_tvoc_index_valid(), s_voc.tvoc_index);
  fmt_int(ni, sizeof(ni), s_voc_ok && s_voc.is_nox_index_valid(), s_voc.nox_index);
  fmt_int(vr, sizeof(vr), s_voc_ok, s_voc.tvoc_raw);
  fmt_int(nr, sizeof(nr), s_voc_ok, s_voc.nox_raw);
  ESP_LOGI(TAG,
           "meas board=%s co2=%s pm25=%s temp=%s hum=%s tvoc_raw=%s nox_raw=%s voc_index=%s "
           "nox_index=%s",
           board_name(), c, p, t, h, vr, nr, vi, ni);

  if (s_board.display) {
    char pd[12];
    fmt_int(pd, sizeof(pd), pm_ok, static_cast<int>(pm.pm_25 + 0.5f));
    const PocDisplayValues v{th_ok ? t : nullptr,  th_ok ? hi : nullptr,
                             co2_ok ? c : nullptr, pm_ok ? pd : nullptr,
                             s_voc_ok && s_voc.is_tvoc_index_valid() ? vi : nullptr,
                             s_voc_ok && s_voc.is_nox_index_valid() ? ni : nullptr};
    if (s_board.gen10) {
      poc_epaper_show(v);
    } else {
      poc_display_show(v);
    }
  }
}

void sensor_task(void *) {
  detect();
  GasIndexAlgorithm_init_with_sampling_interval(
      &s_voc_params, GasIndexAlgorithm_ALGORITHM_TYPE_VOC, poc::kSgpSampleIntervalMs / 1000.0f);
  GasIndexAlgorithm_init_with_sampling_interval(
      &s_nox_params, GasIndexAlgorithm_ALGORITHM_TYPE_NOX, poc::kSgpSampleIntervalMs / 1000.0f);
  uint32_t since_report_ms = poc::kMeasureIntervalMs;
  while (true) {
    sample_sgp41();
    if (since_report_ms >= poc::kMeasureIntervalMs) {
      since_report_ms = 0;
      read_and_log();
    }
    vTaskDelay(pdMS_TO_TICKS(poc::kSgpSampleIntervalMs));
    since_report_ms += poc::kSgpSampleIntervalMs;
  }
}

} // namespace

void poc_sensors_start() {
  xTaskCreate(sensor_task, "poc_meas", poc::kSensorTaskStack, nullptr, 4, nullptr);
}

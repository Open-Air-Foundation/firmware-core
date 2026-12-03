/**
 * AirGradient Go — GoHardwareBoard Implementation
 *
 * Real ESP-IDF hardware implementation of the GoBoard interface.
 * Contains all hardware init calls, driver creation, and bus management
 * moved from main.cpp.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "go_hardware_board.h"
#include "go_input.h"

#include <cassert>
#include <cmath>
#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <driver/spi_master.h>
#include <esp_app_desc.h>
#include <esp_efuse.h>
#include <esp_system.h>
#include <nvs_flash.h>

#include "ag_log.h"
#include "airgradient_uart.h"
#include "backends/rtc_payload_cache_storage.h"
#include "cap1203.h"
#include "common.h"
#include "drivers/bq25629/bq25629_bms.h"
#include "drivers/bq27427/bq27427.h"
#include "drivers/bq27742/bq27742.h"
#include "drivers/dps368/dps368.h"
#include "drivers/s12/s12.h"
#include "drivers/scd4x/scd4x.h"
#include "drivers/sgp41/sgp41.h"
#include "drivers/sht40/sht40.h"
#include "drivers/spl07_003/spl07_003.h"
#include "drivers/sps30/sps30.h"
#include "drivers/stcc4/stcc4.h"
#include "esp_efuse_custom_table.h"
#include "accel/lis2dh12.h"
#include "gps/gps_driver.h"
#include "native_gpio.h"
#include "nvs_config_store.h"
#include "rtos.h"
#include "services/payload_cache.h"
#include "services/sensor_manager.h"
#include "spi_nand_storage.h"

#include "board_config.h"
#include "drivers/esp_wifi_hal.h"
#include "drivers/idf_http_server.h"
#include "go_buzzer.h"
#include "go_buzzer_driver.h"
#include "go_display.h"
#include "go_led.h"
#include "go_led_driver.h"
#include "go_power.h"
#include "go_storage.h"
#include "go_ulp.h"
#include "lp_sensors.h"
#include "nimble_ble_server.h"
#include "services/ag_client.h"
#include "services/wifi_manager.h"

static constexpr const char *TAG = "board";

// ---------------------------------------------------------------------------
// Fuel-gauge cell configuration. V1's 2000 mAh profile is hardware-validated;
// V2 uses the 2600 mAh cell specification and preserves its sleep threshold.
// ---------------------------------------------------------------------------

static constexpr uint16_t AGO_V1_DESIGN_CAPACITY_MAH = 2000;
static constexpr uint16_t AGO_V1_DESIGN_ENERGY_MWH = 7400;
static constexpr uint16_t AGO_V1_TERMINATE_VOLTAGE_MV = 3000;
static constexpr uint16_t AGO_V1_SLEEP_CURRENT_MA = 50;

static constexpr uint16_t AGO_V2_DESIGN_CAPACITY_MAH = 2600;
static constexpr uint16_t AGO_V2_DESIGN_ENERGY_MWH = 9620;
static constexpr uint16_t AGO_V2_TERMINATE_VOLTAGE_MV = 3000;
static constexpr BQ27742::VoltageConfig AGO_V2_GAUGE_VOLTAGES = {
    .design_voltage_mv = 3700,
    .charging_voltage_mv = 4200,
};
// The V2 sense taps include copper resistance in addition to the 5 mOhm shunt.
static constexpr float AGO_V2_GAUGE_SENSE_MOHM = 6.40f;
static constexpr float AGO_V2_GAUGE_SENSE_MATCH_MOHM = 0.001f;
// Starting profile for bench validation; FC never controls charger enable.
static constexpr BQ27742::TaperConfig AGO_V2_GAUGE_TAPER = {
    .current_ma = 100,
    .min_capacity_raw = 25,
    .voltage_mv = 100,
    .window_s = 40,
    .fc_set_percent = -1,
};

// FG DM corruption sanity ranges.  A reading outside any of these
// ranges is treated as evidence of a corrupted persistent block
// (most commonly a prior aborted CFGUPDATE).
static constexpr uint16_t FG_DC_SANITY_MIN_MAH = 500;
static constexpr uint16_t FG_DC_SANITY_MAX_MAH = 8000;
static constexpr uint16_t FG_FCC_SANITY_MAX_MAH = 8500;

// ===========================================================================
// Private helper: CO2 sensor detection
// ===========================================================================

// `lp_reads`: the LP core reads the S12 (V3), so readings come from it.
static CO2Sensor *init_co2_sensor(i2c_master_bus_handle_t i2c_bus, bool sensors_warm,
                                  bool lp_reads) {
  // 1. SenseAir S12 (no integrated T/RH)
  auto *s12 = new S12(i2c_bus, I2C_ADDR_S12);
  if (s12->init()) {
    AG_LOGI(TAG, "CO2 sensor: S12 selected");
    if (lp_reads) {
      return new LpCo2Sensor(*s12);
    }
    return s12;
  }
  AG_LOGW(TAG, "CO2 sensor: S12 not detected");
  delete s12;

  // 2. Sensirion SCD4x (with integrated T/RH)
  auto *scd4x = new SCD4x(i2c_bus, I2C_ADDR_SCD4X);
  if (scd4x->init(sensors_warm)) {
    AG_LOGI(TAG, "CO2 sensor: SCD4x selected");
    return scd4x;
  }
  AG_LOGW(TAG, "CO2 sensor: SCD4x not detected");
  delete scd4x;

  // 3. Sensirion STCC4 (with integrated T/RH)
  auto *stcc4 = new STCC4(i2c_bus, I2C_ADDR_STCC4);
  if (stcc4->init()) {
    AG_LOGI(TAG, "CO2 sensor: STCC4 selected");
    return stcc4;
  }
  AG_LOGW(TAG, "CO2 sensor: STCC4 not detected");
  delete stcc4;

  AG_LOGE(TAG, "CO2 sensor init failed (all candidates)");
  return nullptr;
}

static gpio_num_t ext_wdt_pin(BoardVariant variant) {
  return variant == BoardVariant::V3 ? V3_PIN_EXT_WDT : PIN_EXT_WDT;
}

// V3 deep sleep: the LP core monitors these and wakes the HP core for them.
static constexpr uint32_t V3_LP_WAKE_MASK = LP_WAKE_TOUCH | LP_WAKE_MOTION | LP_WAKE_CHARGER;

static UlpMonitorConfig v3_lp_monitor_config() {
  return {
      .wdt_pin = V3_PIN_EXT_WDT,
      .exp_int_pin = V3_PIN_EXP_INT,
      .sda_pin = V3_PIN_I2C_SDA,
      .scl_pin = V3_PIN_I2C_SCL,
      .i2c_scl_hz = V3_I2C_MAX_SCL_HZ,
      .read_period_ms = CONFIG_GO_LP_READ_PERIOD_MS,
      .wake_mask = V3_LP_WAKE_MASK,
  };
}

// Shake-to-wake in deep sleep: the interactive shake-capture settings
// (AccelService::CAPTURE_CONFIG). INT1 reaches the LP core through expander P5.
static constexpr AccelConfig V3_SLEEP_MOTION_CONFIG{
    .sample_rate_hz = 100,
    .range = AccelRange::G4,
    .high_pass = true,
    .interrupt = {.high_axes = AccelAxis::ALL,
                  .threshold_mg = 640,
                  .duration_ms = 20,
                  .latched = true},
};

// PowerService takes a plain function; one board instance exists.
static GoHardwareBoard *s_lp_board = nullptr;

static void lp_deep_sleep_hook() {
  if (s_lp_board != nullptr) {
    s_lp_board->hand_over_to_lp_core();
  }
}

// ===========================================================================
// Init methods (idempotent)
// ===========================================================================

BoardVariant GoHardwareBoard::variant() {
  if (_variant_read)
    return _variant;

#if CONFIG_GO_BOARD_ID_OVERRIDE != 0
  _variant = board_variant_from_efuse(CONFIG_GO_BOARD_ID_OVERRIDE, true);
  _variant_read = true;
  AG_LOGW(TAG, "Board: V%u (build override, eFuse ignored)", static_cast<unsigned int>(_variant));
#else
  uint8_t id = 0;
  const esp_err_t err =
      esp_efuse_read_field_blob(ESP_EFUSE_USER_DATA_GO_BOARD_ID, &id, sizeof(id) * 8);
  _variant = board_variant_from_efuse(id, err == ESP_OK);
  _variant_read = true;

  if (err != ESP_OK) {
    AG_LOGW(TAG, "Board ID read failed (%s); using V1", esp_err_to_name(err));
  } else if (id == 0) {
    AG_LOGI(TAG, "Board: V1 (unprogrammed eFuse)");
  } else if (id == static_cast<uint8_t>(BoardVariant::V1) ||
             id == static_cast<uint8_t>(BoardVariant::V2) ||
             id == static_cast<uint8_t>(BoardVariant::V3)) {
    AG_LOGI(TAG, "Board: V%u (eFuse)", static_cast<unsigned int>(id));
  } else {
    AG_LOGW(TAG, "Unknown board ID 0x%02x; using V1", static_cast<unsigned int>(id));
  }
#endif
  return _variant;
}

void GoHardwareBoard::init_nvs() {
  if (_nvs_ready)
    return;
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);
  _nvs_ready = true;
}

void GoHardwareBoard::init_buses() {
  if (_buses_ready)
    return;

  // The SPS30 stays off the I2C bus until sensors() has initialized the others.
  auto &hal = gpio::native::hal;
  const bool v2_parts = board_has_v2_parts(variant());
  const bool v3 = variant() == BoardVariant::V3;
  if (!v2_parts) {
    hal.configure(PIN_PM_POWER, gpio::Mode::Output, gpio::PullMode::Floating,
                  gpio::InterruptType::Disabled);
    gpio_set_drive_capability(PIN_PM_POWER, GPIO_DRIVE_CAP_3);
    hal.set_level(PIN_PM_POWER, PM_POWER_OFF_LEVEL);
  }

  RTOS::delay_ms(100);

  // V3: after a deep-sleep wake the LP core keeps reading; HP I2C from here on
  // shares the bus with it.
  const bool lp_continuing = v3 && ulp_monitor_resume(v3_lp_monitor_config());

  // I2C bus
  i2c_master_bus_config_t config = {
      .i2c_port = I2C_MASTER_PORT,
      .sda_io_num = v3 ? V3_PIN_I2C_SDA : PIN_I2C_SDA,
      .scl_io_num = v3 ? V3_PIN_I2C_SCL : PIN_I2C_SCL,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .glitch_ignore_cnt = I2C_GLITCH_IGNORE_CNT,
      .intr_priority = 0,
      .trans_queue_depth = 0,
      .flags =
          {
              .enable_internal_pullup = v3 ? V3_I2C_INTERNAL_PULLUPS : I2C_INTERNAL_PULLUPS,
              .allow_pd = false,
          },
  };
  ESP_ERROR_CHECK(i2c_new_master_bus(&config, &_i2c_bus));
  // A device may hold SDA low if the LP core was stopped mid-transfer.
  if (v3 && !lp_continuing && gpio_get_level(V3_PIN_I2C_SDA) == 0) {
    AG_LOGW(TAG, "SDA held low; recovering the I2C bus");
    if (i2c_master_bus_reset(_i2c_bus) != ESP_OK) {
      AG_LOGW(TAG, "I2C bus recovery failed");
    }
  }
  AG_LOGI(TAG, "I2C bus ready");

  RTOS::delay_ms(100);

  if (v2_parts) {
    if (!gpio::tca6408a::init(_expander, _i2c_bus, {.address = I2C_ADDR_V2_EXPANDER})) {
      ESP_ERROR_CHECK(ESP_FAIL);
    }
    if (!_expander_gpio.configure(V2_EXPANDER_PM_POWER, gpio::Mode::Output,
                                  gpio::PullMode::Floating, gpio::InterruptType::Disabled,
                                  PM_POWER_OFF_LEVEL)) {
      ESP_ERROR_CHECK(ESP_FAIL);
    }
    if (v3) {
      // Keep the display out of reset; V3 drives its D/C and the NAND CS natively.
      if (!_expander_gpio.configure(V3_EXPANDER_DISPLAY_RST, gpio::Mode::Output,
                                    gpio::PullMode::Floating, gpio::InterruptType::Disabled, 1)) {
        ESP_ERROR_CHECK(ESP_FAIL);
      }
      if (!_expander_gpio.configure(V3_EXPANDER_CHG_INT, gpio::Mode::Input,
                                    gpio::PullMode::Floating, gpio::InterruptType::Disabled)) {
        ESP_ERROR_CHECK(ESP_FAIL);
      }
      for (const int pin : {V3_EXPANDER_SD_CS, V3_EXPANDER_CO_MENB}) {
        if (!_expander_gpio.configure(pin, gpio::Mode::Output, gpio::PullMode::Floating,
                                      gpio::InterruptType::Disabled, 1)) {
          ESP_ERROR_CHECK(ESP_FAIL);
        }
      }
    } else {
      // Deselect NAND before display SPI traffic.
      if (!_expander_gpio.configure(V2_EXPANDER_NAND_CS, gpio::Mode::Output,
                                    gpio::PullMode::Floating, gpio::InterruptType::Disabled, 1)) {
        ESP_ERROR_CHECK(ESP_FAIL);
      }
      // Start display D/C at its idle level.
      if (!_expander_gpio.configure(V2_EXPANDER_DISPLAY_DC, gpio::Mode::Output,
                                    gpio::PullMode::Floating, gpio::InterruptType::Disabled, 1)) {
        ESP_ERROR_CHECK(ESP_FAIL);
      }
    }
    AG_LOGI(TAG, "V%u GPIO expander ready", static_cast<unsigned int>(variant()));
  }

  if (v3 && !lp_continuing && !ulp_monitor_begin(v3_lp_monitor_config())) {
    AG_LOGE(TAG, "LP sensor reader not started");
  }

  RTOS::delay_ms(100);
  _buses_ready = true;
}

void GoHardwareBoard::init_spi() {
  if (_spi_ready)
    return;

  spi_bus_config_t bus = {};
  bus.mosi_io_num = PIN_SPI_MOSI;
  bus.miso_io_num = PIN_SPI_MISO;
  bus.sclk_io_num = PIN_SPI_SCLK;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 4096;
  ESP_ERROR_CHECK(spi_bus_initialize(SPI_HOST, &bus, SPI_DMA_CH_AUTO));

  AG_LOGI(TAG, "SPI bus ready");
  _spi_ready = true;
}

bool GoHardwareBoard::init_bms() {
  if (_bms_driver != nullptr) {
    return true;
  }
  _bms_init_attempted = true;

  drivers::BQ25629_Config config{};
  config.input_current_limit_ma = 1500;
  config.input_voltage_limit_mv = 4600;
  config.min_system_voltage_mv = 3520;
  config.precharge_current_ma = 30;
  config.enable_charging = true;
#if CONFIG_GO_TEST_CHARGER_ADC_OFF
  config.enable_adc = false;
#else
  config.enable_adc = true;
#endif
  if (board_has_v2_parts(variant())) {
    config.charge_voltage_mv = 4200;
    config.charge_current_ma = 520;
    // 2600 mAh cell: 0.02C termination (52 mA), rounded to a 5 mA step.
    config.term_current_ma = 50;
    // NCP15XH103F03RC: 10kΩ at 25°C, B25/50 = 3380K.
    config.ntc = {
        .pullup_ohm = 5230.0f,
        .pulldown_ohm = 30100.0f,
        .r25_ohm = 10000.0f,
        .beta_k = 3380.0f,
    };
  } else if (variant() == BoardVariant::V1) {
    config.charge_voltage_mv = 4200;
    config.charge_current_ma = 500;
    // Preserve the threshold programmed by the previous termination encoding.
    config.term_current_ma = 15;
    config.ntc = {
        .pullup_ohm = 4120.0f,
        .pulldown_ohm = 17330.0f,
        .r25_ohm = 10000.0f,
        .beta_k = 3950.0f,
    };
  }
  _bms_driver = new BQ25629Bms(_i2c_bus, config, I2C_ADDR_BMS);
  if (!_bms_driver->init()) {
    AG_LOGE(TAG, "BMS init failed");
    delete _bms_driver;
    _bms_driver = nullptr;
    return false;
  }

  if (_power != nullptr) {
    _power->set_bms(_bms_driver);
  }
  return true;
}

void GoHardwareBoard::init_fuel_gauge() {
  if (_fuel_gauge_init_attempted) {
    return;
  }
  _fuel_gauge_init_attempted = true;

  if (board_has_v2_parts(variant())) {
    auto *gauge = new BQ27742(_i2c_bus);
    if (!gauge->init()) {
      AG_LOGE(TAG, "BQ27742 init failed — using charger battery estimate");
      delete gauge;
      return;
    }

    bool config_ok = gauge->unseal();
    FgCellConfig current{};
    if (config_ok) {
      config_ok = gauge->read_cell_config(current);
    }
    if (config_ok) {
      const FgCellConfig expected = {
          .design_capacity_mah = AGO_V2_DESIGN_CAPACITY_MAH,
          .design_energy_mwh = AGO_V2_DESIGN_ENERGY_MWH,
          .terminate_voltage_mv = AGO_V2_TERMINATE_VOLTAGE_MV,
          .sleep_current_ma = current.sleep_current_ma,
      };
      if (current != expected) {
        AG_LOGI(TAG, "BQ27742 applying cell config");
        config_ok = gauge->write_cell_config(expected);
      }
    }

    if (config_ok) {
      config_ok = gauge->write_voltage_config(AGO_V2_GAUGE_VOLTAGES);
    }
    if (config_ok) {
      config_ok = gauge->disable_full_charge_cutoff();
    }
    if (config_ok) {
      float gain_mohm = 0.0f;
      float delta_mohm = 0.0f;
      if (!gauge->read_cc_sense_mohm(gain_mohm, delta_mohm)) {
        AG_LOGW(TAG, "BQ27742 CC Gain/Delta unreadable — left as-is");
      } else if (std::fabs(gain_mohm - AGO_V2_GAUGE_SENSE_MOHM) > AGO_V2_GAUGE_SENSE_MATCH_MOHM ||
                 std::fabs(delta_mohm - AGO_V2_GAUGE_SENSE_MOHM) > AGO_V2_GAUGE_SENSE_MATCH_MOHM) {
        AG_LOGI(TAG, "BQ27742 applying sense calibration: gain %.3f / delta %.3f -> %.3f mOhm",
                gain_mohm, delta_mohm, AGO_V2_GAUGE_SENSE_MOHM);
        config_ok = gauge->write_cc_sense_mohm(AGO_V2_GAUGE_SENSE_MOHM);
      } else {
        AG_LOGI(TAG, "BQ27742 sense calibration already %.3f mOhm — preserved", gain_mohm);
      }
    }

    if (config_ok) {
      config_ok = gauge->write_taper_config(AGO_V2_GAUGE_TAPER);
    }

    // Always attempt to reseal after configuration access, including on failure.
    const bool seal_ok = gauge->seal();
    if (!config_ok || !seal_ok) {
      AG_LOGE(TAG,
              "BQ27742 configuration failed (config_ok=%d seal_ok=%d) — "
              "using charger battery estimate",
              config_ok, seal_ok);
      delete gauge;
      return;
    }

    AG_LOGI(TAG, "BQ27742 cell config ready; gauge sealed");
    _fuel_gauge = gauge;
    return;
  }

  auto *gauge = new BQ27427(_i2c_bus);
  _fuel_gauge = gauge;
  if (!gauge->init()) {
    AG_LOGE(TAG, "BQ27427 init failed — FG offline");
    // Continue: _fuel_gauge stays non-null but ready() == false.
  } else {
    const FgCellConfig expected = {
        .design_capacity_mah = AGO_V1_DESIGN_CAPACITY_MAH,
        .design_energy_mwh = AGO_V1_DESIGN_ENERGY_MWH,
        .terminate_voltage_mv = AGO_V1_TERMINATE_VOLTAGE_MV,
        .sleep_current_ma = AGO_V1_SLEEP_CURRENT_MA,
    };
    // Pass 1: read state with validity flags.
    uint16_t dc = 0;
    uint16_t fcc = 0;
    FgCellConfig current{};
    const bool dc_ok = gauge->read_design_capacity_mah(dc);
    const bool fcc_ok = gauge->read_full_charge_capacity_mah(fcc);
    const bool cfg_ok = gauge->read_cell_config(current);

    FgRecoveryDecision decision =
        evaluate_fg_state(dc, dc_ok, fcc, fcc_ok, current, cfg_ok, expected, FG_DC_SANITY_MIN_MAH,
                          FG_DC_SANITY_MAX_MAH, FG_FCC_SANITY_MAX_MAH);

    // Tracks whether `current` reflects a successful CellConfig read.
    bool cfg_current_ok = cfg_ok;

    if (decision.needs_factory_reset) {
      AG_LOGW(TAG, "BQ27427 corrupted state (dc=%u fcc=%u dc_ok=%d fcc_ok=%d) — resetting", dc, fcc,
              dc_ok, fcc_ok);
      if (!gauge->reset_to_factory_defaults()) {
        AG_LOGE(TAG, "BQ27427 reset_to_factory_defaults() failed — "
                     "FG may be in inconsistent state; skipping config write");
        decision = {false, false};
      } else {
        // Pass 2: post-reset, re-read to drive needs_config_write.
        const bool dc2_ok = gauge->read_design_capacity_mah(dc);
        const bool fcc2_ok = gauge->read_full_charge_capacity_mah(fcc);
        const bool cfg2_ok = gauge->read_cell_config(current);
        cfg_current_ok = cfg2_ok;
        decision =
            evaluate_fg_state(dc, dc2_ok, fcc, fcc2_ok, current, cfg2_ok, expected,
                              FG_DC_SANITY_MIN_MAH, FG_DC_SANITY_MAX_MAH, FG_FCC_SANITY_MAX_MAH);
      }
    }

    if (decision.needs_config_write) {
      AG_LOGI(TAG, "BQ27427 applying cell config");
      if (!gauge->write_cell_config(expected)) {
        AG_LOGW(TAG, "BQ27427 write_cell_config() failed — cell parameters "
                     "not updated; runtime polling continues with whatever "
                     "the chip currently has");
      }
    } else if (cfg_current_ok) {
      AG_LOGI(TAG, "BQ27427 cell config already correct — preserved");
    } else {
      AG_LOGW(TAG, "BQ27427 cell config unreadable — left as-is");
    }

    // One-shot diagnostic snapshot.
    uint8_t soc = 0;
    uint16_t mv = 0;
    int16_t ma = 0;
    float tc = 0.0f;
    gauge->read_soc_percent(soc);
    gauge->read_voltage_mv(mv);
    gauge->read_average_current_ma(ma);
    gauge->read_internal_temperature_c(tc);
    AG_LOGI(TAG, "BQ27427 boot: soc=%u%% v=%umV i=%dmA t=%.1fC", soc, mv, ma, tc);
  }
}

void GoHardwareBoard::init_wifi_subsystem() {
  if (_wifi_inited)
    return;

  // Construct the HAL on demand if no accessor call beat us to it.
  // EspWifiHal::init() drives nvs_flash_init, esp_netif_init, the system
  // event loop, esp_wifi_init, default storage mode, event handlers, and
  // the single-shot timers used by Wi-Fi.  Idempotent inside the HAL as
  // well; the board-layer flag avoids re-entering the HAL call entirely
  // after the first success.
  WifiHal &hal = wifi_hal();
  const WifiStatus status = hal.init();
  if (status != WifiStatus::Ok) {
    AG_LOGE(TAG, "wifi subsystem init failed (status=%d)", static_cast<int>(status));
    return;
  }
  _wifi_inited = true;
}

void GoHardwareBoard::init_core() {
  init_nvs();
  init_buses();
  init_spi();
}

// ===========================================================================
// Lazy service accessors
// ===========================================================================

ConfigStore &GoHardwareBoard::config_store() {
  assert(_nvs_ready && "config_store() requires init_nvs()");
  if (!_config_store) {
    _config_store = new NvsConfigStore("go");
  }
  return *_config_store;
}

GoSettings GoHardwareBoard::load_settings() {
  if (!_settings_loaded) {
    _settings = load_go_settings(config_store());
    print_settings(_settings);
    _settings_loaded = true;
  }
  return _settings;
}

BmsDevice *GoHardwareBoard::bms() { return _bms_driver; }

// ---------------------------------------------------------------------------
// Cold-boot PMID gate
// ---------------------------------------------------------------------------

/// Max time (ms) to wait for PMID to reach PMID_HEALTHY_MIN_MV at boot.
static constexpr uint32_t PMID_WAIT_TIMEOUT_MS = 500;

/// Poll interval (ms) while waiting for PMID at boot.
static constexpr uint32_t PMID_WAIT_POLL_MS = 50;
/// Settle time (ms) after EN_PM connects the SPS30 bus segment.
static constexpr uint32_t SPS30_BUS_SETTLE_MS = 10;

void GoHardwareBoard::_ensure_pmid_ready() {
  if (_bms_driver == nullptr) {
    AG_LOGW(TAG, "PMID readiness check skipped: BMS unavailable");
    return;
  }
#if CONFIG_GO_TEST_CHARGER_ADC_OFF
  // No VPMID reading without the ADC; a failed read would re-kick the boost.
  AG_LOGW(TAG, "PMID readiness check skipped: charger ADC off (test build)");
  return;
#endif

  bool rekicked = false;
  uint32_t elapsed_ms = 0;
  while (elapsed_ms < PMID_WAIT_TIMEOUT_MS) {
    BmsTelemetry t{};
    if (_bms_driver->read_telemetry(t) && t.pmid_voltage_mv != BmsInvalid::VOLTAGE_MV &&
        t.pmid_voltage_mv >= PowerService::PMID_HEALTHY_MIN_MV) {
      AG_LOGI(TAG, "PMID ready: vpmid=%u mV (waited %lu ms)", t.pmid_voltage_mv,
              static_cast<unsigned long>(elapsed_ms));
      return;
    }

    // One re-kick attempt after the first poll sees a low rail.
    if (!rekicked) {
      AG_LOGW(TAG, "PMID low at boot (vpmid=%u mV) -> re-kick boost", t.pmid_voltage_mv);
      _bms_driver->set_pmid_enabled(false);
      RTOS::delay_ms(PowerService::PMID_REKICK_OFF_MS);
      _bms_driver->set_pmid_enabled(true);
      rekicked = true;
    }

    RTOS::delay_ms(PMID_WAIT_POLL_MS);
    elapsed_ms += PMID_WAIT_POLL_MS;
  }

  AG_LOGW(TAG, "PMID wait timed out after %lu ms — proceeding to SPS30 init",
          static_cast<unsigned long>(elapsed_ms));
}

// ---------------------------------------------------------------------------
// Sensors
// ---------------------------------------------------------------------------

SensorManager &GoHardwareBoard::sensors(bool warm) {
  assert(_buses_ready && "sensors() requires init_buses()");
  assert(_bms_init_attempted && "sensors() requires init_bms()");
  assert(_power_ready && "sensors() requires power()");
  if (!_sensor_manager) {
    auto *sgp41 = new SGP41(_i2c_bus, I2C_ADDR_SGP41);
    auto *sps30 = new SPS30(_i2c_bus);
    // V3: the LP core reads the SPL07-003, SHT4x and S12 every second.
    const bool lp_reads = variant() == BoardVariant::V3;
    PressureSensor *pressure = nullptr;
    if (lp_reads) {
      pressure = new LpPressureSensor(*new SPL07_003(_i2c_bus, I2C_ADDR_SPL07_003));
    } else if (board_has_v2_parts(variant())) {
      pressure = new SPL07_003(_i2c_bus, I2C_ADDR_SPL07_003);
    } else {
      pressure = new DPS368(_i2c_bus, I2C_ADDR_DPS368);
    }

    auto *s = new Sensors{};

    // Start continuous pressure measurements before initializing the remaining sensors.
    if (pressure->init()) {
      s->pressure = pressure;
    } else {
      AG_LOGE(TAG, "Pressure sensor init failed");
      delete pressure;
    }

    s->co2 = init_co2_sensor(_i2c_bus, warm, lp_reads);

    auto *sht40 = new SHT40(_i2c_bus, I2C_ADDR_SHT40);
    if (sht40->init()) {
      s->temp_hum = lp_reads ? static_cast<TempHumSensor *>(new LpTempHumSensor(*sht40)) : sht40;
    } else {
      AG_LOGE(TAG, "SHT40 init failed");
    }

    if (sgp41->init()) {
      s->tvoc_nox = sgp41;
    } else {
      AG_LOGE(TAG, "SGP41 init failed");
    }

    // The SPS30 joins the bus last, once PMID is healthy.
    _ensure_pmid_ready();
    _power->set_pm_power(true);
    // The isolated PM_SDA/PM_SCL segment has no pull-up; let it charge before traffic.
    RTOS::delay_ms(SPS30_BUS_SETTLE_MS);
    if (sps30->init(warm)) {
      s->pms_a = sps30;
    } else {
      AG_LOGE(TAG, "SPS30 init failed");
    }

    s->temp_hum_a_fallback.priority[0] = TempHumSource::DEDICATED;
    s->temp_hum_a_fallback.priority[1] = TempHumSource::CO2;
    s->temp_hum_a_fallback.priority[2] = TempHumSource::PRESSURE;
    s->temp_hum_a_fallback.count = 3;

    _sensor_manager = new SensorManager(*s);
  }
  return *_sensor_manager;
}

StorageService &GoHardwareBoard::storage() {
  assert(_spi_ready && "storage() requires init_spi()");
  const bool v2 = variant() == BoardVariant::V2;
  assert((!v2 || _buses_ready) && "V2 storage() requires init_buses()");
  if (!_storage) {
    auto *rtc_storage = new RtcPayloadCacheStorage();
    auto *cache = new PayloadCache(*rtc_storage, PAYLOAD_CACHE_MAX_SIZE);

    SpiNandStorage::Config nand_config{};
    nand_config.spi_host = SPI_HOST;
    if (v2) {
      nand_config.cs_pin = V2_EXPANDER_NAND_CS;
      nand_config.cs_gpio = &_expander_gpio;
    } else if (variant() == BoardVariant::V3) {
      nand_config.cs_pin = V3_PIN_NAND_CS;
    } else {
      nand_config.cs_pin = PIN_NAND_CS;
    }
    auto *nand = new SpiNandStorage(nand_config);

    _storage = new StorageService(*cache, *nand);
    _storage->restore_cache();
    if (!_storage->init()) {
      AG_LOGE(TAG, "NAND storage init failed");
    }
  }
  return *_storage;
}

DisplayService &GoHardwareBoard::display() {
  assert(_spi_ready && "display() requires init_spi()");
  const bool v2 = variant() == BoardVariant::V2;
  assert((!board_has_v2_parts(variant()) || _buses_ready) &&
         "V2/V3 display() requires init_buses()");
  if (!_display) {
    DisplayService::Config cfg = {
        .spi_host = SPI_HOST,
        .pin_cs = PIN_DISPLAY_CS,
        .pin_dc = v2 ? V2_EXPANDER_DISPLAY_DC : PIN_DISPLAY_DC,
        .pin_rst = PIN_DISPLAY_RST,
        .pin_busy = PIN_DISPLAY_BUSY,
        .dc_gpio = v2 ? &_expander_gpio : nullptr,
    };
    if (variant() == BoardVariant::V3) {
      cfg.pin_cs = V3_PIN_DISPLAY_CS;
      cfg.pin_dc = V3_PIN_DISPLAY_DC;
      cfg.pin_rst = V3_EXPANDER_DISPLAY_RST;
      cfg.rst_gpio = &_expander_gpio;
    }
    _display = new DisplayService(cfg);
  }
  return *_display;
}

LedService &GoHardwareBoard::led_service() {
  assert(_buses_ready && "led_service() requires init_buses()");
  if (!_led_service) {
    LedService::Config cfg{};
    LP5036::Config lp5036_cfg{};
    if (variant() == BoardVariant::V3) {
      lp5036_cfg.scl_speed_hz = V3_I2C_MAX_SCL_HZ;
    }
    _lp5036 = new LP5036(_i2c_bus, lp5036_cfg);
    cfg.driver = _lp5036;
    if (board_has_v2_parts(variant())) {
      cfg.back_channels = {0, 3, 6, 9};
      cfg.back_channel_count = 4;
      cfg.touch_channel_count = 0;
    } else if (variant() == BoardVariant::V1) {
      cfg.back_channels = {6, 12, 15, 18, 24};
      cfg.back_channel_count = 5;
      cfg.touch_channels = {27, 3, 0};
      cfg.touch_channel_count = 3;
    }
    _led_service = new LedService(cfg);
  }
  return *_led_service;
}

BuzzerService &GoHardwareBoard::buzzer_service() {
  assert(_buses_ready && "buzzer_service() requires init_buses()");
  if (!_buzzer_service) {
    BuzzerService::Config cfg{};
    _ledc_buzzer = new LedcBuzzer({
        .pin = static_cast<int>(PIN_BUZZER),
        .default_freq_hz = BUZZER_FREQ_HZ,
    });
    cfg.driver = _ledc_buzzer;
    _buzzer_service = new BuzzerService(cfg);
  }
  return *_buzzer_service;
}

// ===========================================================================
// Lazy radio accessors
//
// Construction is side-effect-free:
//   * EspWifiHal()        — pure C++ init; no driver calls until init().
//   * WifiManager(hal)    — only registers std::function callbacks on the HAL
//                           (esp_wifi_hal.cpp:425-442); never touches the
//                           driver.  Safe against an uninitialised HAL.
//   * IdfHttpServer()     — stores nothing until start().
//   * NimbleBleServer()   — defaulted; NimBLEDevice singleton untouched until
//                           init(name).
// ===========================================================================

WifiHal &GoHardwareBoard::wifi_hal() {
  if (!_wifi_hal) {
    _wifi_hal = new EspWifiHal();
  }
  return *_wifi_hal;
}

WifiManager &GoHardwareBoard::wifi_manager() {
  if (!_wifi_manager) {
    // Saved networks need NVS; reached only after init_nvs() on Stationary.
    assert(_nvs_ready && "wifi_manager() requires init_nvs()");
    if (!_wifi_creds_store) {
      _wifi_creds_store = new NvsConfigStore(WIFI_CREDS_NVS_NAMESPACE);
    }
    _wifi_manager = new WifiManager(wifi_hal(), *_wifi_creds_store);
  }
  return *_wifi_manager;
}

HttpServer &GoHardwareBoard::http_server() {
  if (!_http_server) {
    _http_server = new IdfHttpServer();
  }
  return *_http_server;
}

AgBleServer &GoHardwareBoard::ble_server() {
  if (!_ble_server) {
    _ble_server = new NimbleBleServer();
  }
  return *_ble_server;
}

AgClient &GoHardwareBoard::ag_client() {
  if (!_ag_client) {
    _ag_client = new AgClient();
    const std::string serial = build_serial_number();
    if (!_ag_client->begin(serial.c_str(), NetworkType::Wifi)) {
      AG_LOGE(TAG, "ag_client: begin() failed (serial=%s)", serial.c_str());
    }
  }
  return *_ag_client;
}

PowerService &GoHardwareBoard::power() {
  assert(_fuel_gauge_init_attempted && "power() requires init_fuel_gauge()");
  assert(_bms_init_attempted && "power() requires init_bms()");
  if (!_power) {
    PowerService::Config config = {
        .pin_wake_button_power = PIN_BUTTON_POWER,
        .pin_wake_button_boot = -1,
        .pin_ext_wdt = ext_wdt_pin(variant()),
        .deep_sleep_threshold_ms = 5000,
        .sensor_hold_max_sleep_ms = 20000,
    };
    // The orchestrator starts the LP-core feed directly, not through ulp_start().
    ulp_wdt_set_pin(config.pin_ext_wdt);
    if (variant() == BoardVariant::V3) {
      s_lp_board = this;
      config.deep_sleep_hook = lp_deep_sleep_hook;
      config.shutdown_hook = ulp_monitor_stop;
    }
    if (board_has_v2_parts(variant())) {
      config.pin_pm_power = V2_EXPANDER_PM_POWER;
      config.pm_gpio = &_expander_gpio;
    } else if (variant() == BoardVariant::V1) {
      config.pin_pm_power = PIN_PM_POWER;
    }
#if CONFIG_GO_TEST_PMID_OFF_IN_SLEEP
    config.pmid_off_in_deep_sleep = true;
#endif
    _power = new PowerService(_bms_driver, gpio::native::hal, config);
    _power->init_ext_watchdog();
    _power->reset_ext_watchdog();
    if (_fuel_gauge != nullptr && _fuel_gauge->ready()) {
      _power->set_fuel_gauge(_fuel_gauge);
    }
    _power_ready = true;
  }
  return *_power;
}

// ===========================================================================
// Per-call factories
// ===========================================================================

GpsDriver *GoHardwareBoard::new_gps_driver() {
  auto *serial = new AirgradientUART(UART_PORT_GPS, PIN_GPS_RX, PIN_GPS_TX);
  return new GpsDriver(*serial);
}

CapTouchSensor *GoHardwareBoard::new_touch_sensor() {
  assert(_buses_ready && "new_touch_sensor() requires init_buses()");
  CAP1203::Config cfg;
  cfg.delta_sense = TOUCH_DELTA_SENSE;
  const auto input = input_config();
  cfg.repeat_rate_channels = input.touch_up_channel | input.touch_down_channel;
  auto *touch = new CAP1203(_i2c_bus, I2C_ADDR_CAP1203, cfg);
  if (!touch->init()) {
    AG_LOGE(TAG, "CAP1203 touch init failed");
  }
  return touch;
}

GoInputConfig GoHardwareBoard::input_config() {
  assert(_buses_ready && "input_config() requires init_buses()");
  InputService::Config config{};
  config.pin_button_power = PIN_BUTTON_POWER;
  config.pin_button_boot = PIN_BUTTON_BOOT;
  if (board_has_v2_parts(variant())) {
    config.pin_cap_int = V2_EXPANDER_CAP_INT;
    config.touch_gpio = &_expander_gpio;
    config.touch_poll_ms = V2_TOUCH_POLL_MS;
    config.touch_enter_channel = TouchChannel::CH3;
    config.touch_up_channel = TouchChannel::CH1;
    config.touch_down_channel = TouchChannel::CH2;
  } else if (variant() == BoardVariant::V1) {
    config.pin_cap_int = PIN_CAP_INT;
    config.touch_enter_channel = TouchChannel::CH1;
    config.touch_up_channel = TouchChannel::CH2;
    config.touch_down_channel = TouchChannel::CH3;
  }
  return config;
}

int GoHardwareBoard::accel_interrupt_pin() {
  if (variant() == BoardVariant::V1) {
    return PIN_ACCEL_INT;
  }
  return gpio::INVALID_PIN;
}

AccelSensor *GoHardwareBoard::new_accel_sensor() {
  assert(_buses_ready && "new_accel_sensor() requires init_buses()");
  LIS2DH12::Config cfg;
  cfg.address = I2C_ADDR_LIS2DH12;
  if (variant() == BoardVariant::V3) {
    cfg.scl_speed_hz = V3_I2C_MAX_SCL_HZ;
  }
  auto *accel = new LIS2DH12(_i2c_bus, cfg);
  // Absent / wrong device / bus error: destroy and report nullptr so callers
  // treat it as "no accelerometer" (matches the GoBoard contract).
  if (!accel->init()) {
    AG_LOGE(TAG, "LIS2DH12 accel init failed / absent");
    delete accel;
    return nullptr;
  }
  return accel;
}

// ===========================================================================
// Platform info
// ===========================================================================

std::string GoHardwareBoard::serial_number() { return build_serial_number(); }

const char *GoHardwareBoard::firmware_version() { return esp_app_get_description()->version; }

const gpio::Hal &GoHardwareBoard::gpio_hal() { return gpio::native::hal; }

// ===========================================================================
// Hardware operations
// ===========================================================================

void GoHardwareBoard::release_gpio_holds() {
  if (variant() == BoardVariant::V1) {
    PowerService::release_sleep_gpio_holds(PIN_PM_POWER);
  }
}

void GoHardwareBoard::ulp_stop() {
  if (variant() == BoardVariant::V3) {
    return; // the LP core keeps reading; init_buses() takes the bus back
  }
  ulp_wdt_stop();
}

void GoHardwareBoard::ulp_start() {
  ulp_wdt_set_pin(ext_wdt_pin(variant()));
  ulp_wdt_start();
}

uint32_t GoHardwareBoard::plan_lp_sleep(uint32_t sleep_ms, uint32_t interval_ms) {
  if (variant() != BoardVariant::V3) {
    return sleep_ms;
  }
  const LpSamplingPlan plan = plan_lp_sampling(sleep_ms, interval_ms, CONFIG_GO_LP_ROUNDS_PER_WAKE);
  ulp_monitor_set_plan(plan);
  return plan.hp_sleep_ms;
}

bool GoHardwareBoard::take_lp_measurement(MeasuresAGo &out) {
  if (variant() != BoardVariant::V3) {
    return false;
  }
  assert(_buses_ready && "take_lp_measurement() requires init_buses()"); // LP core stopped
  const lp_shared_t *results = ulp_monitor_results();
  if (results == nullptr) {
    if (!_lp_summary_logged) {
      ulp_monitor_log_unavailable();
      _lp_summary_logged = true;
    }
    return false;
  }
  const uint32_t count =
      results->record_count < LP_RECORD_CAPACITY ? results->record_count : LP_RECORD_CAPACITY;
  if (!_lp_summary_logged) {
    // Evidence that the LP core ran and used LP I2C during the sleep.
    AG_LOGI(TAG,
            "LP monitor: runs=%lu reads=%lu busy=%lu io_wakes=%lu feeds=%lu records=%lu/%lu "
            "i2c_errors=%lu spl07_coef=%d wake=0x%lx",
            static_cast<unsigned long>(results->runs), static_cast<unsigned long>(results->reads),
            static_cast<unsigned long>(results->bus_busy),
            static_cast<unsigned long>(results->io_wakes),
            static_cast<unsigned long>(results->feeds), static_cast<unsigned long>(count),
            static_cast<unsigned long>(results->samples_wanted),
            static_cast<unsigned long>(results->i2c_errors), results->spl07_coef_valid != 0,
            static_cast<unsigned long>(results->wake_reasons));
    _lp_summary_logged = true;
  }
  if (_lp_taken >= count) {
    if (count > 0) {
      ulp_monitor_clear_records();
    }
    _lp_taken = 0;
    return false;
  }
  const lp_record_t &record = results->records[_lp_taken];
  out = lp_record_to_ago(record, results->spl07_coef_valid != 0 ? results->spl07_coef : nullptr);
  ++_lp_taken;
  AG_LOGI(TAG,
          "LP record %lu/%lu: reads=%u valid=0x%x T=%.2f RH=%.1f P=%.2f CO2=%d batt=%.3fV %.0f%%",
          static_cast<unsigned long>(_lp_taken), static_cast<unsigned long>(count),
          static_cast<unsigned int>(record.reads), static_cast<unsigned int>(record.valid),
          static_cast<double>(out.temp_hum_a.temperature),
          static_cast<double>(out.temp_hum_a.humidity), static_cast<double>(out.pressure.pressure),
          out.co2.co2, static_cast<double>(out.power.battery_voltage),
          static_cast<double>(out.power.battery_percentage));
  return true;
}

void GoHardwareBoard::hand_over_to_lp_core() {
  // Last HP-core I2C access: arm the shake interrupt the LP core watches.
  // The driver is not deleted, because its destructor powers the part down.
  AccelSensor *accel = new_accel_sensor();
  bool active = false;
  if (accel == nullptr || !accel->configure(V3_SLEEP_MOTION_CONFIG) ||
      !accel->read_interrupt(active)) {
    AG_LOGW(TAG, "deep-sleep motion wake not armed");
  }
  ulp_monitor_enter_sleep();
}

void GoHardwareBoard::restart() { esp_restart(); }

void GoHardwareBoard::install_button_isr(int pin, volatile bool *flag) {
  gpio_install_isr_service(0); // idempotent
  gpio_set_intr_type(static_cast<gpio_num_t>(pin), GPIO_INTR_NEGEDGE);
  gpio_isr_handler_add(
      static_cast<gpio_num_t>(pin), [](void *arg) { *static_cast<volatile bool *>(arg) = true; },
      const_cast<bool *>(flag));
}

void GoHardwareBoard::remove_button_isr(int pin) {
  gpio_isr_handler_remove(static_cast<gpio_num_t>(pin));
  gpio_set_intr_type(static_cast<gpio_num_t>(pin), GPIO_INTR_DISABLE);
}

// Returns true only once a valid measurement is read back — proof the fan is
// actually running (data-ready requires the sensor to be measuring). The caller
// retries until then. init() is idempotent here via _pm_fan_inited.
bool GoHardwareBoard::start_pm_fan() {
  if (_pm_fan == nullptr) {
    _pm_fan = new SPS30(_i2c_bus);
  }
  if (!_pm_fan_inited) {
    if (!_pm_fan->init(/*skip_reset=*/false)) {
      AG_LOGW(TAG, "start_pm_fan: SPS30 init failed (will retry)");
      return false;
    }
    _pm_fan_inited = true;
  }
  PMData pm{};
  if (_pm_fan->read(pm)) {
    AG_LOGI(TAG, "start_pm_fan: fan confirmed (PM2.5=%.1f)", static_cast<double>(pm.pm_25));
    return true;
  }
  AG_LOGW(TAG, "start_pm_fan: no valid PM read yet (will retry)");
  return false;
}

// Fan stops when EN_PM is cut (PowerService::set_pm_power(false)); losing power
// means the next start must re-init.
void GoHardwareBoard::stop_pm_fan() { _pm_fan_inited = false; }

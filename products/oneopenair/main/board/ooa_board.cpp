/**
 * AirGradient OneOpenAir — Board bring-up
 *
 * Reads the eFuse identity and initializes the peripherals fitted to the detected board.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_board.h"

#include "ag_log.h"
#include "airgradient_watchdog.h"
#include "board/ooa_board_identity.h"
#include "cap1133.h"
#include "common.h"
#include "drivers/pms5003/pms5003.h"
#include "drivers/s8/s8.h"
#include "drivers/sgp41/sgp41.h"
#include "drivers/sht40/sht40.h"
#include "drivers/spl07_003/spl07_003.h"
#include "drivers/sps30/sps30.h"
#include "esp_efuse.h"
#include "esp_system.h"
#include "led/ooa_rmt_led_bar.h"
#include "native_gpio.h"
#include "nvs_flash.h"
#include "rtos.h"
#include "ssd1680.h"

#include <cstdio>
#include <new>
#include <string>
#include <utility>

namespace {

namespace one_gen10 {
// ONE Gen 10, MCU-side signal names. UART1 is on the cellular header.
constexpr gpio_num_t I2C_SDA = GPIO_NUM_7;
constexpr gpio_num_t I2C_SCL = GPIO_NUM_6;
constexpr gpio_num_t CO2_RX = GPIO_NUM_4;
constexpr gpio_num_t CO2_TX = GPIO_NUM_5;
constexpr gpio_num_t CO2_BUSY = GPIO_NUM_26;
constexpr gpio_num_t PM_RX = GPIO_NUM_12;
constexpr gpio_num_t PM_TX = GPIO_NUM_11;
constexpr spi_host_device_t SPI_HOST = SPI2_HOST;
constexpr gpio_num_t SPI_CLK = GPIO_NUM_0;
constexpr gpio_num_t SPI_MOSI = GPIO_NUM_1;
constexpr gpio_num_t DISPLAY_CS = GPIO_NUM_2;
constexpr gpio_num_t DISPLAY_DC = GPIO_NUM_8;
constexpr gpio_num_t DISPLAY_BUSY = GPIO_NUM_9;
constexpr gpio_num_t DISPLAY_RESET = GPIO_NUM_10;
constexpr gpio_num_t TOUCH_INT = GPIO_NUM_25;
constexpr gpio_num_t DISPLAY_FRONTLIGHT_PWM = GPIO_NUM_3;
constexpr TouchService::PadMap TOUCH_PADS{TouchPad::Left, TouchPad::Select, TouchPad::Right};
constexpr gpio_num_t LED_DATA = GPIO_NUM_27;
constexpr unsigned LED_PIXEL_COUNT = 11;
constexpr gpio_num_t WATCHDOG_DONE = GPIO_NUM_15;
constexpr const char MODEL[] = "I-10PSL-DE";
} // namespace one_gen10

constexpr char TAG[] = "OneOpenAirBoard";

const char *reset_reason_name(esp_reset_reason_t reason) {
  switch (reason) {
  case ESP_RST_POWERON:
    return "Power on";
  case ESP_RST_EXT:
    return "Reset pin";
  case ESP_RST_SW:
    return "Restart";
  case ESP_RST_PANIC:
    return "Crash";
  case ESP_RST_INT_WDT:
  case ESP_RST_TASK_WDT:
  case ESP_RST_WDT:
    return "Watchdog";
  case ESP_RST_BROWNOUT:
    return "Brownout";
  case ESP_RST_DEEPSLEEP:
    return "Deep sleep";
  case ESP_RST_USB:
    return "USB";
  default:
    break;
  }
  return "Other";
}

void copy_text(char *out, size_t size, const std::string &text) {
  std::snprintf(out, size, "%s", text.c_str());
}
constexpr unsigned IDENTITY_OFFSET_BITS = 0;
constexpr unsigned IDENTITY_SIZE_BITS = 8;
constexpr uint32_t WATCHDOG_FEED_INTERVAL_MS = 60000;
constexpr int S8_S88_BAUD = 9600;
constexpr int PMS5003_BAUD = 9600;
constexpr unsigned I2C_GLITCH_FILTER_CYCLES = 7;

template <typename Driver, typename... Args> Driver *init_sensor(Args &&...args) {
  auto *sensor = new (std::nothrow) Driver(std::forward<Args>(args)...);
  if (!sensor) {
    AG_LOGE(TAG, "Cannot allocate sensor driver");
    return nullptr;
  }
  if (!sensor->init()) {
    delete sensor;
    return nullptr;
  }
  return sensor;
}

esp_err_t init_nvs() {
  const esp_err_t result = nvs_flash_init();
  if (result != ESP_ERR_NVS_NO_FREE_PAGES && result != ESP_ERR_NVS_NEW_VERSION_FOUND) {
    return result;
  }

  AG_LOGW(TAG, "NVS initialization failed (%s), erasing default NVS partition",
          esp_err_to_name(result));
  const esp_err_t erase_result = nvs_flash_erase();
  if (erase_result != ESP_OK) {
    return erase_result;
  }
  return nvs_flash_init();
}

BoardStartup detect_board() {
  uint8_t id = 0;
  const esp_err_t err =
      esp_efuse_read_block(EFUSE_BLK_USER_DATA, &id, IDENTITY_OFFSET_BITS, IDENTITY_SIZE_BITS);
  const BoardStartup startup = select_board(err == ESP_OK, id);
  switch (startup) {
  case BoardStartup::Gen10:
    AG_LOGI(TAG, "eFuse 0x%02X: ONE Generation 10", id);
    break;
  case BoardStartup::Unprovisioned:
    AG_LOGE(TAG, "eFuse 0x00: unsupported, unprovisioned board");
    break;
  case BoardStartup::Unsupported:
    AG_LOGE(TAG, "eFuse 0x%02X: unsupported board", id);
    break;
  case BoardStartup::ReadError:
    AG_LOGE(TAG, "Cannot read board identity: %s", esp_err_to_name(err));
    break;
  }
  return startup;
}

} // namespace

Board::Board()
    : _watchdog([this] { watchdog::feed(gpio::native::hal, _watchdog_done); }),
      _touch_service(gpio::native::hal) {}

void Board::init() {
  _model = detect_board();
  if (_model != BoardStartup::Gen10) {
    for (;;) {
      RTOS::task_notify_take(UINT32_MAX);
    }
  }

  init_watchdog(one_gen10::WATCHDOG_DONE);
  const esp_err_t nvs_result = init_nvs();
  if (nvs_result != ESP_OK) {
    AG_LOGW(TAG, "Settings storage unavailable (%s), using defaults", esp_err_to_name(nvs_result));
  }
  init_led(one_gen10::LED_DATA, one_gen10::LED_PIXEL_COUNT);
  init_i2c(one_gen10::I2C_SDA, one_gen10::I2C_SCL);
  init_touch(one_gen10::TOUCH_INT, one_gen10::TOUCH_PADS);
  // Deselect the panel before enabling the SPI clock and data pins.
  if (gpio::native::hal.configure(one_gen10::DISPLAY_CS, gpio::Mode::Output,
                                  gpio::PullMode::Floating, gpio::InterruptType::Disabled, 1)) {
    init_spi(one_gen10::SPI_HOST, one_gen10::SPI_CLK, one_gen10::SPI_MOSI);
    if (_spi_ready) {
      init_display();
    }
  } else {
    AG_LOGE(TAG, "SPI bus unavailable: cannot deselect panel");
  }

  _co2_uart.emplace(LP_UART_NUM_0, one_gen10::CO2_RX, one_gen10::CO2_TX);
  const bool co2_ready = _co2_uart->begin(S8_S88_BAUD);
  if (!co2_ready) {
    _co2_uart.reset();
  }
  AG_LOGI(TAG, "CO2 LP UART: %s", co2_ready ? "ready" : "unavailable");
  init_sensors();
}

void Board::init_display() {
  const SSD1680::Config config{.spi_host = one_gen10::SPI_HOST,
                               .cs = one_gen10::DISPLAY_CS,
                               .dc = one_gen10::DISPLAY_DC,
                               .reset = one_gen10::DISPLAY_RESET,
                               .busy = one_gen10::DISPLAY_BUSY};
  _panel.reset(new (std::nothrow) SSD1680(config));
  if (!_panel) {
    AG_LOGW(TAG, "Cannot allocate display driver");
    return;
  }

  Frontlight *frontlight = init_frontlight();
  if (!_display_service.init(*_panel, frontlight)) {
    AG_LOGW(TAG, "Display unavailable");
    _panel.reset();
  }
}

Frontlight *Board::init_frontlight() {
  if (!_frontlight.init(one_gen10::DISPLAY_FRONTLIGHT_PWM)) {
    AG_LOGW(TAG, "Display frontlight unavailable");
    return nullptr;
  }
  return &_frontlight;
}

void Board::init_sensors() {
  if (_co2_uart) {
    _sensors.co2 = init_sensor<S8>(*_co2_uart);
  }
  if (_i2c_bus) {
    _sensors.temp_hum = init_sensor<SHT40>(_i2c_bus);
    _sensors.tvoc_nox = init_sensor<SGP41>(_i2c_bus);
    for (const auto address : {SPL07_003::ADDRESS_SDO_GND, SPL07_003::ADDRESS_SDO_VDD}) {
      _sensors.pressure = init_sensor<SPL07_003>(_i2c_bus, address);
      if (_sensors.pressure) {
        break;
      }
    }
  }
  _sensors.pms_a = init_pm_sensor();
}

PMSensor *Board::init_pm_sensor() {
  if (_i2c_bus) {
    if (auto *sps30 = init_sensor<SPS30>(_i2c_bus)) {
      AG_LOGI(TAG, "PM source: SPS30");
      return sps30;
    }
  }

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
  _pm_uart.emplace(UART_NUM_0, one_gen10::PM_RX, one_gen10::PM_TX);
  if (_pm_uart->begin(PMS5003_BAUD)) {
    AG_LOGI(TAG, "PM UART0: ready");
    if (auto *pms5003 = init_sensor<PMS5003>(*_pm_uart)) {
      AG_LOGI(TAG, "PM source: PMS5003");
      return pms5003;
    }
    _pm_uart->end();
  } else {
    AG_LOGW(TAG, "PM UART0: unavailable");
  }
  _pm_uart.reset();
#else
  AG_LOGW(TAG, "PM UART0 disabled: select USB Serial/JTAG as the primary console in menuconfig");
#endif
  return nullptr;
}

void Board::init_watchdog(gpio_num_t done) {
  _watchdog_done = done;
  if (watchdog::init(gpio::native::hal, done)) {
    watchdog::feed(gpio::native::hal, done);
    (void)_watchdog.start(WATCHDOG_FEED_INTERVAL_MS, RTOS::get_time_ms());
  } else {
    AG_LOGE(TAG, "Failed to initialize watchdog DONE");
  }
}

void Board::init_led(gpio_num_t data_pin, unsigned pixel_count) {
  _led_bar.reset(new (std::nothrow) RmtLedBar(data_pin, pixel_count));
  if (!_led_bar) {
    AG_LOGW(TAG, "Cannot allocate LED bar driver");
  } else if (!_led_service.init(*_led_bar)) {
    _led_bar.reset();
  }
}

void Board::init_touch(gpio_num_t interrupt_pin, const TouchService::PadMap &pads) {
  if (!_i2c_bus) {
    AG_LOGW(TAG, "Touch unavailable: I2C bus unavailable");
    return;
  }
  std::unique_ptr<CAP1133> touch(new (std::nothrow) CAP1133(_i2c_bus));
  if (!touch || !_touch_service.init(*touch, interrupt_pin, pads)) {
    AG_LOGW(TAG, "Touch unavailable");
    return;
  }
  if (!touch->enable_pad_leds()) {
    AG_LOGW(TAG, "CAP1133 pad LED setup failed");
  }
  _touch_sensor = std::move(touch);
  AG_LOGI(TAG, "CAP1133 ready on GPIO%d (INT)", interrupt_pin);
}

void Board::init_i2c(gpio_num_t sda, gpio_num_t scl) {
  i2c_master_bus_config_t i2c{};
  i2c.i2c_port = I2C_NUM_0;
  i2c.sda_io_num = sda;
  i2c.scl_io_num = scl;
  i2c.clk_source = I2C_CLK_SRC_DEFAULT;
  i2c.glitch_ignore_cnt = I2C_GLITCH_FILTER_CYCLES;
  // R12 and R13 provide external pull-ups.
  const esp_err_t i2c_err = i2c_new_master_bus(&i2c, &_i2c_bus);
  AG_LOGI(TAG, "Sensor I2C: %s", esp_err_to_name(i2c_err));
}

void Board::init_spi(spi_host_device_t host, gpio_num_t clk, gpio_num_t mosi) {
  spi_bus_config_t spi{};
  spi.sclk_io_num = clk;
  spi.mosi_io_num = mosi;
  spi.miso_io_num = -1;
  spi.quadwp_io_num = -1;
  spi.quadhd_io_num = -1;
  spi.data4_io_num = -1;
  spi.data5_io_num = -1;
  spi.data6_io_num = -1;
  spi.data7_io_num = -1;
  const esp_err_t spi_err = spi_bus_initialize(host, &spi, SPI_DMA_CH_AUTO);
  _spi_ready = spi_err == ESP_OK;
  AG_LOGI(TAG, "SPI bus: %s", esp_err_to_name(spi_err));
}

Board::~Board() {
  _touch_service.stop();
  _touch_sensor.reset();
  delete _sensors.pressure;
  delete _sensors.pms_a;
  delete _sensors.tvoc_nox;
  delete _sensors.temp_hum;
  delete _sensors.co2;
  if (_pm_uart) {
    _pm_uart->end();
  }
  if (_co2_uart) {
    _co2_uart->end();
  }
  if (_spi_ready) {
    _display_service.stop();
    _panel.reset();
    spi_bus_free(one_gen10::SPI_HOST);
  }
  if (_i2c_bus != nullptr) {
    i2c_del_master_bus(_i2c_bus);
  }
}

DeviceInfo Board::device_info() const {
  DeviceInfo info;
  copy_text(info.serial, sizeof(info.serial), build_serial_number());
  copy_text(info.firmware, sizeof(info.firmware), build_firmware_version());
  info.model = _model == BoardStartup::Gen10 ? one_gen10::MODEL : "";
  info.last_reset = reset_reason_name(esp_reset_reason());
  return info;
}

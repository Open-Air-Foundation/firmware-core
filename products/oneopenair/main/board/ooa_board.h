/**
 * AirGradient OneOpenAir — Board interface
 *
 * Exposes initialized sensor drivers, the LED service, and the watchdog timer.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_BOARD_H
#define OOA_BOARD_H

#include "airgradient_uart.h"
#include "ooa_board_identity.h"
#include "nvs_config_store.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "display/ooa_display_service.h"
#include "display/ooa_ledc_frontlight.h"
#include "led/ooa_led_service.h"
#include "periodic_timer.h"
#include "services/sensor_manager.h"
#include "touch/ooa_touch_service.h"

#include <memory>
#include <optional>

class Board {
public:
  Board();
  ~Board();
  Board(const Board &) = delete;
  Board &operator=(const Board &) = delete;

  // Called once at boot. Blocks before touching any pins if the identity is unsupported.
  void init();
  ConfigStore &settings_store() { return _settings_store; }
  const Sensors &sensors() const { return _sensors; }
  LedService &led_service() { return _led_service; }
  DisplayService &display_service() { return _display_service; }
  TouchService &touch_service() { return _touch_service; }
  PeriodicTimer &watchdog_timer() { return _watchdog; }
  // Serial number, firmware version, model and last reset reason.
  DeviceInfo device_info() const;

private:
  void init_sensors();
  void init_display();
  Frontlight *init_frontlight();
  PMSensor *init_pm_sensor();
  void init_watchdog(gpio_num_t done);
  void init_led(gpio_num_t data_pin, unsigned pixel_count);
  void init_touch(gpio_num_t interrupt_pin, const TouchService::PadMap &pads);
  void init_i2c(gpio_num_t sda, gpio_num_t scl);
  void init_spi(spi_host_device_t host, gpio_num_t clk, gpio_num_t mosi);

  NvsConfigStore _settings_store{"oneopenair"};
  BoardStartup _model = BoardStartup::Unprovisioned;
  gpio_num_t _watchdog_done = GPIO_NUM_NC;
  PeriodicTimer _watchdog;
  std::unique_ptr<LedBar> _led_bar;
  LedService _led_service;
  i2c_master_bus_handle_t _i2c_bus = nullptr;
  bool _spi_ready = false;
  std::unique_ptr<EpaperPanel> _panel;
  LedcFrontlight _frontlight;
  DisplayService _display_service;
  std::optional<AirgradientUART> _co2_uart;
  std::optional<AirgradientUART> _pm_uart;
  // Owns the initialized drivers. The producer borrows their HAL interfaces.
  Sensors _sensors{};
  std::unique_ptr<CapTouchSensor> _touch_sensor;
  TouchService _touch_service;
};

#endif // OOA_BOARD_H

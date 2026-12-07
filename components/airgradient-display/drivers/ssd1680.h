/**
 * AirGradient — SSD1680 monochrome e-paper driver
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef SSD1680_H
#define SSD1680_H

#include "epaper_panel.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"

// 122 x 250 visible pixels in a byte-aligned 128 x 250 RAM window.
class SSD1680 final : public EpaperPanel {
public:
  static constexpr uint16_t VISIBLE_WIDTH = 122;
  static constexpr uint16_t RAM_WIDTH = 128;
  static constexpr uint16_t HEIGHT = 250;
  static constexpr size_t FRAME_BYTES = RAM_WIDTH / 8 * HEIGHT;

  struct Config {
    spi_host_device_t spi_host = SPI2_HOST;
    gpio_num_t cs = GPIO_NUM_NC;
    gpio_num_t dc = GPIO_NUM_NC;
    gpio_num_t reset = GPIO_NUM_NC;
    gpio_num_t busy = GPIO_NUM_NC;
    int clock_hz = 4000000;
  };

  explicit SSD1680(const Config &config);
  ~SSD1680() override;
  SSD1680(const SSD1680 &) = delete;
  SSD1680 &operator=(const SSD1680 &) = delete;

  bool init() override;
  bool refresh_full(const uint8_t *pixels, size_t size) override;
  bool refresh_fast(const uint8_t *pixels, size_t size) override;
  bool refresh_partial(Region region, const uint8_t *pixels, size_t size) override;
  bool deep_sleep() override;

private:
  enum class Mode { Full, Fast, Partial };
  enum Command : uint8_t {
    DRIVER_OUTPUT_CONTROL = 0x01,
    DEEP_SLEEP = 0x10,
    DATA_ENTRY_MODE = 0x11,
    SOFTWARE_RESET = 0x12,
    TEMPERATURE_SENSOR = 0x18,
    WRITE_TEMPERATURE = 0x1A,
    MASTER_ACTIVATE = 0x20,
    DISPLAY_UPDATE_CONTROL_1 = 0x21,
    DISPLAY_UPDATE_CONTROL_2 = 0x22,
    RAM_CURRENT = 0x24,
    RAM_PREVIOUS = 0x26,
    BORDER_WAVEFORM = 0x3C,
    RAM_X_WINDOW = 0x44,
    RAM_Y_WINDOW = 0x45,
    RAM_X_COUNTER = 0x4E,
    RAM_Y_COUNTER = 0x4F,
  };
  bool _refresh(Mode mode, Region region, const uint8_t *pixels, size_t size);
  bool _update_panel(Mode mode, Region region, const uint8_t *pixels, size_t size);
  bool _reset();
  bool _wait_idle() const;
  bool _prepare(Mode mode);
  bool _set_window(Region region);
  bool _write_plane(Command plane, Region region, const uint8_t *pixels, size_t size);
  bool _activate_and_wait(uint8_t sequence);
  bool _write_command(Command command);
  bool _write_register(Command command, uint8_t value);
  bool _write_register(Command command, const uint8_t *bytes, size_t size);
  bool _transfer(bool data, const uint8_t *bytes, size_t size);
  void _release_device();

  Config _config;
  spi_device_handle_t _spi = nullptr;
  uint8_t *_tx = nullptr;
  size_t _chunk_size = 0;
  bool _has_basemap = false;
};

#endif // SSD1680_H

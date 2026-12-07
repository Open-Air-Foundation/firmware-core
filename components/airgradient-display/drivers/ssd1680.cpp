/**
 * AirGradient — SSD1680 monochrome e-paper driver
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ssd1680.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
#include <cstring>

namespace {
constexpr char TAG[] = "SSD1680";
constexpr size_t TX_CHUNK_BYTES = 512;
constexpr uint32_t RESET_MS = 10;
constexpr uint32_t BUSY_POLL_MS = 10;
constexpr int64_t BUSY_TIMEOUT_US = 10000000;
constexpr uint32_t SLEEP_MS = 100;

constexpr uint8_t X_INCREMENT_Y_DECREMENT = 0x01;
constexpr uint8_t INTERNAL_TEMPERATURE_SENSOR = 0x80;
constexpr uint8_t LOAD_TEMPERATURE = 0xB1;
constexpr uint8_t LOAD_LUT = 0x91;
constexpr uint8_t FAST_LUT_TEMPERATURE_C = 100;
constexpr uint8_t WHITE_BORDER = 0x05;
constexpr uint8_t PARTIAL_BORDER = 0x80;
constexpr uint8_t NORMAL_RAM_OUTPUT = 0x80;
constexpr uint8_t UPDATE_FULL = 0xF7;
constexpr uint8_t UPDATE_FAST = 0xC7;
constexpr uint8_t UPDATE_PARTIAL = 0xFF;
constexpr uint8_t SLEEP_MODE_1 = 0x01;

constexpr EpaperPanel::Region FULL_WINDOW{0, 0, SSD1680::RAM_WIDTH, SSD1680::HEIGHT};

void delay_ms(uint32_t ms) {
  // Allow for the current tick being nearly over, including at low tick rates.
  vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

uint8_t low_byte(uint16_t value) { return static_cast<uint8_t>(value); }
uint8_t high_byte(uint16_t value) { return static_cast<uint8_t>(value >> 8); }
} // namespace

SSD1680::SSD1680(const Config &config) : _config(config) {}

SSD1680::~SSD1680() { _release_device(); }

void SSD1680::_release_device() {
  if (_spi) {
    spi_bus_remove_device(_spi);
    _spi = nullptr;
  }
  heap_caps_free(_tx);
  _tx = nullptr;
  _has_basemap = false;
}

bool SSD1680::init() {
  if (_spi) {
    return true;
  }
  if (!GPIO_IS_VALID_OUTPUT_GPIO(_config.cs) || !GPIO_IS_VALID_OUTPUT_GPIO(_config.dc) ||
      !GPIO_IS_VALID_OUTPUT_GPIO(_config.reset) || !GPIO_IS_VALID_GPIO(_config.busy) ||
      _config.clock_hz <= 0) {
    return false;
  }

  gpio_config_t outputs{};
  outputs.pin_bit_mask = (1ULL << _config.dc) | (1ULL << _config.reset);
  outputs.mode = GPIO_MODE_OUTPUT;
  gpio_config_t busy{};
  busy.pin_bit_mask = 1ULL << _config.busy;
  busy.mode = GPIO_MODE_INPUT;
  busy.pull_up_en = GPIO_PULLUP_ENABLE;
  // Preload the idle levels before enabling the outputs to avoid pulsing RESET.
  if (gpio_set_level(_config.dc, 1) != ESP_OK) {
    return false;
  }
  if (gpio_set_level(_config.reset, 1) != ESP_OK) {
    return false;
  }
  if (gpio_config(&outputs) != ESP_OK) {
    return false;
  }
  if (gpio_config(&busy) != ESP_OK) {
    return false;
  }

  spi_device_interface_config_t device{};
  device.clock_speed_hz = _config.clock_hz;
  device.spics_io_num = _config.cs;
  device.queue_size = 1;
  device.flags = SPI_DEVICE_NO_DUMMY;
  if (spi_bus_add_device(_config.spi_host, &device, &_spi) != ESP_OK) {
    return false;
  }
  size_t bus_limit = 0;
  if (spi_bus_get_max_transaction_len(_config.spi_host, &bus_limit) != ESP_OK || bus_limit == 0) {
    _release_device();
    return false;
  }
  _chunk_size = std::min(TX_CHUNK_BYTES, bus_limit);
  _tx = static_cast<uint8_t *>(spi_bus_dma_memory_alloc(_config.spi_host, _chunk_size, 0));
  if (!_tx || !_reset()) {
    _release_device();
    return false;
  }
  return true;
}

bool SSD1680::_wait_idle() const {
  const int64_t deadline = esp_timer_get_time() + BUSY_TIMEOUT_US;
  while (gpio_get_level(_config.busy)) {
    if (esp_timer_get_time() >= deadline) {
      ESP_LOGW(TAG, "BUSY remained high for 10 seconds");
      return false;
    }
    delay_ms(BUSY_POLL_MS);
  }
  return true;
}

bool SSD1680::_reset() {
  if (gpio_set_level(_config.reset, 0) != ESP_OK) {
    return false;
  }
  delay_ms(RESET_MS);
  if (gpio_set_level(_config.reset, 1) != ESP_OK) {
    return false;
  }
  delay_ms(RESET_MS);
  return _wait_idle();
}

bool SSD1680::_transfer(bool data, const uint8_t *bytes, size_t size) {
  if (gpio_set_level(_config.dc, data) != ESP_OK) {
    return false;
  }
  while (size > 0) {
    const size_t count = std::min(size, _chunk_size);
    spi_transaction_t t{};
    t.length = count * 8;
    if (count <= sizeof(t.tx_data)) {
      t.flags = SPI_TRANS_USE_TXDATA;
      std::memcpy(t.tx_data, bytes, count);
    } else {
      std::memcpy(_tx, bytes, count);
      t.tx_buffer = _tx;
    }
    if (spi_device_polling_transmit(_spi, &t) != ESP_OK) {
      return false;
    }
    bytes += count;
    size -= count;
  }
  return true;
}

bool SSD1680::_write_command(Command command) {
  const uint8_t opcode = command;
  return _transfer(false, &opcode, 1);
}

bool SSD1680::_write_register(Command command, uint8_t value) {
  return _write_register(command, &value, 1);
}

bool SSD1680::_write_register(Command command, const uint8_t *bytes, size_t size) {
  if (!_write_command(command)) {
    return false;
  }
  return _transfer(true, bytes, size);
}

bool SSD1680::_activate_and_wait(uint8_t sequence) {
  if (!_write_register(DISPLAY_UPDATE_CONTROL_2, sequence)) {
    return false;
  }
  if (!_write_command(MASTER_ACTIVATE)) {
    return false;
  }
  return _wait_idle();
}

bool SSD1680::_prepare(Mode mode) {
  if (!_reset()) {
    return false;
  }
  // Partial updates need the previous image in RAM. Only full-frame modes use software reset.
  if (mode != Mode::Partial) {
    if (!_write_command(SOFTWARE_RESET)) {
      return false;
    }
    if (!_wait_idle()) {
      return false;
    }
  }

  if (mode == Mode::Fast) {
    // Override the temperature before loading the shorter OTP waveform.
    if (!_write_register(TEMPERATURE_SENSOR, INTERNAL_TEMPERATURE_SENSOR)) {
      return false;
    }
    if (!_activate_and_wait(LOAD_TEMPERATURE)) {
      return false;
    }
    const uint8_t temperature_override[] = {FAST_LUT_TEMPERATURE_C, 0};
    if (!_write_register(WRITE_TEMPERATURE, temperature_override, sizeof(temperature_override))) {
      return false;
    }
    if (!_activate_and_wait(LOAD_LUT)) {
      return false;
    }
  }

  const uint8_t gate_settings[] = {low_byte(HEIGHT - 1), high_byte(HEIGHT - 1), 0};
  if (!_write_register(DRIVER_OUTPUT_CONTROL, gate_settings, sizeof(gate_settings))) {
    return false;
  }
  if (!_write_register(DATA_ENTRY_MODE, X_INCREMENT_Y_DECREMENT)) {
    return false;
  }

  if (mode == Mode::Partial) {
    return _write_register(BORDER_WAVEFORM, PARTIAL_BORDER);
  }
  if (mode == Mode::Full) {
    if (!_write_register(BORDER_WAVEFORM, WHITE_BORDER)) {
      return false;
    }
    const uint8_t ram_output_settings[] = {0, NORMAL_RAM_OUTPUT};
    if (!_write_register(DISPLAY_UPDATE_CONTROL_1, ram_output_settings,
                         sizeof(ram_output_settings))) {
      return false;
    }
    return _write_register(TEMPERATURE_SENSOR, INTERNAL_TEMPERATURE_SENSOR);
  }
  return true;
}

bool SSD1680::_set_window(Region region) {
  const uint8_t x_window[] = {low_byte(region.x / 8), low_byte((region.x + region.width - 1) / 8)};
  if (!_write_register(RAM_X_WINDOW, x_window, sizeof(x_window))) {
    return false;
  }

  // Panel RAM addresses count down from HEIGHT - 1 for top-to-bottom rows.
  const uint16_t first_row = HEIGHT - 1 - region.y;
  const uint16_t last_row = first_row + 1 - region.height;
  const uint8_t y_window[] = {low_byte(first_row), high_byte(first_row), low_byte(last_row),
                              high_byte(last_row)};
  return _write_register(RAM_Y_WINDOW, y_window, sizeof(y_window));
}

bool SSD1680::_write_plane(Command plane, Region region, const uint8_t *pixels, size_t size) {
  if (!_write_register(RAM_X_COUNTER, low_byte(region.x / 8))) {
    return false;
  }
  const uint16_t first_row = HEIGHT - 1 - region.y;
  const uint8_t y_counter[] = {low_byte(first_row), high_byte(first_row)};
  if (!_write_register(RAM_Y_COUNTER, y_counter, sizeof(y_counter))) {
    return false;
  }
  return _write_register(plane, pixels, size);
}

bool SSD1680::refresh_full(const uint8_t *pixels, size_t size) {
  return _refresh(Mode::Full, FULL_WINDOW, pixels, size);
}

bool SSD1680::refresh_fast(const uint8_t *pixels, size_t size) {
  return _refresh(Mode::Fast, FULL_WINDOW, pixels, size);
}

bool SSD1680::refresh_partial(Region region, const uint8_t *pixels, size_t size) {
  if (!_has_basemap || region.width == 0 || region.height == 0 || region.x % 8 ||
      region.width % 8 || region.x + region.width > RAM_WIDTH ||
      region.y + region.height > HEIGHT) {
    return false;
  }
  return _refresh(Mode::Partial, region, pixels, size);
}

bool SSD1680::_refresh(Mode mode, Region region, const uint8_t *pixels, size_t size) {
  if (!_spi || !pixels || size != static_cast<size_t>(region.width / 8) * region.height) {
    return false;
  }
  if (spi_device_acquire_bus(_spi, portMAX_DELAY) != ESP_OK) {
    return false;
  }

  const bool ok = _update_panel(mode, region, pixels, size);
  spi_device_release_bus(_spi);
  _has_basemap = ok;
  return ok;
}

bool SSD1680::_update_panel(Mode mode, Region region, const uint8_t *pixels, size_t size) {
  if (!_prepare(mode)) {
    return false;
  }
  if (!_set_window(region)) {
    return false;
  }
  if (!_write_plane(RAM_CURRENT, region, pixels, size)) {
    return false;
  }

  if (mode == Mode::Partial) {
    if (!_activate_and_wait(UPDATE_PARTIAL)) {
      return false;
    }
    // The next partial refresh compares both planes. Seed them with the image now on the glass.
    if (!_set_window(region)) {
      return false;
    }
    if (!_write_plane(RAM_PREVIOUS, region, pixels, size)) {
      return false;
    }
    return _write_plane(RAM_CURRENT, region, pixels, size);
  }

  if (!_write_plane(RAM_PREVIOUS, region, pixels, size)) {
    return false;
  }
  const uint8_t waveform = mode == Mode::Full ? UPDATE_FULL : UPDATE_FAST;
  return _activate_and_wait(waveform);
}

bool SSD1680::deep_sleep() {
  if (!_spi || spi_device_acquire_bus(_spi, portMAX_DELAY) != ESP_OK) {
    return false;
  }
  bool ok = _wait_idle();
  if (ok) {
    ok = _write_register(DEEP_SLEEP, SLEEP_MODE_1);
  }
  if (ok) {
    delay_ms(SLEEP_MS);
  }
  spi_device_release_bus(_spi);
  _has_basemap = false;
  return ok;
}

/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "cap1133.h"

#include "esp_log.h"

namespace {
constexpr char TAG[] = "CAP1133";
constexpr uint32_t I2C_HZ = 100000;
constexpr int I2C_TIMEOUT_MS = 100;
} // namespace

CAP1133::CAP1133(i2c_master_bus_handle_t i2c_bus, uint8_t address)
    : _i2c_bus(i2c_bus), _address(address) {}

CAP1133::~CAP1133() { _rm_device(); }

bool CAP1133::init() {
  _rm_device();
  if (_i2c_bus == nullptr) {
    ESP_LOGE(TAG, "i2c_bus is null");
    return false;
  }
  i2c_device_config_t dev_cfg{};
  dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  dev_cfg.device_address = _address;
  dev_cfg.scl_speed_hz = I2C_HZ;
  const esp_err_t err = i2c_master_bus_add_device(_i2c_bus, &dev_cfg, &_dev_handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "add device failed: %s", esp_err_to_name(err));
    return false;
  }

  uint8_t product_id = 0;
  uint8_t manufacturer_id = 0;
  if (!_read_reg(REG_PRODUCT_ID, product_id) || !_read_reg(REG_MANUFACTURER_ID, manufacturer_id)) {
    ESP_LOGE(TAG, "failed to read identity registers");
    _rm_device();
    return false;
  }
  if (product_id != PRODUCT_ID || manufacturer_id != EXPECTED_MANUFACTURER_ID) {
    ESP_LOGE(TAG, "unexpected identity: product=0x%02X manufacturer=0x%02X", product_id,
             manufacturer_id);
    _rm_device();
    return false;
  }
  if (!_apply_config() || !clear_interrupt()) {
    ESP_LOGE(TAG, "touch configuration or interrupt acknowledgement failed");
    _rm_device();
    return false;
  }
  return true;
}

bool CAP1133::enable_pad_leds() {
  return _write_reg(REG_LED_BEHAVIOR, LED_DIRECT_MODE) &&
         _write_reg(REG_LED_DIRECT_DUTY, LED_DUTY_MAX_100_MIN_0) &&
         _write_reg(REG_LED_POLARITY, TouchChannel::ALL) &&
         _write_reg(REG_SENSOR_INPUT_LED_LINKING, TouchChannel::ALL);
}

bool CAP1133::read(TouchData &out) {
  out = {};
  uint8_t touched = 0;
  uint8_t noise = 0;
  if (!_read_reg(REG_SENSOR_INPUT_STATUS, touched) || !_read_reg(REG_NOISE_FLAG_STATUS, noise)) {
    return false;
  }
  out.touched = touched & TouchChannel::ALL;
  out.noise = noise & TouchChannel::ALL;
  return true;
}

bool CAP1133::clear_interrupt() {
  uint8_t control = 0;
  return _read_reg(REG_MAIN_CONTROL, control) &&
         (!(control & MAIN_INTERRUPT) || _write_reg(REG_MAIN_CONTROL, control & ~MAIN_INTERRUPT));
}

bool CAP1133::_read_reg(uint8_t reg, uint8_t &out) {
  if (_dev_handle == nullptr) {
    return false;
  }
  return i2c_master_transmit_receive(_dev_handle, &reg, 1, &out, 1, I2C_TIMEOUT_MS) == ESP_OK;
}

bool CAP1133::_write_reg(uint8_t reg, uint8_t val) {
  if (_dev_handle == nullptr) {
    return false;
  }
  const uint8_t buf[] = {reg, val};
  return i2c_master_transmit(_dev_handle, buf, sizeof(buf), I2C_TIMEOUT_MS) == ESP_OK;
}

bool CAP1133::_apply_config() {
  // A warm ESP reset leaves the controller configured. Recalibrate after setting gain and sampling.
  uint8_t sensitivity = 0;
  uint8_t config2 = 0;
  return _write_reg(REG_MAIN_CONTROL, ACTIVE_GAIN_2X) &&
         _read_reg(REG_SENSITIVITY_CONTROL, sensitivity) &&
         _write_reg(REG_SENSITIVITY_CONTROL, sensitivity & ~DELTA_SENSE_MASK) &&
         _write_reg(REG_SENSOR_INPUT_ENABLE, TouchChannel::ALL) &&
         _write_reg(REG_MULTIPLE_TOUCH_CONFIG, SINGLE_PAD) &&
         _write_reg(REG_AVERAGING_AND_SAMPLING_CONFIG, SAMPLE_8_AT_1280_US_CYCLE_35_MS) &&
         _read_reg(REG_CONFIGURATION_2, config2) &&
         _write_reg(REG_CONFIGURATION_2,
                    (config2 | ALERT_ACTIVE_LOW) & ~DISABLE_RELEASE_INTERRUPT) &&
         _write_reg(REG_INTERRUPT_ENABLE, TouchChannel::ALL) &&
         _write_reg(REG_REPEAT_RATE_ENABLE, 0) &&
         _write_reg(REG_CALIBRATION_ACTIVATE, TouchChannel::ALL);
}

void CAP1133::_rm_device() {
  if (_dev_handle) {
    i2c_master_bus_rm_device(_dev_handle);
    _dev_handle = nullptr;
  }
}

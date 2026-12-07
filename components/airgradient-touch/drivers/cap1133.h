/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef CAP1133_H
#define CAP1133_H

#include "cap_touch_sensor.h"

#include "driver/i2c_master.h"

#include <cstdint>

// Three-channel capacitive touch input on the Microchip CAP1133.
class CAP1133 final : public CapTouchSensor {
public:
  static constexpr uint8_t PRODUCT_ID = 0x54;
  static constexpr uint8_t DEFAULT_ADDRESS = 0x28;

  explicit CAP1133(i2c_master_bus_handle_t i2c_bus, uint8_t address = DEFAULT_ADDRESS);
  ~CAP1133() override;
  CAP1133(const CAP1133 &) = delete;
  CAP1133 &operator=(const CAP1133 &) = delete;

  // CapTouchSensor interface
  bool init() override;
  bool read(TouchData &out) override;
  bool clear_interrupt() override;
  bool supports_noise() const override { return true; }

  // After init(), link each LED to its pad: lit at rest and dark while touched.
  bool enable_pad_leds();

private:
  bool _read_reg(uint8_t reg, uint8_t &out);
  bool _write_reg(uint8_t reg, uint8_t val);
  bool _apply_config();
  void _rm_device();

  i2c_master_bus_handle_t _i2c_bus;
  i2c_master_dev_handle_t _dev_handle{nullptr};
  uint8_t _address;

  // Register addresses
  static constexpr uint8_t REG_MAIN_CONTROL = 0x00;
  static constexpr uint8_t REG_SENSOR_INPUT_STATUS = 0x03;
  static constexpr uint8_t REG_NOISE_FLAG_STATUS = 0x0A;
  static constexpr uint8_t REG_SENSITIVITY_CONTROL = 0x1F;
  static constexpr uint8_t REG_SENSOR_INPUT_ENABLE = 0x21;
  static constexpr uint8_t REG_AVERAGING_AND_SAMPLING_CONFIG = 0x24;
  static constexpr uint8_t REG_CALIBRATION_ACTIVATE = 0x26;
  static constexpr uint8_t REG_INTERRUPT_ENABLE = 0x27;
  static constexpr uint8_t REG_REPEAT_RATE_ENABLE = 0x28;
  static constexpr uint8_t REG_MULTIPLE_TOUCH_CONFIG = 0x2A;
  static constexpr uint8_t REG_CONFIGURATION_2 = 0x44;
  static constexpr uint8_t REG_SENSOR_INPUT_LED_LINKING = 0x72;
  static constexpr uint8_t REG_LED_POLARITY = 0x73;
  static constexpr uint8_t REG_LED_BEHAVIOR = 0x81;
  static constexpr uint8_t REG_LED_DIRECT_DUTY = 0x93;
  static constexpr uint8_t REG_PRODUCT_ID = 0xFD;
  static constexpr uint8_t REG_MANUFACTURER_ID = 0xFE;

  // Register fields and configuration values
  static constexpr uint8_t MAIN_INTERRUPT = 1u << 0;
  static constexpr uint8_t ACTIVE_GAIN_2X = 1u << 6;
  static constexpr uint8_t DELTA_SENSE_MASK = 0x70; // Clearing these bits selects 128x sensitivity.
  static constexpr uint8_t SAMPLE_8_AT_1280_US_CYCLE_35_MS = 0x38;
  static constexpr uint8_t SINGLE_PAD = 1u << 7;
  static constexpr uint8_t ALERT_ACTIVE_LOW = 1u << 6;
  static constexpr uint8_t DISABLE_RELEASE_INTERRUPT = 1u << 0;
  static constexpr uint8_t LED_DIRECT_MODE = 0x00;
  static constexpr uint8_t LED_DUTY_MAX_100_MIN_0 = 0xF0;

  static constexpr uint8_t EXPECTED_MANUFACTURER_ID = 0x5D;
};

#endif // CAP1133_H

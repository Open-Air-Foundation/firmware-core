/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

// S12 register encodings that need no I2C, so host tests can hold them.
// From Senseair TDE15927 rev 3 (Modbus on S12 CO2), whose holding register N
// is at I2C address 0x80 + 2(N - 1) (MSB) and input register N at 2(N - 1).

#ifndef S12_REGISTERS_H
#define S12_REGISTERS_H

#include <cmath>
#include <cstdint>

namespace s12 {

// HR47 "Barometric air pressure value": signed 16 bit, 0.1 hPa, RAM (not
// EEPROM-mapped; 0xFFFF after power-on, so the host writes it again).
inline constexpr uint8_t REG_BAROMETRIC_PRESSURE_MSB = 0xDC;
inline constexpr float PRESSURE_MIN_HPA = 300.0f;  // register 3000
inline constexpr float PRESSURE_MAX_HPA = 1300.0f; // register 13000
inline constexpr float PRESSURE_UNITS_PER_HPA = 10.0f;

// IR10 "Measured concentration, filtered, not pressure compensated", ppm.
inline constexpr uint8_t REG_CO2_UNCOMPENSATED_MSB = 0x12;

// Meter control (HR19) bit 1 set disables ABC; an ABC period (HR14) of 0 or
// 65535 h disables it too.
inline constexpr uint8_t METER_CONTROL_ABC_DISABLE = 1U << 1;
inline constexpr uint16_t ABC_PERIOD_OFF = 0;
inline constexpr uint16_t ABC_PERIOD_OFF_TOO = 0xFFFF;

/// ABC runs only with meter control bit 1 clear and a period of 1..65534 h.
inline bool abc_enabled(uint8_t meter_control, uint16_t period_hours) {
  return (meter_control & METER_CONTROL_ABC_DISABLE) == 0 && period_hours != ABC_PERIOD_OFF &&
         period_hours != ABC_PERIOD_OFF_TOO;
}

/// The register value of a pressure in hPa, rounded to 0.1 hPa. False, and
/// `out` untouched, for a pressure outside 300..1300 hPa or not finite: the
/// S12 would compensate with its range's end instead.
inline bool pressure_register_value(float hpa, uint16_t &out) {
  if (!std::isfinite(hpa) || hpa < PRESSURE_MIN_HPA || hpa > PRESSURE_MAX_HPA) {
    return false;
  }
  out = static_cast<uint16_t>(std::lround(hpa * PRESSURE_UNITS_PER_HPA));
  return true;
}

} // namespace s12

#endif // S12_REGISTERS_H

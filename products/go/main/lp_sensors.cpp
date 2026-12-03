/**
 * AirGradient Go -- V3 sensors read by the LP core (see lp_sensors.h)
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "lp_sensors.h"

#include "go_ulp.h"
#include "lp_monitor.h"

bool LpTempHumSensor::read(TempHumData &out) {
  lp_record_t record{};
  if (!ulp_monitor_latest(record)) {
    return _driver.read(out);
  }
  out = TempHumData{};
  if ((record.valid & LP_REC_TEMP_HUM) == 0) {
    return false;
  }
  out = lp_record_to_ago(record, nullptr).temp_hum_a;
  return true;
}

bool LpPressureSensor::read(PressureData &out) {
  lp_record_t record{};
  const uint8_t *coef = ulp_monitor_spl07_coef();
  _from_lp = coef != nullptr && ulp_monitor_latest(record);
  if (!_from_lp) {
    return _driver.read(out);
  }
  out = PressureData{};
  _temperature = TempHumData{};
  if ((record.valid & LP_REC_PRESSURE) == 0) {
    return false;
  }
  out = lp_detail::spl07_compensate(coef, record.pressure_raw, record.pressure_temp_raw);
  if (out.is_pressure_valid()) {
    _temperature.temperature = lp_detail::spl07_temperature_c(coef, record.pressure_temp_raw);
  }
  return out.is_pressure_valid();
}

TempHumData LpPressureSensor::temp_hum_data() {
  return _from_lp ? _temperature : _driver.temp_hum_data();
}

bool LpCo2Sensor::read(CO2Data &out) {
  lp_record_t record{};
  if (!ulp_monitor_latest(record)) {
    return _driver.read(out);
  }
  out = CO2Data{};
  if ((record.valid & LP_REC_CO2) == 0) {
    return false;
  }
  out.co2 = record.co2_ppm;
  return true;
}

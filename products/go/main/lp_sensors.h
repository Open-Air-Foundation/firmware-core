#pragma once

/**
 * AirGradient Go -- V3 sensors read by the LP core
 *
 * On V3 the LP core reads the SHT4x, SPL07-003 and S12 every second, awake or
 * asleep.  These adapters give the HP core's SensorManager those reads, so the
 * HP core never addresses the sensors while the LP core does (a second reader
 * would clear the SPL07's data-ready flags or interrupt an SHT4x measurement).
 * init() and S12 commands go to the HP driver.  When the LP core is not
 * producing reads, read() falls back to the HP driver.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "hal/co2_sensor.h"
#include "hal/pressure_sensor.h"
#include "hal/temp_hum_sensor.h"

class LpTempHumSensor final : public TempHumSensor {
public:
  explicit LpTempHumSensor(TempHumSensor &driver) : _driver(driver) {}
  bool init() override { return _driver.init(); }
  bool read(TempHumData &out) override;

private:
  TempHumSensor &_driver;
};

class LpPressureSensor final : public PressureSensor {
public:
  explicit LpPressureSensor(PressureSensor &driver) : _driver(driver) {}
  bool init() override { return _driver.init(); }
  bool read(PressureData &out) override;
  bool supports_temp_hum() const override { return _driver.supports_temp_hum(); }
  TempHumData temp_hum_data() override;

private:
  PressureSensor &_driver;
  bool _from_lp = false;
  TempHumData _temperature{};
};

class LpCo2Sensor final : public CO2Sensor {
public:
  explicit LpCo2Sensor(CO2Sensor &driver) : _driver(driver) {}
  bool init() override { return _driver.init(); }
  bool read(CO2Data &out) override;
  bool supports_temp_hum() const override { return _driver.supports_temp_hum(); }
  TempHumData temp_hum_data() override { return _driver.temp_hum_data(); }
  bool supports_calibration() const override { return _driver.supports_calibration(); }
  bool do_baseline_calibration(int baseline_ppm = 400) override {
    return _driver.do_baseline_calibration(baseline_ppm);
  }
  bool is_baseline_calibration_done() override { return _driver.is_baseline_calibration_done(); }
  bool supports_abc_period_configuration() const override {
    return _driver.supports_abc_period_configuration();
  }
  bool set_abc_period_days(int days) override { return _driver.set_abc_period_days(days); }

private:
  CO2Sensor &_driver;
};

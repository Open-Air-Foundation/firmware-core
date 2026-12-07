/**
 * AirGradient OneOpenAir — Diagnostic consumer
 *
 * Logs sensor readings received from the orchestrator.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_DIAGNOSTIC_CONSUMER_H
#define OOA_DIAGNOSTIC_CONSUMER_H

#include "ag_log.h"
#include "ooa_orchestrator.h"

class DiagnosticConsumer final : public MeasurementConsumer {
public:
  void consume(const SensorData &reading) override {
    switch (reading.type) {
    case SensorType::CO2:
      AG_LOGI("OneOpenAir", "CO2: %d ppm", reading.co2.co2);
      break;
    case SensorType::PM:
      AG_LOGI("OneOpenAir", "PM1 / PM2.5 / PM10: %.1f / %.1f / %.1f ug/m3", reading.pm.pm_01,
              reading.pm.pm_25, reading.pm.pm_10);
      break;
    case SensorType::Gas:
      AG_LOGI("OneOpenAir", "Gas raw VOC / NOx: %d / %d", reading.gas.tvoc_raw,
              reading.gas.nox_raw);
      break;
    case SensorType::TempHum:
      AG_LOGI("OneOpenAir", "Temperature: %.2f C, humidity: %.2f %%", reading.temp_hum.temperature,
              reading.temp_hum.humidity);
      break;
    case SensorType::Pressure:
      AG_LOGI("OneOpenAir", "Pressure: %.2f hPa", reading.pressure.pressure);
      break;
    }
  }
};

#endif // OOA_DIAGNOSTIC_CONSUMER_H

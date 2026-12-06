#pragma once

#include "ag_log.h"
#include "orchestrator.h"

class DiagnosticConsumer final : public MeasurementConsumer {
public:
  void consume(const MeasuresBasic &measures) override {
    AG_LOGI("OneOpenAir", "Placeholder CO2 sample: %d ppm", measures.co2.co2);
  }
};

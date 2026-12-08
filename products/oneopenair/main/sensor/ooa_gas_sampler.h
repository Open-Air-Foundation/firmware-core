/**
 * AirGradient OneOpenAir — SGP41 acquisition
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */
#pragma once

#include <optional>

#include "rtos.h"
#include "hal/tvoc_nox_sensor.h"
#include "services/gas_index_processor.h"

struct GasSample {
  uint64_t sampled_at_ms;
  TVOCNOxData data;
};

// Application-lifetime worker. Only the gas task accesses the SGP41 and its algorithms.
class GasSampler {
public:
  static constexpr uint32_t SAMPLE_INTERVAL_MS = 1000;
  explicit GasSampler(TVOCNOxSensor &sensor);
  ~GasSampler();
  bool start();

  // Sensor producer side.
  void set_compensation(const TempHumData &ambient);
  bool receive(GasSample &sample, uint32_t timeout_ms);

  // Gas task side. Call sample_due only after successful conditioning startup.
  bool begin_sampling();
  uint32_t sample_due();

private:
#ifdef TEST_HOST
  friend class SensorProducerTestAccess;
#endif
  static void task_entry(void *arg);
  void release_resources();

  TVOCNOxSensor &_sensor;
  GasIndexProcessor _gas_index;
  RtosQueueHandle _samples = nullptr;
  std::optional<RtosMutex> _ambient_mutex;
  TempHumData _ambient{};
  uint64_t _next_read_ms = 0;
};

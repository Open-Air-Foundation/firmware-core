/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#pragma once

#include "measures_types.h"

extern "C" {
#include "sensirion_gas_index_algorithm.h"
}

// Stateful VOC and NOx calculations for a single sensor, called at a fixed cadence.
class GasIndexProcessor {
public:
  static constexpr int DEFAULT_LEARNING_OFFSET_HOURS = 12;
  bool configure(uint32_t sampling_interval_ms,
                 int tvoc_learning_offset = DEFAULT_LEARNING_OFFSET_HOURS,
                 int nox_learning_offset = DEFAULT_LEARNING_OFFSET_HOURS);
  // Call after successful configuration. Each valid raw field advances its own algorithm.
  TVOCNOxData process(const TVOCNOxData &raw);
  bool set_learning_offsets(int tvoc_learning_offset, int nox_learning_offset);

private:
  GasIndexAlgorithmParams _voc_params{};
  GasIndexAlgorithmParams _nox_params{};
};

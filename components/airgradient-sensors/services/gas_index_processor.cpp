/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "services/gas_index_processor.h"

#include "ag_log.h"

namespace {
constexpr char TAG[] = "GasIndexProcessor";

constexpr uint32_t ONE_SECOND_MS = 1000;
constexpr uint32_t TEN_SECONDS_MS = 10000;
constexpr int LEARNING_OFFSET_HOURS_MIN = 1;
constexpr int LEARNING_OFFSET_HOURS_MAX = 1000;

bool is_learning_offset_valid(int value) {
  return value >= LEARNING_OFFSET_HOURS_MIN && value <= LEARNING_OFFSET_HOURS_MAX;
}

bool set_learning_offset(GasIndexAlgorithmParams &params, int learning_offset) {
  int32_t index_offset = 0;
  int32_t current_learning_offset = 0;
  int32_t learning_gain = 0;
  int32_t gating_duration = 0;
  int32_t initial_std = 0;
  int32_t gain_factor = 0;
  GasIndexAlgorithm_get_tuning_parameters(&params, &index_offset, &current_learning_offset,
                                          &learning_gain, &gating_duration, &initial_std,
                                          &gain_factor);
  if (current_learning_offset == learning_offset) {
    return false;
  }

  GasIndexAlgorithm_set_tuning_parameters(&params, index_offset, learning_offset, learning_gain,
                                          gating_duration, initial_std, gain_factor);
  return true;
}

} // namespace

bool GasIndexProcessor::configure(uint32_t sampling_interval_ms, int tvoc_learning_offset,
                                  int nox_learning_offset) {
  if (sampling_interval_ms != ONE_SECOND_MS && sampling_interval_ms != TEN_SECONDS_MS) {
    AG_LOGE(TAG, "Unsupported gas-index interval %lu ms",
            static_cast<unsigned long>(sampling_interval_ms));
    return false;
  }
  if (!is_learning_offset_valid(tvoc_learning_offset) ||
      !is_learning_offset_valid(nox_learning_offset)) {
    AG_LOGE(TAG, "Invalid learning offsets tvoc=%d nox=%d", tvoc_learning_offset,
            nox_learning_offset);
    return false;
  }

  const float sampling_interval_s = static_cast<float>(sampling_interval_ms) / ONE_SECOND_MS;
  GasIndexAlgorithm_init_with_sampling_interval(&_voc_params, GasIndexAlgorithm_ALGORITHM_TYPE_VOC,
                                                sampling_interval_s);
  GasIndexAlgorithm_init_with_sampling_interval(&_nox_params, GasIndexAlgorithm_ALGORITHM_TYPE_NOX,
                                                sampling_interval_s);
  (void)set_learning_offset(_voc_params, tvoc_learning_offset);
  (void)set_learning_offset(_nox_params, nox_learning_offset);

  AG_LOGI(TAG, "gas-index algorithm configured (%.0f s interval, tvoc=%d h, nox=%d h)",
          sampling_interval_s, tvoc_learning_offset, nox_learning_offset);
  return true;
}

bool GasIndexProcessor::set_learning_offsets(int tvoc_learning_offset, int nox_learning_offset) {
  if (!is_learning_offset_valid(tvoc_learning_offset) ||
      !is_learning_offset_valid(nox_learning_offset)) {
    return false;
  }

  const bool tvoc_changed = set_learning_offset(_voc_params, tvoc_learning_offset);
  const bool nox_changed = set_learning_offset(_nox_params, nox_learning_offset);
  AG_LOGI(TAG, "gas-index learning offsets tvoc=%d h%s, nox=%d h%s", tvoc_learning_offset,
          tvoc_changed ? " applied" : " unchanged", nox_learning_offset,
          nox_changed ? " applied" : " unchanged");
  return true;
}

TVOCNOxData GasIndexProcessor::process(const TVOCNOxData &raw) {
  TVOCNOxData result{};
  // Sensirion returns zero during blackout. Leave that index at its invalid sentinel.
  if (raw.is_tvoc_raw_valid()) {
    result.tvoc_raw = raw.tvoc_raw;
    int32_t index = 0;
    GasIndexAlgorithm_process(&_voc_params, raw.tvoc_raw, &index);
    if (index != 0) {
      result.tvoc_index = index;
    }
  }
  if (raw.is_nox_raw_valid()) {
    result.nox_raw = raw.nox_raw;
    int32_t index = 0;
    GasIndexAlgorithm_process(&_nox_params, raw.nox_raw, &index);
    if (index != 0) {
      result.nox_index = index;
    }
  }
  return result;
}

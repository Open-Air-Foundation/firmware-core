#pragma once

/**
 * AirGradient Go -- LP-core deep-sleep monitor: host-safe decisions
 *
 * During V3 deep sleep the LP core samples the low-power sensors into
 * lp_shared_t records and wakes the HP core on touch, motion or charger
 * events.  These helpers turn its results into HP-core decisions.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <cmath>
#include <cstdint>

#include "go_types.h"
#include "measures_types.h"
#include "ulp/lp_shared.h"

/// A touch wakes the device like the power button; motion and charger events
/// refresh it like a timer wake.
inline WakeCause wake_cause_from_lp(uint32_t lp_wake_reasons) {
  return (lp_wake_reasons & LP_WAKE_TOUCH) != 0 ? WakeCause::Button : WakeCause::Timer;
}

struct LpSamplingPlan {
  uint32_t hp_sleep_ms = 0;      ///< Deep sleep until the HP core's own timer wake
  uint32_t first_sample_ms = 0;  ///< First LP sample, from the start of sleep
  uint32_t sample_period_ms = 0; ///< Between LP samples
  uint8_t samples = 0;           ///< LP samples before the HP wake
};

/// The HP core measures once every `rounds_per_wake` intervals; the LP core
/// takes the rounds in between, at the times the HP core would have woken.
inline LpSamplingPlan plan_lp_sampling(uint32_t sleep_ms, uint32_t interval_ms,
                                       uint8_t rounds_per_wake) {
  LpSamplingPlan plan{};
  plan.hp_sleep_ms = sleep_ms;
  if (rounds_per_wake <= 1 || interval_ms == 0) {
    return plan;
  }
  uint32_t samples = rounds_per_wake - 1U;
  if (samples > LP_RECORD_CAPACITY) {
    samples = LP_RECORD_CAPACITY;
  }
  plan.samples = static_cast<uint8_t>(samples);
  plan.first_sample_ms = sleep_ms;
  plan.sample_period_ms = interval_ms;
  plan.hp_sleep_ms = sleep_ms + samples * interval_ms;
  return plan;
}

namespace lp_detail {

// SHT4x datasheet conversion, as in sht40.cpp.
inline constexpr float SHT_TICKS_FULL_SCALE = 65535.0f;
inline constexpr float SHT_T_OFFSET_C = -45.0f;
inline constexpr float SHT_T_SPAN_C = 175.0f;
inline constexpr float SHT_RH_OFFSET = -6.0f;
inline constexpr float SHT_RH_SPAN = 125.0f;

// SPL07-003 compensation, as in spl07_003.cpp (16x oversampling with shift).
inline constexpr float SPL07_SCALE_FACTOR = 253952.0f;
inline constexpr float SPL07_TEMPERATURE_OFFSET_SCALE = 0.5f;
inline constexpr float SPL07_MAX_SENSOR_TEMPERATURE_C = 85.0f;
inline constexpr float PA_PER_HPA = 100.0f;
inline constexpr float SEA_LEVEL_PRESSURE_HPA = 1013.25f;
inline constexpr float ALTITUDE_SCALE_M = 44330.0f;
inline constexpr float ALTITUDE_EXPONENT = 0.1903f;

inline constexpr float MV_PER_V = 1000.0f;

inline int32_t sign_extend(int32_t value, uint8_t bits) {
  if ((value & (int32_t{1} << (bits - 1))) != 0) {
    value -= int32_t{1} << bits;
  }
  return value;
}

/// SPL07-003 sensor temperature in °C from its raw value and coefficients.
inline float spl07_temperature_c(const uint8_t *c, int32_t temperature_raw) {
  const auto u = [c](int i) { return static_cast<int32_t>(c[i]); };
  const float c0 = static_cast<float>(sign_extend((u(0) << 4) | (u(1) >> 4), 12));
  const float c1 = static_cast<float>(sign_extend(((u(1) & 0x0F) << 8) | u(2), 12));
  return c0 * SPL07_TEMPERATURE_OFFSET_SCALE +
         c1 * (static_cast<float>(temperature_raw) / SPL07_SCALE_FACTOR);
}

/// Pressure in hPa (and altitude) from SPL07-003 raw values and its 21
/// coefficient bytes (datasheet section 7.11 packing, section 4.6.1 formula).
inline PressureData spl07_compensate(const uint8_t *c, int32_t pressure_raw,
                                     int32_t temperature_raw) {
  const auto u = [c](int i) { return static_cast<int32_t>(c[i]); };
  const float c0 = static_cast<float>(sign_extend((u(0) << 4) | (u(1) >> 4), 12));
  const float c1 = static_cast<float>(sign_extend(((u(1) & 0x0F) << 8) | u(2), 12));
  const float c00 = static_cast<float>(sign_extend((u(3) << 12) | (u(4) << 4) | (u(5) >> 4), 20));
  const float c10 = static_cast<float>(sign_extend(((u(5) & 0x0F) << 16) | (u(6) << 8) | u(7), 20));
  const float c01 = static_cast<float>(sign_extend((u(8) << 8) | u(9), 16));
  const float c11 = static_cast<float>(sign_extend((u(10) << 8) | u(11), 16));
  const float c20 = static_cast<float>(sign_extend((u(12) << 8) | u(13), 16));
  const float c21 = static_cast<float>(sign_extend((u(14) << 8) | u(15), 16));
  const float c30 = static_cast<float>(sign_extend((u(16) << 8) | u(17), 16));
  const float c31 = static_cast<float>(sign_extend((u(18) << 4) | (u(19) >> 4), 12));
  const float c40 = static_cast<float>(sign_extend(((u(19) & 0x0F) << 8) | u(20), 12));

  const float p = static_cast<float>(pressure_raw) / SPL07_SCALE_FACTOR;
  const float t = static_cast<float>(temperature_raw) / SPL07_SCALE_FACTOR;

  PressureData out{};
  TempHumData sensor_temperature{};
  sensor_temperature.temperature = c0 * SPL07_TEMPERATURE_OFFSET_SCALE + c1 * t;
  if (!sensor_temperature.is_temp_valid() ||
      sensor_temperature.temperature > SPL07_MAX_SENSOR_TEMPERATURE_C) {
    return out;
  }
  const float pressure_pa = c00 + p * (c10 + p * (c20 + p * (c30 + p * c40))) +
                            t * (c01 + p * (c11 + p * (c21 + p * c31)));
  PressureData data{};
  data.pressure = pressure_pa / PA_PER_HPA;
  if (!data.is_pressure_valid()) {
    return out;
  }
  out.pressure = data.pressure;
  data.altitude = ALTITUDE_SCALE_M *
                  (1.0f - std::pow(data.pressure / SEA_LEVEL_PRESSURE_HPA, ALTITUDE_EXPONENT));
  if (data.is_altitude_valid()) {
    out.altitude = data.altitude;
  }
  return out;
}

} // namespace lp_detail

/// One LP-core sample as a measurement.  PM and gas fields stay invalid: the
/// LP core does not run the SPS30 or the SGP41.  `spl07_coef` may be null.
inline MeasuresAGo lp_record_to_ago(const lp_record_t &record, const uint8_t *spl07_coef) {
  using namespace lp_detail;
  MeasuresAGo ago{};
  if ((record.valid & LP_REC_TEMP_HUM) != 0) {
    ago.temp_hum_a.temperature =
        SHT_T_OFFSET_C +
        SHT_T_SPAN_C * (static_cast<float>(record.sht_t_raw) / SHT_TICKS_FULL_SCALE);
    ago.temp_hum_a.humidity = SHT_RH_OFFSET + SHT_RH_SPAN * (static_cast<float>(record.sht_rh_raw) /
                                                             SHT_TICKS_FULL_SCALE);
  }
  if ((record.valid & LP_REC_PRESSURE) != 0 && spl07_coef != nullptr) {
    ago.pressure = spl07_compensate(spl07_coef, record.pressure_raw, record.pressure_temp_raw);
  }
  if ((record.valid & LP_REC_CO2) != 0) {
    ago.co2.co2 = record.co2_ppm;
  }
  if ((record.valid & LP_REC_BATTERY) != 0) {
    ago.power.battery_voltage = static_cast<float>(record.battery_mv) / MV_PER_V;
    ago.power.battery_percentage = static_cast<float>(record.battery_soc);
  }
  return ago;
}

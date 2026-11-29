/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef AIRGRADIENT_DRY_AIR_H
#define AIRGRADIENT_DRY_AIR_H

// The CO2 mole fraction in dry air, from the measured (moist) one, the
// temperature, the relative humidity and the pressure.
//
// The water vapour mole fraction is x_H2O = e / p with the vapour pressure
// e = RH / 100 * f(p) * e_w(T), where e_w is the saturation vapour pressure
// over water and f the enhancement factor (WMO-No. 8, 2018 edition, Annex
// 4.B):
//
//   e_w(T) = 6.112 hPa * exp(17.62 T / (243.12 + T))      T in degC
//   f(p)   = 1.0016 + 3.15e-6 p - 0.074 / p               p in hPa
//
// and the CO2 mole fraction in dry air is x_CO2 / (1 - x_H2O). The vapour
// pressure is that of the air the humidity sensor measures: a sensor warmed
// by its enclosure reads a lower RH at a higher T, the same e.

#include <cmath>

namespace dry_air {

// WMO-No. 8 (2018), Annex 4.B: the Magnus form over water and the
// enhancement factor.
inline constexpr double E_W_HPA = 6.112;
inline constexpr double E_W_A = 17.62;
inline constexpr double E_W_B_C = 243.12;
inline constexpr double F_A = 1.0016;
inline constexpr double F_B_PER_HPA = 3.15e-6;
inline constexpr double F_C_HPA = 0.074;
inline constexpr double PERCENT = 100.0;

inline constexpr double MIN_TEMP_C = -45.0; // the Magnus form's range
inline constexpr double MAX_TEMP_C = 60.0;
inline constexpr double MIN_PRESSURE_HPA = 300.0;
inline constexpr double MAX_PRESSURE_HPA = 1100.0;
inline constexpr double MAX_CO2_PPM = 10000.0;

/// Saturation vapour pressure over water, hPa (WMO-No. 8, Annex 4.B).
inline double saturation_vapour_pressure_hpa(double temp_c) {
  return E_W_HPA * std::exp(E_W_A * temp_c / (E_W_B_C + temp_c));
}

/// Water vapour mole fraction of air at temp_c, rh_pct and pressure_hpa;
/// NaN for an input outside its range or not finite.
inline double water_vapour_fraction(double temp_c, double rh_pct, double pressure_hpa) {
  if (!std::isfinite(temp_c) || !std::isfinite(rh_pct) || !std::isfinite(pressure_hpa) ||
      temp_c < MIN_TEMP_C || temp_c > MAX_TEMP_C || rh_pct < 0.0 || rh_pct > PERCENT ||
      pressure_hpa < MIN_PRESSURE_HPA || pressure_hpa > MAX_PRESSURE_HPA) {
    return NAN;
  }
  const double f = F_A + F_B_PER_HPA * pressure_hpa - F_C_HPA / pressure_hpa;
  return rh_pct / PERCENT * f * saturation_vapour_pressure_hpa(temp_c) / pressure_hpa;
}

/// The CO2 mole fraction in dry air, in the unit of co2 (ppm); NaN when an
/// input is outside its range or not finite.
inline double co2_dry(double co2, double temp_c, double rh_pct, double pressure_hpa) {
  if (!std::isfinite(co2) || co2 < 0.0 || co2 > MAX_CO2_PPM) {
    return NAN;
  }
  const double x = water_vapour_fraction(temp_c, rh_pct, pressure_hpa);
  if (std::isnan(x)) {
    return NAN;
  }
  return co2 / (1.0 - x);
}

} // namespace dry_air

#endif // AIRGRADIENT_DRY_AIR_H

/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

#include "dry_air.h"

namespace {

bool close(double got, double want, double rel) {
  return std::fabs(got - want) <= rel * std::fabs(want) + 1e-12;
}

} // namespace

// Published saturation vapour pressures over water (hPa); the Magnus form is
// within 0.3 % of them over this range.
TEST_CASE("dry air: saturation vapour pressure", "[dry_air]") {
  CHECK(close(dry_air::saturation_vapour_pressure_hpa(0.0), 6.112, 3e-3));
  CHECK(close(dry_air::saturation_vapour_pressure_hpa(20.0), 23.37, 3e-3));
  CHECK(close(dry_air::saturation_vapour_pressure_hpa(30.0), 42.43, 3e-3));
}

// 25 degC, 50 %RH, 1013.25 hPa: about 1.57 % water vapour.
TEST_CASE("dry air: water vapour fraction", "[dry_air]") {
  const double x = dry_air::water_vapour_fraction(25.0, 50.0, 1013.25);
  CHECK(x > 0.0155);
  CHECK(x < 0.0159);
}

// Expected values from an independent Python implementation of the WMO-No. 8
// Annex 4.B formula (double precision): {co2, T degC, RH %, p hPa, dry}.
TEST_CASE("dry air: CO2 mole fraction in dry air", "[dry_air]") {
  struct Case {
    double co2, t, rh, p, dry;
  };
  const Case cases[] = {
      {405, 20, 50, 1013.25, 409.7385364112889},
      {420, 25, 50, 1013.25, 426.68498043002955},
      {500, 30, 90, 1000, 519.9027546705801},
      {400, 0, 100, 1013, 402.4396006993029},
      {450, -10, 80, 950, 451.0952663837731},
      {405, 6.98, 65.97, 1021.91, 407.64252514235966},
      {1000, 40, 30, 850, 1026.8118611728596},
      {420, 60, 100, 1100, 513.8655180633317},
      {420, -45, 0, 300, 420.0},
      {0, 20, 50, 1013.25, 0.0},
  };
  for (const auto &c : cases) {
    INFO("co2 " << c.co2 << " T " << c.t << " RH " << c.rh << " p " << c.p);
    CHECK(close(dry_air::co2_dry(c.co2, c.t, c.rh, c.p), c.dry, 1e-9));
  }
}

TEST_CASE("dry air: inputs outside their range give NaN", "[dry_air]") {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  const double bad[][4] = {{420, 61, 50, 1000},   {420, -46, 50, 1000},  {420, 20, 101, 1000},
                           {420, 20, -0.1, 1000}, {420, 20, 50, 299},    {420, 20, 50, 1101},
                           {-1, 20, 50, 1000},    {10001, 20, 50, 1000}, {nan, 20, 50, 1000},
                           {420, nan, 50, 1000},  {420, 20, inf, 1000},  {420, 20, 50, nan}};
  for (const auto &b : bad) {
    INFO("co2 " << b[0] << " T " << b[1] << " RH " << b[2] << " p " << b[3]);
    CHECK(std::isnan(dry_air::co2_dry(b[0], b[1], b[2], b[3])));
  }
}

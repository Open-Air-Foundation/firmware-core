/**
 * AirGradient OneOpenAir — Reading history for the trend views
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_TREND_H
#define OOA_TREND_H

#include <cstdint>

// One reading over the plot span: POINTS buckets, each the mean of the samples
// added while it was open. The caller closes a bucket every span / POINTS, so
// the span always holds the same number of points. Held in RAM only.
class Trend {
public:
  static constexpr int POINTS = 180;

  // Adds a sample to the open bucket.
  void add(float value);

  // Closes the open bucket: stores its mean, or a gap if it had no samples.
  void close_bucket();

  // Number of stored points, at most POINTS.
  int size() const { return _count; }

  // Point i, 0 = oldest. False for a gap.
  bool at(int i, float &value) const;

private:
  float _values[POINTS] = {};
  bool _valid[POINTS] = {};
  int _head = 0; // slot the next point goes to
  int _count = 0;
  double _sum = 0;
  uint32_t _samples = 0;
};

#endif // OOA_TREND_H

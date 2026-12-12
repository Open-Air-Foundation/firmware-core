/**
 * AirGradient OneOpenAir — Reading history for the trend views
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_trend.h"

void Trend::add(float value) {
  _sum += value;
  ++_samples;
}

void Trend::close_bucket() {
  _valid[_head] = _samples > 0;
  _values[_head] = _samples > 0 ? static_cast<float>(_sum / _samples) : 0.0f;
  _head = (_head + 1) % POINTS;
  if (_count < POINTS) {
    ++_count;
  }
  _sum = 0;
  _samples = 0;
}

bool Trend::at(int i, float &value) const {
  if (i < 0 || i >= _count) {
    return false;
  }
  const int slot = (_head - _count + i + POINTS) % POINTS;
  value = _values[slot];
  return _valid[slot];
}

/**
 * AirGradient OneOpenAir — Rolling average for one measurement
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

class SampleWindow {
public:
  SampleWindow(size_t capacity, float unavailable)
      : _capacity(std::clamp<size_t>(capacity, 1, MAX_CAPACITY)), _unavailable(unavailable) {}

  void add(uint64_t sampled_at_ms, float value, bool valid) {
    if (!valid || !std::isfinite(value)) {
      return;
    }
    _samples[_next] = {sampled_at_ms, value};
    _next = (_next + 1) % _capacity;
    if (_count < _capacity) {
      ++_count;
    }
  }

  float average(uint64_t now_ms) const {
    double sum = 0;
    size_t valid_count = 0;
    for (size_t i = 0; i < _count; ++i) {
      if (now_ms - _samples[i].sampled_at_ms < MAX_AGE_MS) {
        sum += _samples[i].value;
        ++valid_count;
      }
    }
    return valid_count ? static_cast<float>(sum / valid_count) : _unavailable;
  }

private:
  static constexpr size_t MAX_CAPACITY = 12;
  static constexpr uint32_t MAX_AGE_MS = 60000;
  struct Sample {
    uint64_t sampled_at_ms;
    float value;
  };

  const size_t _capacity;
  const float _unavailable;
  std::array<Sample, MAX_CAPACITY> _samples{};
  size_t _next = 0;
  size_t _count = 0;
};

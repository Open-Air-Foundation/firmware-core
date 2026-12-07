#pragma once

#include <cstdint>

/// Add correction_s to route records with zero-based indices below prefix_count.
struct RouteTimeMetadata {
  int64_t correction_s = 0;
  uint32_t prefix_count = 0;
};

#pragma once

#include <cstdint>
#include <type_traits>

#include "measures_types.h"

enum class EventType : uint8_t { SensorDataReady };

struct Event {
  EventType type;
  MeasuresBasic measures;
};

static_assert(std::is_trivially_copyable_v<Event>, "The RTOS queue copies events by value");

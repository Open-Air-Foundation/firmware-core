#pragma once

#include <cstdint>
#include <type_traits>

#include "measures_types.h"

enum class EventType : uint8_t { SensorDataReady };

enum class SensorType : uint8_t { CO2, PM, Gas, TempHum, Pressure };

struct SensorData {
  SensorType type = SensorType::CO2;
  union {
    CO2Data co2{};
    PMData pm;
    TVOCNOxData gas;
    TempHumData temp_hum;
    PressureData pressure;
  };
};

struct Event {
  EventType type;
  union {
    SensorData sensor_data;
  };
};

static_assert(std::is_trivially_copyable_v<Event>, "The RTOS queue copies events by value");

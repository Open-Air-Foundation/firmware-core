#include "sensor_producer.h"

#include "events.h"

namespace oneopenair {

bool SensorProducer::request_measurement() {
  constexpr int PLACEHOLDER_CO2_PPM = 500;
  Event event{EventType::SensorDataReady, {}};
  event.measures.co2.co2 = PLACEHOLDER_CO2_PPM;
  return RTOS::queue_send(_events, &event);
}

} // namespace oneopenair

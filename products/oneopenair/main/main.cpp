#include "ag_log.h"
#include "board/one_indoor.h"
#include "events.h"
#include "orchestrator.h"
#include "sensor_producer.h"

namespace {

constexpr char TAG[] = "OneOpenAir";
constexpr uint32_t EVENT_QUEUE_DEPTH = 1; // One outstanding startup measurement.

class DiagnosticConsumer final : public oneopenair::MeasurementConsumer {
public:
  void consume(const MeasuresBasic &measures) override {
    AG_LOGI(TAG, "Placeholder CO2 sample: %d ppm", measures.co2.co2);
  }
};

} // namespace

extern "C" void app_main() {
  AG_LOGI(TAG, "Starting %s", oneopenair::one_indoor::MODEL_NAME);
  const auto events = RTOS::queue_create(EVENT_QUEUE_DEPTH, sizeof(oneopenair::Event));
  if (!events) {
    AG_LOGE(TAG, "Failed to create event queue");
    return;
  }

  oneopenair::SensorProducer producer(events);
  DiagnosticConsumer consumer;
  oneopenair::Orchestrator orchestrator(events, producer, consumer);
  if (!orchestrator.start()) {
    AG_LOGE(TAG, "Failed to queue startup measurement");
    RTOS::queue_delete(events);
    return;
  }

  for (;;) {
    orchestrator.process_next_event(UINT32_MAX);
  }
}

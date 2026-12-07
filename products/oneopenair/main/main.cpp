#include "ag_log.h"
#include "board/board.h"
#include "diagnostic_consumer.h"
#include "events.h"
#include "orchestrator.h"
#include "sensor_producer.h"

namespace {

constexpr char TAG[] = "OneOpenAir";
constexpr uint32_t EVENT_QUEUE_DEPTH = 10; // Two batches when all five sensors are due together.

} // namespace

extern "C" void app_main() {
  static Board board;
  board.init();

  const auto events = RTOS::queue_create(EVENT_QUEUE_DEPTH, sizeof(Event));
  if (!events) {
    AG_LOGE(TAG, "Failed to create event queue");
    return;
  }

  SensorProducer sensor_producer(events, board.sensors());
  DiagnosticConsumer consumer;
  Orchestrator::Services services{sensor_producer, consumer, board.led_service(),
                                  board.watchdog_timer()};
  Orchestrator orchestrator(events, services);
  if (!orchestrator.start()) {
    AG_LOGE(TAG, "Failed to start sensor producer task");
  }
  orchestrator.run();
}

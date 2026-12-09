/**
 * AirGradient OneOpenAir — Application entry point
 *
 * Connects the board services and sensor event queue to the orchestrator.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ag_log.h"
#include "board/ooa_board.h"
#include "ooa_events.h"
#include "ooa_settings.h"
#include "ooa_orchestrator.h"
#include "sensor/ooa_sensor_producer.h"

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

  static Settings settings(board.settings_store());
  if (settings.load() == ConfigStoreResult::ERROR) {
    AG_LOGW(TAG, "Using defaults for unreadable settings");
  }

  static SensorProducer sensor_producer(events, board.sensors());
  Orchestrator::Services services{sensor_producer, board.touch_service(), board.led_service(),
                                  board.display_service(), board.watchdog_timer()};
  static Orchestrator orchestrator(events, services, settings);
  orchestrator.set_device_info(board.device_info());
  if (!orchestrator.start()) {
    AG_LOGE(TAG, "Failed to start sensor producer task");
  }
  orchestrator.run();
}

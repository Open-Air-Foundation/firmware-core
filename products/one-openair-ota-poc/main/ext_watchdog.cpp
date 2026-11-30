/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ext_watchdog.h"

#include "airgradient_watchdog.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "native_gpio.h"

#include "poc_config.h"

static constexpr const char *TAG = "poc_wdg";

namespace {

constexpr uint32_t kLogIntervalMs = 60000;

void feed_task(void *) {
  uint32_t since_log_ms = 0;
  while (true) {
    vTaskDelay(pdMS_TO_TICKS(poc::kExtWatchdogFeedIntervalMs));
    watchdog::feed(gpio::native::hal, poc::kExtWatchdogGpio);
    since_log_ms += poc::kExtWatchdogFeedIntervalMs;
    if (since_log_ms >= kLogIntervalMs) {
      since_log_ms = 0;
      ESP_LOGI(TAG, "external watchdog fed");
    }
  }
}

} // namespace

void ext_watchdog_start() {
  if (!watchdog::init(gpio::native::hal, poc::kExtWatchdogGpio)) {
    ESP_LOGE(TAG, "external watchdog GPIO%d init failed", poc::kExtWatchdogGpio);
    return;
  }
  watchdog::feed(gpio::native::hal, poc::kExtWatchdogGpio);
  xTaskCreate(feed_task, "ext_wdg", 2048, nullptr, 5, nullptr);
  ESP_LOGI(TAG, "external watchdog fed (GPIO%d)", poc::kExtWatchdogGpio);
}

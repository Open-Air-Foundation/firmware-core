/**
 * AirGradient OneOpenAir — LED service
 *
 * Accepts indication requests for the LED worker.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_LED_SERVICE_H
#define OOA_LED_SERVICE_H

#include "ooa_led_hal.h"
#include "rtos.h"

enum class LedIndication : uint32_t { WifiConnected };

class LedService {
public:
  LedService() = default;
  ~LedService();
  LedService(const LedService &) = delete;
  LedService &operator=(const LedService &) = delete;

  // Called once before start if a bar is fitted. The board owns the bar.
  bool init(LedBar &bar);
  bool start();
  // The worker shows the latest pending indication. Ignored when the worker is unavailable.
  void show(LedIndication indication);

private:
#ifdef TEST_HOST
  friend class LedServiceTestAccess;
#endif
  static void task_entry(void *arg);
  void process_next_indication();

  LedBar *_bar = nullptr;
  RtosTaskHandle _task = nullptr;
};

#endif // OOA_LED_SERVICE_H

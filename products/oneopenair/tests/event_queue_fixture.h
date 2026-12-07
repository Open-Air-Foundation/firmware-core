#pragma once

#include "events.h"
#include "rtos.h"

class ClockedRtos : public FreeRTOS {
public:
  uint64_t now_ms = 0;
  uint32_t last_timeout_ms = 0;

  uint64_t get_time_ms_impl() override { return now_ms; }
  bool queue_receive_impl(RtosQueueHandle queue, void *item, uint32_t timeout_ms) override {
    last_timeout_ms = timeout_ms;
    const bool received = FreeRTOS::queue_receive_impl(queue, item, timeout_ms);
    if (!received && timeout_ms != UINT32_MAX) {
      now_ms += timeout_ms;
    }
    return received;
  }
};

struct EventQueueFixture {
  ClockedRtos rtos;
  RtosQueueHandle events;

  EventQueueFixture() {
    RTOS::set_instance(&rtos);
    events = RTOS::queue_create(1, sizeof(Event));
  }

  ~EventQueueFixture() {
    RTOS::queue_delete(events);
    RTOS::set_instance(nullptr);
  }
};

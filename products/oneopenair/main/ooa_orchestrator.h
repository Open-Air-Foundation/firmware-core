/**
 * AirGradient OneOpenAir — Orchestrator interface
 *
 * Declares the event loop and the services it coordinates.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef OOA_ORCHESTRATOR_H
#define OOA_ORCHESTRATOR_H

#include "rtos.h"
#include "ui/ooa_ui_manager.h"

struct SensorData;
class Settings;

class DisplayService;
class LedService;
class PeriodicTimer;
class SensorProducer;
class TouchService;

class Orchestrator {
public:
  struct Services {
    SensorProducer &sensor_producer;
    TouchService &touch_service;
    LedService &led_service;
    DisplayService &display_service;
    PeriodicTimer &watchdog;
  };

  // The services and settings must outlive the orchestrator.
  Orchestrator(RtosQueueHandle events, Services services, const Settings &settings);
  Orchestrator(const Orchestrator &) = delete;
  Orchestrator &operator=(const Orchestrator &) = delete;

  // Shown on the System view.
  void set_device_info(const DeviceInfo &device) { _ui_manager.set_device_info(device); }
  bool start();
  [[noreturn]] void run();
  bool process_next_event();

private:
  void record_sensor_reading(const SensorData &reading);
  void handle_sensor_data(const SensorData &data);
  void handle_touch(const TouchEvent &touch);
  void update_display(ui_model::Redraw redraw = ui_model::Redraw::None);

  Measures _readings{};
  UIManager _ui_manager;
  RtosQueueHandle _events;
  Services _svc;
  const Settings &_settings;
};

#endif // OOA_ORCHESTRATOR_H

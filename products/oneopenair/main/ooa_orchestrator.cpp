/**
 * AirGradient OneOpenAir — Event loop
 *
 * Dispatches sensor events and services the watchdog deadline.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_orchestrator.h"

#include "ag_log.h"
#include "display/ooa_display_service.h"
#include "ooa_events.h"
#include "ooa_settings.h"
#include "led/ooa_led_service.h"
#include "periodic_timer.h"
#include "sensor/ooa_sensor_producer.h"
#include "touch/ooa_touch_service.h"

namespace {
constexpr char TAG[] = "Orchestrator";
constexpr char SENSOR_LOG_TAG[] = "OneOpenAir";

} // namespace

Orchestrator::Orchestrator(RtosQueueHandle events, Services services, const Settings &settings)
    : _events(events), _svc(services), _settings(settings) {}

void Orchestrator::record_sensor_reading(const SensorData &reading) {
  switch (reading.type) {
  case SensorType::CO2:
    _readings.co2 = reading.co2;
    AG_LOGI(SENSOR_LOG_TAG, "CO2: %d ppm", reading.co2.co2);
    break;
  case SensorType::PM:
    _readings.pm_a = reading.pm;
    AG_LOGI(SENSOR_LOG_TAG, "PM1 / PM2.5 / PM10: %.1f / %.1f / %.1f ug/m3", reading.pm.pm_01,
            reading.pm.pm_25, reading.pm.pm_10);
    break;
  case SensorType::Gas:
    _readings.tvoc_nox = reading.gas;
    AG_LOGI(SENSOR_LOG_TAG, "Gas raw VOC / NOx: %d / %d, VOC / NOx indices: %d / %d",
            reading.gas.tvoc_raw, reading.gas.nox_raw, reading.gas.tvoc_index,
            reading.gas.nox_index);
    break;
  case SensorType::TempHum:
    _readings.temp_hum_a = reading.temp_hum;
    AG_LOGI(SENSOR_LOG_TAG, "Temperature: %.2f C, humidity: %.2f %%", reading.temp_hum.temperature,
            reading.temp_hum.humidity);
    break;
  case SensorType::Pressure:
    _readings.pressure = reading.pressure;
    AG_LOGI(SENSOR_LOG_TAG, "Pressure: %.2f hPa", reading.pressure.pressure);
    break;
  }
}

void Orchestrator::update_display(ui_model::Redraw redraw) {
  _svc.display_service.update(_ui_manager.build_update(_readings, RTOS::get_time_ms(), redraw));
}

bool Orchestrator::start() {
  _svc.display_service.set_frontlight_brightness(_settings.data().display_brightness);

  if (!_svc.display_service.start()) {
    AG_LOGW(TAG, "Failed to start display service task");
  } else {
    update_display();
  }
  if (!_svc.led_service.start()) {
    AG_LOGW(TAG, "Failed to start LED service task");
  }
  if (!_svc.touch_service.start(_events)) {
    AG_LOGW(TAG, "Failed to start touch service");
  }
  return _svc.sensor_producer.start();
}

void Orchestrator::run() {
  for (;;) {
    process_next_event();
  }
}

void Orchestrator::handle_sensor_data(const SensorData &data) {
  record_sensor_reading(data);
  _ui_manager.add_sample(data, RTOS::get_time_ms());
  update_display();
  _svc.led_service.show(LedIndication::WifiConnected);
}

void Orchestrator::set_device_info(const DeviceInfo &device) {
  _ui_manager.set_device_info(device);
}

void Orchestrator::handle_touch(const TouchEvent &touch) {
  AG_LOGI(TAG, "Touch %s %s", touch_pad_name(touch.pad), touch_action_name(touch.action));
  const ui_model::Result result = _ui_manager.handle_touch(touch);
  if (result.redraw != ui_model::Redraw::None) {
    update_display(result.redraw);
  }
}

bool Orchestrator::process_next_event() {
  const uint32_t timeout_ms = _svc.watchdog.remaining_ms(RTOS::get_time_ms());
  Event event{};
  const bool received = RTOS::queue_receive(_events, &event, timeout_ms);
  if (received) {
    switch (event.type) {
    case EventType::SensorDataReady:
      handle_sensor_data(event.sensor_data);
      break;
    case EventType::TouchChanged:
      handle_touch(event.touch);
      break;
    }
  }
  _svc.watchdog.run_if_due(RTOS::get_time_ms());
  return received;
}

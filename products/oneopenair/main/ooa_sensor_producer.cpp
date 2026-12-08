/**
 * AirGradient OneOpenAir — Sensor sampling
 *
 * Schedules each sensor independently and publishes its readings to the event queue.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_sensor_producer.h"

#include <algorithm>

#include "ag_log.h"
#include "ooa_events.h"
#include "services/sensor_manager.h"

namespace {
constexpr char TAG[] = "SensorProducer";
constexpr uint32_t TASK_STACK_BYTES = 4096;
constexpr uint32_t TASK_PRIORITY = 5;
constexpr uint32_t MIN_TASK_WAIT_MS = 10; // One tick with the product's 100 Hz scheduler.
constexpr uint32_t CO2_INTERVAL_MS = 4000;
constexpr uint32_t PM_INTERVAL_MS = 2000;
constexpr uint32_t TEMP_HUM_INTERVAL_MS = 6000;
constexpr uint32_t PRESSURE_INTERVAL_MS = 6000;

} // namespace

SensorProducer::SensorProducer(RtosQueueHandle events, const Sensors &sensors)
    : _events(events), _sensors(sensors), _co2_timer([this] { sample_co2(); }),
      _pm_timer([this] { sample_pm(); }), _temp_hum_timer([this] { sample_temp_hum(); }),
      _pressure_timer([this] { sample_pressure(); }) {
  if (sensors.tvoc_nox) {
    _gas.emplace(*sensors.tvoc_nox);
  }
}

bool SensorProducer::start() {
  return RTOS::task_create(task_entry, "sensor_producer", TASK_STACK_BYTES, this, TASK_PRIORITY,
                           nullptr);
}

void SensorProducer::task_entry(void *arg) { static_cast<SensorProducer *>(arg)->run(); }

void SensorProducer::run() {
  if (_gas && !_gas->start()) {
    AG_LOGW(TAG, "Failed to start gas sampler");
    _gas.reset();
  }
  begin_sampling();
  for (;;) {
    process_next_sample();
  }
}

void SensorProducer::begin_sampling() {
  const auto now = RTOS::get_time_ms();
  if (_sensors.co2) {
    (void)_co2_timer.start(CO2_INTERVAL_MS, now);
  }
  if (_sensors.pms_a) {
    (void)_pm_timer.start(PM_INTERVAL_MS, now);
  }
  if (_sensors.temp_hum) {
    (void)_temp_hum_timer.start(TEMP_HUM_INTERVAL_MS, now);
  }
  if (_sensors.pressure) {
    (void)_pressure_timer.start(PRESSURE_INTERVAL_MS, now);
  }
}

void SensorProducer::process_next_sample() {
  const auto wait_ms = std::max(MIN_TASK_WAIT_MS, sample_due());
  if (_gas) {
    GasSample sample{};
    if (_gas->receive(sample, wait_ms)) {
      publish({.type = SensorType::Gas, .gas = sample.data});
    }
  } else {
    RTOS::task_notify_take(wait_ms);
  }
}

uint32_t SensorProducer::sample_due() {
  // A bus read may block. Refresh the clock before checking each subsequent timer.
  for (auto *timer : {&_temp_hum_timer, &_co2_timer, &_pm_timer, &_pressure_timer}) {
    timer->run_if_due(RTOS::get_time_ms());
  }
  const auto now = RTOS::get_time_ms();
  return std::min({_temp_hum_timer.remaining_ms(now), _co2_timer.remaining_ms(now),
                   _pm_timer.remaining_ms(now), _pressure_timer.remaining_ms(now)});
}

void SensorProducer::sample_co2() {
  CO2Data data{};
  if (!_sensors.co2->read(data)) {
    data = {};
  }
  publish({.type = SensorType::CO2, .co2 = data});
}

void SensorProducer::sample_pm() {
  PMData data{};
  if (!_sensors.pms_a->read(data)) {
    data = {};
  }
  publish({.type = SensorType::PM, .pm = data});
}

void SensorProducer::sample_temp_hum() {
  TempHumData data{};
  if (!_sensors.temp_hum->read(data)) {
    data = {};
  } else if (_gas && data.is_valid()) {
    _gas->set_compensation(data);
  }
  publish({.type = SensorType::TempHum, .temp_hum = data});
}

void SensorProducer::sample_pressure() {
  PressureData data{};
  if (!_sensors.pressure->read(data)) {
    data = {};
  }
  publish({.type = SensorType::Pressure, .pressure = data});
}

void SensorProducer::publish(const SensorData &reading) {
  const Event event{.type = EventType::SensorDataReady, .sensor_data = reading};
  if (!RTOS::queue_send(_events, &event)) {
    AG_LOGW(TAG, "Event queue full, dropped sensor reading");
  }
}

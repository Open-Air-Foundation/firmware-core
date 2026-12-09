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
#include <cmath>

#include "ag_log.h"
#include "ooa_events.h"
#include "services/sensor_manager.h"

namespace {
constexpr char TAG[] = "SensorProducer";
constexpr uint32_t TASK_STACK_BYTES = 4096;
constexpr uint32_t TASK_PRIORITY = 5;
constexpr uint32_t MIN_TASK_WAIT_MS = 10; // One tick with the product's 100 Hz scheduler.

} // namespace

SensorProducer::SensorProducer(RtosQueueHandle events, const Sensors &sensors)
    : _events(events), _sensors(sensors), _gas_timer([this] { sample_gas(); }),
      _co2_timer([this] { sample_co2(); }), _pm_timer([this] { sample_pm(); }),
      _temp_hum_timer([this] { sample_temp_hum(); }),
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
  if (_gas) {
    (void)_gas_timer.start(GasSampler::SAMPLE_INTERVAL_MS, now);
  }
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
  RTOS::task_notify_take(std::max(MIN_TASK_WAIT_MS, sample_due()));
}

uint32_t SensorProducer::sample_due() {
  // A bus read may block. Check each subsequent sensor against a fresh clock.
  for (auto *timer : {&_temp_hum_timer, &_co2_timer, &_pm_timer, &_pressure_timer, &_gas_timer}) {
    timer->run_if_due(RTOS::get_time_ms());
  }
  const auto now = RTOS::get_time_ms();
  return std::min({_temp_hum_timer.remaining_ms(now), _co2_timer.remaining_ms(now),
                   _pm_timer.remaining_ms(now), _pressure_timer.remaining_ms(now),
                   _gas_timer.remaining_ms(now)});
}

void SensorProducer::sample_co2() {
  const auto sampled_at_ms = RTOS::get_time_ms();
  CO2Data data{};
  if (!_sensors.co2->read(data)) {
    data = {};
  }
  _co2.add(sampled_at_ms, data.co2, data.is_valid());
  const auto now = RTOS::get_time_ms();
  const CO2Data averaged_co2{.co2 = static_cast<int>(std::round(_co2.average(now)))};
  publish({.type = SensorType::CO2, .co2 = averaged_co2});
}

void SensorProducer::sample_pm() {
  const auto sampled_at_ms = RTOS::get_time_ms();
  PMData data{};
  if (!_sensors.pms_a->read(data)) {
    data = {};
  }
  _pm_01.add(sampled_at_ms, data.pm_01, data.is_pm_01_valid());
  _pm_25.add(sampled_at_ms, data.pm_25, data.is_pm_25_valid());
  _pm_10.add(sampled_at_ms, data.pm_10, data.is_pm_10_valid());
  _pm_01_sp.add(sampled_at_ms, data.pm_01_sp, data.is_pm_01_sp_valid());
  _pm_25_sp.add(sampled_at_ms, data.pm_25_sp, data.is_pm_25_sp_valid());
  _pm_10_sp.add(sampled_at_ms, data.pm_10_sp, data.is_pm_10_sp_valid());
  _pm_03_pc.add(sampled_at_ms, data.pm_03_pc, data.is_pm_03_pc_valid());
  _pm_05_pc.add(sampled_at_ms, data.pm_05_pc, data.is_pm_05_pc_valid());
  _pm_01_pc.add(sampled_at_ms, data.pm_01_pc, data.is_pm_01_pc_valid());
  _pm_25_pc.add(sampled_at_ms, data.pm_25_pc, data.is_pm_25_pc_valid());
  _pm_5_pc.add(sampled_at_ms, data.pm_5_pc, data.is_pm_5_pc_valid());
  _pm_10_pc.add(sampled_at_ms, data.pm_10_pc, data.is_pm_10_pc_valid());
  const auto now = RTOS::get_time_ms();
  const PMData averaged_pm{
      .pm_01 = _pm_01.average(now),
      .pm_25 = _pm_25.average(now),
      .pm_10 = _pm_10.average(now),
      .pm_01_sp = _pm_01_sp.average(now),
      .pm_25_sp = _pm_25_sp.average(now),
      .pm_10_sp = _pm_10_sp.average(now),
      .pm_03_pc = _pm_03_pc.average(now),
      .pm_05_pc = _pm_05_pc.average(now),
      .pm_01_pc = _pm_01_pc.average(now),
      .pm_25_pc = _pm_25_pc.average(now),
      .pm_5_pc = _pm_5_pc.average(now),
      .pm_10_pc = _pm_10_pc.average(now),
  };
  publish({.type = SensorType::PM, .pm = averaged_pm});
}

void SensorProducer::sample_temp_hum() {
  const auto sampled_at_ms = RTOS::get_time_ms();
  TempHumData data{};
  if (!_sensors.temp_hum->read(data)) {
    data = {};
  } else if (_gas && data.is_valid()) {
    _gas->set_compensation(data);
  }
  _temperature.add(sampled_at_ms, data.temperature, data.is_temp_valid());
  _humidity.add(sampled_at_ms, data.humidity, data.is_hum_valid());
  const auto now = RTOS::get_time_ms();
  const TempHumData averaged_temp_hum{
      .temperature = _temperature.average(now),
      .humidity = _humidity.average(now),
  };
  publish({.type = SensorType::TempHum, .temp_hum = averaged_temp_hum});
}

void SensorProducer::sample_pressure() {
  const auto sampled_at_ms = RTOS::get_time_ms();
  PressureData data{};
  if (!_sensors.pressure->read(data)) {
    data = {};
  }
  _pressure.add(sampled_at_ms, data.pressure, data.is_pressure_valid());
  _altitude.add(sampled_at_ms, data.altitude, data.is_altitude_valid());
  const auto now = RTOS::get_time_ms();
  const PressureData averaged_pressure{
      .pressure = _pressure.average(now),
      .altitude = _altitude.average(now),
  };
  publish({.type = SensorType::Pressure, .pressure = averaged_pressure});
}

void SensorProducer::sample_gas() {
  GasSample sample{};
  while (_gas->receive(sample, 0)) {
    _gas_started_sampling = true;
    _tvoc_index.add(sample.sampled_at_ms, sample.data.tvoc_index,
                    sample.data.is_tvoc_index_valid());
    _tvoc_raw.add(sample.sampled_at_ms, sample.data.tvoc_raw, sample.data.is_tvoc_raw_valid());
    _nox_index.add(sample.sampled_at_ms, sample.data.nox_index, sample.data.is_nox_index_valid());
    _nox_raw.add(sample.sampled_at_ms, sample.data.nox_raw, sample.data.is_nox_raw_valid());
  }
  if (!_gas_started_sampling) {
    return;
  }
  const auto now = RTOS::get_time_ms();
  const TVOCNOxData averaged_gas{
      .tvoc_index = static_cast<int>(std::round(_tvoc_index.average(now))),
      .tvoc_raw = static_cast<int>(std::round(_tvoc_raw.average(now))),
      .nox_index = static_cast<int>(std::round(_nox_index.average(now))),
      .nox_raw = static_cast<int>(std::round(_nox_raw.average(now))),
  };
  publish({.type = SensorType::Gas, .gas = averaged_gas});
}

void SensorProducer::publish(const SensorData &reading) {
  const Event event{.type = EventType::SensorDataReady, .sensor_data = reading};
  if (!RTOS::queue_send(_events, &event)) {
    AG_LOGW(TAG, "Event queue full, dropped sensor reading");
  }
}

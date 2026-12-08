/**
 * AirGradient OneOpenAir — SGP41 acquisition
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */
#include "ooa_gas_sampler.h"

#include <algorithm>

#include "ag_log.h"

namespace {
constexpr char TAG[] = "GasSampler";
constexpr uint32_t CONDITIONING_MS = 10000;
constexpr uint32_t SAMPLE_INTERVAL_MS = 1000;
constexpr uint32_t QUEUE_DEPTH = 6; // Buffer up to six unread gas samples.
constexpr uint32_t TASK_STACK_BYTES = 4096;
constexpr uint32_t TASK_PRIORITY = 6; // Above the general sensor producer.
constexpr uint32_t MIN_WAIT_MS = 10;  // One scheduler tick.
} // namespace

GasSampler::GasSampler(TVOCNOxSensor &sensor) : _sensor(sensor) {}

GasSampler::~GasSampler() { release_resources(); }

bool GasSampler::start() {
  if (_samples) {
    return true;
  }

  _samples = RTOS::queue_create(QUEUE_DEPTH, sizeof(GasSample));
  if (!_samples) {
    return false;
  }

  if (!_ambient_mutex.emplace().is_valid()) {
    release_resources();
    return false;
  }

  if (!RTOS::task_create(task_entry, "gas_sampler", TASK_STACK_BYTES, this, TASK_PRIORITY,
                         nullptr)) {
    release_resources();
    return false;
  }
  return true;
}

void GasSampler::release_resources() {
  RTOS::queue_delete(_samples);
  _samples = nullptr;
  _ambient_mutex.reset();
}

void GasSampler::task_entry(void *arg) {
  auto &sampler = *static_cast<GasSampler *>(arg);
  if (!sampler.begin_sampling()) {
    AG_LOGW(TAG, "Gas sampler initialization failed");
    RTOS::task_delete(nullptr);
    return;
  }
  for (;;) {
    RTOS::delay_ms(std::max(MIN_WAIT_MS, sampler.sample_due()));
  }
}

bool GasSampler::begin_sampling() {
  if (!_samples || !_gas_index.configure(SAMPLE_INTERVAL_MS) || !_sensor.start_conditioning()) {
    return false;
  }
  _next_read_ms = RTOS::get_time_ms() + CONDITIONING_MS;
  return true;
}

uint32_t GasSampler::sample_due() {
  const auto now = RTOS::get_time_ms();
  if (now < _next_read_ms) {
    return static_cast<uint32_t>(_next_read_ms - now);
  }

  _ambient_mutex->lock();
  const auto ambient = _ambient;
  _ambient_mutex->unlock();
  if (ambient.is_valid()) {
    _sensor.set_compensation(ambient.temperature, ambient.humidity);
  }

  const auto sampled_at_ms = RTOS::get_time_ms();
  TVOCNOxData raw{};
  const auto data = _sensor.read(raw) ? _gas_index.process(raw) : TVOCNOxData{};
  const GasSample sample{sampled_at_ms, data};
  if (!RTOS::queue_send(_samples, &sample)) {
    AG_LOGW(TAG, "Gas sample queue full, dropped reading");
  }

  // Stay on the original cadence even when a bus read or scheduling delay spans a deadline.
  const auto end_ms = RTOS::get_time_ms();
  const auto wait_ms = SAMPLE_INTERVAL_MS - (end_ms - _next_read_ms) % SAMPLE_INTERVAL_MS;
  _next_read_ms = end_ms + wait_ms;
  return static_cast<uint32_t>(wait_ms);
}

void GasSampler::set_compensation(const TempHumData &ambient) {
  if (!_ambient_mutex) {
    return;
  }
  _ambient_mutex->lock();
  _ambient = ambient;
  _ambient_mutex->unlock();
}

bool GasSampler::receive(GasSample &sample, uint32_t timeout_ms) {
  return _samples && RTOS::queue_receive(_samples, &sample, timeout_ms);
}

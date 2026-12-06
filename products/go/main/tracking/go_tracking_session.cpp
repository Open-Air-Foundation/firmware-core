#include "go_tracking_session.h"

#include "ag_log.h"
#include "common.h"
#include "go_storage.h"
#include "go_type_helpers.hpp"
#include "rtos.h"

#include <cinttypes>
#include <ctime>

namespace {
constexpr const char *TAG = "TrackingSession";

uint32_t now_s() { return tracking_seconds_from_ms(RTOS::get_retained_time_ms()); }

/// Random 5-digit ID with bounded collision retry. Returns 0 on exhaustion.
uint32_t generate_tracking_session_id(StorageService &storage) {
  static constexpr uint8_t SESSION_ID_LENGTH = 5;
  static constexpr int SESSION_ID_MAX_RETRIES = 5;

  // Probe existing route files before opening a new session.
  for (int i = 0; i < SESSION_ID_MAX_RETRIES; ++i) {
    const uint32_t id = generate_random_number(SESSION_ID_LENGTH);
    if (!storage.route_file_exists(id)) {
      AG_LOGI(TAG, "generate_session_id: %" PRIu32 " (try %d)", id, i + 1);
      return id;
    }
    AG_LOGW(TAG, "generate_session_id: collision on %" PRIu32 " (try %d)", id, i + 1);
  }
  AG_LOGE(TAG, "generate_session_id: exhausted %d retries", SESSION_ID_MAX_RETRIES);
  return 0;
}

} // namespace

bool TrackingSession::active() const { return tracking_session_active(_state); }

bool TrackingSession::start(uint16_t duration_minutes) {
  if (active() || duration_minutes > TRACKING_DURATION_MAX_MINUTES) {
    return false;
  }
  const uint32_t id = generate_tracking_session_id(_storage);
  if (id == 0 || !_storage.create_route(id)) {
    AG_LOGE(TAG, "begin_tracking_session: failed to open route (session=%" PRIu32 ")", id);
    return false;
  }
  _id = id;
  _state = TrackingState::Recording;
  (void)set_duration(duration_minutes);
  if (!tracking_timing_start(_timing, now_s())) {
    _timing = {};
  }
  return true;
}

bool TrackingSession::pause() {
  if (_state != TrackingState::Recording) {
    return _state == TrackingState::Paused;
  }
  AG_LOGI(TAG, "pause_tracking: session %" PRIu32, _id);
  if (!tracking_timing_pause(_timing, now_s())) {
    _timing.recording_accumulated_s = TRACKING_TIME_INVALID_S;
    _timing.recording_started_s = TRACKING_TIME_INVALID_S;
  }
  _state = TrackingState::Paused;
  return _storage.end_route();
}

bool TrackingSession::resume() {
  if (_state != TrackingState::Paused) {
    return _state == TrackingState::Recording;
  }
  if (!_storage.resume_route(_id)) {
    return false;
  }
  AG_LOGI(TAG, "resume_tracking: session %" PRIu32, _id);
  if (!tracking_timing_resume(_timing, now_s())) {
    _timing.recording_accumulated_s = TRACKING_TIME_INVALID_S;
    _timing.recording_started_s = TRACKING_TIME_INVALID_S;
  }
  _state = TrackingState::Recording;
  return true;
}

void TrackingSession::stop() {
  if (active()) {
    _storage.end_route();
    reset();
  }
}

void TrackingSession::reset() {
  _state = TrackingState::Idle;
  _id = 0;
  _timing = {};
  _stop_ms = 0;
}

bool TrackingSession::set_duration(uint16_t minutes) {
  if (!active() || minutes > TRACKING_DURATION_MAX_MINUTES) {
    return false;
  }
  _stop_ms = minutes == 0 ? 0 : RTOS::get_retained_time_ms() + minutes * TRACKING_MINUTE_MS;
  return true;
}

uint32_t TrackingSession::time_until_expiry_ms() const {
  if (_stop_ms == 0) {
    return UINT32_MAX;
  }
  const uint64_t now = RTOS::get_retained_time_ms();
  return now >= _stop_ms ? 0 : static_cast<uint32_t>(_stop_ms - now);
}

uint32_t TrackingSession::remaining_minutes() const {
  const uint32_t remaining = time_until_expiry_ms();
  return remaining == UINT32_MAX ? TRACKING_TIME_INVALID_S
                                 : (remaining + TRACKING_MINUTE_MS - 1) / TRACKING_MINUTE_MS;
}

void TrackingSession::record(const MeasuresAGo &sensors, const GpsData &gps,
                             float battery_percentage) {
  if (_state != TrackingState::Recording || !_storage.is_route_active()) {
    return;
  }
  RoutePoint point{};
  point.timestamp = time(nullptr);
  point.gps = gps;
  point.sensors = sensors;
  point.battery_percentage = battery_percentage;
  const uint32_t record_s = now_s();
  const uint32_t count_before = _storage.current_route_point_count();
  (void)_storage.append_route_point(point);
  // A complete write advances the count even when the subsequent sync fails.
  if (_storage.current_route_point_count() > count_before &&
      !tracking_timing_record_accepted(_timing, _state, record_s)) {
    _timing.last_record_s = TRACKING_TIME_INVALID_S;
  }
}

TrackingStatusSnapshot TrackingSession::status() const {
  TrackingStatusSnapshot snapshot{};
  const uint32_t now = now_s();
  snapshot.recording_s = tracking_recording_s(_timing, now);
  snapshot.elapsed_s = tracking_elapsed_s(_timing, now);
  snapshot.last_record_age_s = tracking_last_record_age_s(_timing, now);
  snapshot.point_count_known = _storage.try_get_session_point_count(_id, snapshot.point_count);
  return snapshot;
}

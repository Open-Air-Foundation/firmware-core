#pragma once

#include "go_types.h"
#include "tracking/go_tracking_type.h"

class StorageService;
struct GpsData;
struct MeasuresAGo;

struct TrackingStatusSnapshot {
  uint32_t recording_s = TRACKING_TIME_INVALID_S;
  uint32_t elapsed_s = TRACKING_TIME_INVALID_S;
  uint32_t last_record_age_s = TRACKING_TIME_INVALID_S;
  uint32_t point_count = 0; ///< Meaningful only when point_count_known is true
  bool point_count_known = false;
};

/// One Go tracking session, driven synchronously by the orchestrator.
class TrackingSession {
public:
  explicit TrackingSession(StorageService &storage) : _storage(storage) {}

  bool start(uint16_t duration_minutes);
  /// A failed route flush still leaves the session Paused.
  bool pause();
  bool resume();
  void stop();
  /// Clear in-memory state at boot or after data cleanup.
  void reset();

  TrackingState state() const { return _state; }
  uint32_t id() const { return _id; }
  bool active() const;
  TrackingTiming retained_timing() const { return active() ? _timing : TrackingTiming{}; }
  TrackingStatusSnapshot status() const;

  bool set_duration(uint16_t minutes);
  /// UINT32_MAX when the session has no deadline.
  uint32_t time_until_expiry_ms() const;
  bool duration_expired() const { return time_until_expiry_ms() == 0; }
  uint32_t remaining_minutes() const;

  void apply_clock_sync(const ClockSyncSample &sample);
  void record(const MeasuresAGo &sensors, const GpsData &gps, float battery_percentage);

private:
#ifdef TEST_HOST
  friend class OrchestratorTestAccess;
#endif
  void persist_pending_metadata();
  bool timestamp_at(uint64_t monotonic_ms, int64_t &timestamp_s) const;

  StorageService &_storage;
  uint64_t _start_ms = 0;
  int64_t _origin_s = 0; ///< Wall estimate at Start, then corrected session start UTC.
  bool _metadata_ready = false;
  RouteTimeMetadata _time_metadata{};
  enum class CorrectionState { AwaitingSync, PendingWrite, Saved };
  CorrectionState _correction_state = CorrectionState::AwaitingSync;
  TrackingState _state = TrackingState::Idle;
  uint32_t _id = 0;
  TrackingTiming _timing{};
  uint64_t _stop_ms = 0; ///< Retained-clock deadline, zero when disabled.
};

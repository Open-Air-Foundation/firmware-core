/**
 * AirGradient Go — Storage Service
 *
 * Two-tier storage management for the Go product:
 *
 * - Temporary (chart data): PayloadCache with RtcPayloadCacheStorage backend.
 *   Survives deep sleep (RTC memory); lost on power-off. Ring-buffer
 *   semantics — oldest entry is overwritten when the buffer is full.
 *
 * - Persistent (route data): POSIX file I/O on an FATFS filesystem provided
 *   by NandStorage. Survives power-off. One binary file per tracking session;
 *   route files are stored at <mount_path>/routes/route_NNNNN.bin, where
 *   NNNNN is the 5-digit session ID (10000–99999).
 *   Idle measurement logs use numbered files under <mount_path>/measures/.
 *   Routes and measurement logs share one active writer.
 *
 * No independent task — all methods are called synchronously by the
 * orchestrator.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#pragma once

#include "measures_types.h"
#include "nand_storage.h"
#include "rtos.h"
#include "services/payload_cache.h"
#include "gps/gps_types.h"
#include "tracking/go_tracking_type.h"

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <initializer_list>
#include <mutex>
#include <string_view>

// ---------------------------------------------------------------------------
// RoutePoint
// ---------------------------------------------------------------------------

/// A single data point in a route log, combining GPS and sensor data with a
/// timestamp.  Written sequentially to a binary route file — no header, no
/// framing.  Fixed size allows O(1) seeks to the Nth point.
struct RoutePoint {
  time_t timestamp;                 ///< Whole-second timestamp on the session timeline
  GpsData gps;                      ///< GPS position and fix metadata
  MeasuresAGo sensors;              ///< Sensor readings at this point
  float battery_percentage = -1.0f; ///< Battery SOC (0–100 %), -1 = invalid
};

struct MeasurementLogRecord {
  int64_t timestamp = 0; // Zero means UTC is unknown; order is file sequence + index.
  MeasuresAGo sensors{};
  float battery_percentage = -1.0f;
};

struct MeasurementLogInfo {
  uint32_t sequence = 0;
  uint32_t count = 0;
  int64_t first_timestamp = 0;
  int64_t last_timestamp = 0;
};

// ---------------------------------------------------------------------------
// CacheField
// ---------------------------------------------------------------------------

/// Identifies a single measurable field within MeasuresAGo.
/// Used with StorageService::read_cached_field() to retrieve the full
/// history of one field across all cached entries.
enum class CacheField : uint8_t {
  Temperature, ///< TempHumData::temperature (°C)
  Humidity,    ///< TempHumData::humidity (%)
  PM01,        ///< PMData::pm_01 — atmospheric PM1.0 (µg/m³)
  PM25,        ///< PMData::pm_25 — atmospheric PM2.5 (µg/m³)
  PM10,        ///< PMData::pm_10 — atmospheric PM10  (µg/m³)
  CO2,         ///< CO2Data::co2 (ppm, cast to float)
  TvocIndex,   ///< TVOCNOxData::tvoc_index (cast to float)
  NoxIndex,    ///< TVOCNOxData::nox_index  (cast to float)
};

// ---------------------------------------------------------------------------
// StorageService
// ---------------------------------------------------------------------------

#ifdef TEST_HOST
enum class MetadataFailure { None, Write, Flush, Sync, Close, Backup, Rename };

/// Host-test overrides for filesystem capacity, writes, and sync failures.
struct StorageTestSeam {
  bool space_query_ok = true;
  int64_t free_kb = -1; // Negative uses actual filesystem capacity.
  int deleted_logs = 0;
  int64_t reclaimed_kb = 0;
  int write_bytes = -1; // Negative writes a complete record.
  int fflush_count = 0;
  int fsync_count = 0;
  int fflush_return = 0; ///< Non-zero = simulate fflush failure.
  int fsync_return = 0;  ///< Non-zero = simulate fsync failure.
  MetadataFailure metadata_failure = MetadataFailure::None;
};
#endif

class StorageService {
public:
  StorageService(PayloadCache &cache, NandStorage &nand);

  /// Mount NAND and scan for existing route files.  Call once during
  /// initialization.  PayloadCache::restore() should be called separately
  /// before this if RTC data needs to be recovered after deep sleep.
  ///
  /// Returns false if NAND mount fails.  Temporary cache still works
  /// independently of this return value.
  bool init();

  /// True when the NAND filesystem is mounted (after a successful init()).
  bool is_mounted() const;

  /// NAND FATFS mount path (e.g. "/nand"). Valid only when mounted.
  const char *mount_path() const;

  // --- Temporary (chart) operations ---

  /// Push a measurement into the temporary chart cache.
  /// Overwrites the oldest entry when the cache is full.
  void cache_measurement(const MeasuresAGo &m);

  /// Read the full history for one measurement field, oldest-first.
  ///
  /// Iterates all cached entries and extracts the value for @p field from
  /// each.  Invalid readings (per the field's own validator) are written as
  /// the corresponding MeasuresInvalid sentinel so the caller can identify
  /// and skip them during rendering.
  ///
  /// @param field      Which field to extract.
  /// @param out        Caller-owned buffer; must hold at least @p max_count
  ///                   floats.
  /// @param max_count  Capacity of @p out[].
  /// @return           Number of values written
  ///                   (= min(cached_count(), max_count)).
  uint16_t read_cached_field(CacheField field, float *out, uint16_t max_count) const;

  /// Copy all cached entries (oldest first) into a caller-provided buffer.
  ///
  /// @param out        Caller-owned buffer; must hold at least @p max_count
  ///                   entries.
  /// @param max_count  Capacity of @p out[].
  /// @return           Number of entries written
  ///                   (= min(cached_count(), max_count)).
  uint16_t read_cache(MeasuresAGo *out, uint16_t max_count) const;

  /// Copy the newest raw sample, including invalid fields. Returns false if empty.
  bool read_latest_cached_measurement(MeasuresAGo &out) const;

  /// Number of cached measurements currently held in the ring buffer.
  uint16_t cached_count() const;

  /// Backup the cache ring buffer to RTC memory.  Call before deep sleep.
  void backup_cache() const;

  /// Restore the cache ring buffer from RTC memory.  Call after deep sleep
  /// wake, before init().
  void restore_cache();

  /// Clear the in-memory and RTC-backed temporary chart cache.
  void clear_cache();

  // --- Persistent (route) operations ---

  /// Open a fresh route file. Refuses if the file already exists (no
  /// truncating-open), if NAND is unmounted, if the session ID is zero,
  /// or if a writer is already active. On success the empty file is fsync'd
  /// so its directory entry is durable before this returns. On failure no state leaks: ids and
  /// counts stay 0, no half-open handle.
  /// Stale companion/temporary metadata is removed before creating a new file;
  /// cleanup failure refuses creation. Existing routes keep their metadata.
  [[nodiscard]] bool create_route(uint32_t session_id);

  /// Reopen an existing route file in append mode after deep-sleep wake.
  /// Truncates any torn trailing record to the nearest `RoutePoint`
  /// boundary before opening. Same failure post-condition as
  /// `create_route()`.
  [[nodiscard]] bool resume_route(uint32_t session_id);

  /// True if a route file already exists for @p session_id. Used by the
  /// orchestrator's session-ID collision probe. Returns false when NAND
  /// is not mounted.
  bool route_file_exists(uint32_t session_id) const;

  /// Ensure the session has a metadata file. Safe to retry with populated metadata.
  bool ensure_route_metadata(uint32_t session_id);

  struct MetadataField {
    std::string_view key;
    std::string_view value;
  };
  /// Apply distinct key/value edits to an existing route. Keys are 1–32 bytes.
  /// Preserve other lines verbatim. A missing legacy companion starts empty.
  bool update_route_metadata(uint32_t session_id, std::initializer_list<MetadataField> fields);
  /// An empty name clears the route name.
  bool set_route_name(uint32_t session_id, std::string_view name);
  /// Read the stored name into a NUL-terminated buffer. Use out only on success.
  bool read_route_name(uint32_t session_id, char *out, size_t capacity) const;
  bool write_route_time_metadata(uint32_t session_id, const RouteTimeMetadata &metadata);

  /// A missing or invalid d/n pair leaves out unchanged.
  bool read_route_time_metadata(uint32_t session_id, RouteTimeMetadata &out) const;

  /// Append one data point to the current route file.
  /// Without a valid GPS fix, store invalid position/altitude sentinels.
  /// The caller's point and all other fields are preserved.
  /// Returns false if no route is active or the write fails.
  [[nodiscard]] bool append_route_point(const RoutePoint &point);

  /// Finish the current route tracking session.  Flushes and closes the
  /// route file.  Safe to call when no route is active (no-op).
  /// Returns false on final sync/close failure; the file is closed either way.
  bool end_route();

  /// Returns true if a route file is currently open.
  bool is_route_active() const;

  /// Number of points written to the currently open route file.
  /// Returns 0 when no route is active.
  uint32_t current_route_point_count() const;

  // --- Persistent (route) read operations for BLE history export ---

  /// Count the total number of route sessions on NAND.
  /// Scans the routes/ directory and counts matching files.
  /// Returns 0 when NAND is not mounted or no sessions exist.
  uint16_t session_count() const;

  /// List all route session IDs on NAND.  Scans the routes/ directory.
  /// Writes session IDs to out[], sorted ascending.  Returns the number
  /// found (up to max_count).
  uint16_t list_sessions(uint32_t *out, uint16_t max_count) const;

  /// Get the number of route points in a session file.
  /// Returns 0 if the session does not exist or the file is empty.
  uint32_t get_session_point_count(uint32_t session_id) const;

  /// Query the point count on demand, including buffered complete writes
  /// for the matching open session; otherwise use file size / sizeof(RoutePoint).
  /// Returns true even for an empty file (count = 0). Returns false when
  /// unmounted or stat fails, leaving count unchanged.
  /// Does not flush, sync, reopen, scan, or write files.
  bool try_get_session_point_count(uint32_t session_id, uint32_t &count) const;

  /// Read route points from a session file.
  /// Reads up to count points from offset, correcting provisional timestamps
  /// in the returned copies when the session has usable timing metadata.
  /// Returns the number of points actually read.
  uint16_t read_route_points(uint32_t session_id, uint32_t offset, RoutePoint *out,
                             uint16_t count) const;

  /// Get the timestamp of the first route point in a session.
  /// Returns 0 if the session is empty or does not exist.
  time_t get_session_start_time(uint32_t session_id) const;

  /// Delete a route and its companion/temporary metadata by session ID.
  /// Returns false if NAND is not mounted, the file does not exist,
  /// or companion cleanup or route unlink fails.
  bool delete_route(uint32_t session_id);

  /// Delete all persisted route files from NAND.
  /// Returns true when all route data is removed or no route directory exists.
  bool clear_routes();

  /// Session ID of the currently open route file, or 0 if no route is active.
  uint32_t current_route_session_id() const;

  /// Total mounted NAND filesystem capacity in kilobytes.
  /// Returns 0 when NAND is not mounted or filesystem stats are unavailable.
  uint32_t total_capacity_kb() const;

  /// Used NAND filesystem space in kilobytes.
  /// Returns 0 when NAND is not mounted or filesystem stats are unavailable.
  uint32_t used_kb() const;

  // --- Persistent (measurement log) operations ---

  /// Reclaim old logs when free filesystem space is at or below this many KB.
  static constexpr uint32_t STORAGE_RESERVE_KB = 5;
  /// Maximum complete records per measurement log file.
  static constexpr uint32_t LOG_RECORD_LIMIT = 1024;

  /// Flush and close the measurement log, then clear its retained sequence.
  /// The next append creates a new file. Returns false on sync/close failure;
  /// the handle is released and sequence cleared even on failure.
  /// Leaves an active route writer untouched.
  bool finish_measurements();

  /// Append one raw measurement, reopening or creating a log as needed.
  /// Rotates at LOG_RECORD_LIMIT or low space and reclaims oldest eligible logs.
  /// Syncs the first post-open append, then on appends when the sync interval
  /// has elapsed. Returns false if a route is active or storage work fails.
  /// A sync failure may occur after the record has already been written.
  bool append_measurement(const MeasurementLogRecord &record);

  /// Flush buffered measurement records to NAND without closing the file.
  /// Returns false on flush/sync failure. Returns true without touching the
  /// writer when no measurement log is open, including when a route is active.
  bool sync_measurements();

  /// Flush and close the measurement log, retaining its sequence for resume.
  /// Returns false on sync/close failure; the handle is released either way.
  /// Safe to call without an open measurement log; leaves routes untouched.
  bool close_measurements();

  /// Sequence selected for measurement appends, retained while the file is closed.
  /// Returns 0 when the next append should create a new log.
  uint32_t current_measurement_log() const { return _log_sequence; }

  /// Reopen a log for append, removing any incomplete trailing record.
  /// Missing or invalid files clear the selected sequence and return true so
  /// the next append can create a new log. I/O failures return false and retain
  /// the requested sequence for retry. Refuses while a route is active or a
  /// different measurement log is open.
  bool resume_measurements(uint32_t sequence);

  /// Find the readable log with the lowest sequence greater than @p after.
  /// Pass 0 to start listing. Scans filenames without allocating a full list.
  /// Returns false if no readable log is found or the directory is unavailable.
  /// The output is valid only on success.
  bool next_measurement_log(uint32_t after, MeasurementLogInfo &out) const;

  /// Read a log's complete-record count and first/last timestamps from its file.
  /// Does not flush an active writer; buffered appends may not be included.
  /// Returns false if unmounted or the file cannot be read or validated.
  /// The output is valid only on success.
  bool measurement_log_info(uint32_t sequence, MeasurementLogInfo &out) const;

  /// Read one raw measurement by zero-based record index.
  /// Returns false if unmounted, the file header is invalid, or the requested
  /// record cannot be read. The output is valid only on success.
  bool read_measurement(uint32_t sequence, uint32_t index, MeasurementLogRecord &out) const;

  /// Protect a log from deletion and capture its metadata for a download.
  /// Syncs the requested file if it is the active measurement writer. Later
  /// appends remain allowed and do not change the returned snapshot count.
  /// Returns false if a log is already protected or sync/metadata reading fails.
  /// Call release_measurement_log() when the download ends.
  bool protect_measurement_log(uint32_t sequence, MeasurementLogInfo &snapshot);

  /// Release download protection without closing or deleting any file.
  /// Safe to call when no log is protected.
  void release_measurement_log() { _protected_log = 0; }

  /// Delete one measurement log. Refuses the selected append sequence, even
  /// while closed, and any log protected for download.
  /// Returns false if unmounted, the sequence is zero, or deletion fails.
  bool delete_measurement_log(uint32_t sequence);

  /// Close the measurement writer and delete all measurement log files.
  /// Preserves the sequence counter, tracking routes, and chart cache.
  /// Returns true if no log directory exists; false if a download protects a
  /// log, NAND is unmounted, or closing/deleting files fails.
  bool clear_measurements();

#ifdef TEST_HOST
  /// Install (or clear, with nullptr) a test seam. Caller-owned.
  void set_test_seam(StorageTestSeam *seam) { _test_seam = seam; }
#endif

private:
  PayloadCache &_cache;
  NandStorage &_nand;
#ifdef TEST_HOST
  // The host RtosMutex is a no-op. Use a native mutex for concurrent storage calls.
  using MetadataMutex = std::mutex;
#else
  using MetadataMutex = RtosMutex;
#endif
  mutable MetadataMutex _metadata_mutex;
  std::unique_lock<MetadataMutex> lock_route_metadata() const;

  // One active writer. A nonzero session ID identifies a route; zero identifies a log.
  FILE *_write_file = nullptr;
  uint32_t _current_session_id = 0;
  uint32_t _current_point_count = 0;

  uint32_t _log_sequence = 0;
  uint32_t _log_count = 0;
  uint32_t _protected_log = 0;
  bool create_measurement_log();
  bool reclaim_measurement_space();
  bool next_measurement_sequence(uint32_t after, uint32_t &next) const;
  void format_log_path(uint32_t sequence, char *out, size_t capacity) const;

  bool has_measurement_space() const;
  // One filesystem query; outputs are valid only on success.
  bool query_space(uint64_t &total_bytes, uint64_t &free_bytes) const;

  /// Timestamp (ms) of the last successful fsync. `FSYNC_ANCHOR_NONE` =
  /// no anchor yet, forces the next append to sync unconditionally.
  static constexpr uint32_t FSYNC_ANCHOR_NONE = UINT32_MAX;
  uint32_t _last_fsync_ms = FSYNC_ANCHOR_NONE;

#ifdef TEST_HOST
  StorageTestSeam *_test_seam = nullptr;
#endif

  /// Shared writer lifecycle for routes and measurement logs.
  bool flush_and_sync_writer();
  bool close_writer();

  /// Ensure `<mount_path>/routes/` exists; false on mount or mkdir failure.
  bool ensure_route_dir() const;

  /// Format `<mount_path>/routes/route_NNNNN.bin` into @p out.
  void format_route_path(uint32_t session_id, char *out, size_t out_len) const;
  void format_route_metadata_path(uint32_t session_id, const char *suffix, char *out,
                                  size_t out_len) const;
  /// Caller holds the metadata mutex.
  FILE *open_route_metadata(uint32_t session_id) const;
  bool remove_route_metadata(uint32_t session_id) const;
};

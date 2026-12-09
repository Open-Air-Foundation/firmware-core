/**
 * AirGradient Go — Storage Service implementation
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "go_storage.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cinttypes>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ag_log.h"
#include "decimal64.h"
#include "go_types.h"
#include "rtos.h"

#ifdef TEST_HOST
#include <sys/statvfs.h>
#else
#include "esp_err.h"
#include "esp_vfs_fat.h"
#endif

static constexpr const char *TAG = "StorageService";

// Maximum buffer size for the routes directory path.
static constexpr size_t MAX_PATH_LEN = 256;

// Maximum buffer size for a fully qualified route file path.
// Worst case: 255-char directory path + '/' + 255-char file name + '\0'.
static constexpr size_t MAX_FILE_PATH_LEN = 512;

namespace {
constexpr uint32_t LOG_MAGIC = 0x41474c31;
constexpr uint32_t LOG_VERSION = 1;
struct LogHeader {
  uint32_t magic = LOG_MAGIC;
  uint32_t version = LOG_VERSION;
  uint32_t record_size = sizeof(MeasurementLogRecord);
  uint32_t sequence = 0;
  uint32_t reserved = 0; // Retains the version 1 record offset; old reason values are ignored.
};

bool valid_header(const LogHeader &h, uint32_t sequence) {
  return h.magic == LOG_MAGIC && h.version == LOG_VERSION &&
         h.record_size == sizeof(MeasurementLogRecord) && h.sequence == sequence && sequence != 0;
}
bool sync_file(FILE *file) { return fflush(file) == 0 && fsync(fileno(file)) == 0; }

bool remove_if_present(const char *path) { return unlink(path) == 0 || errno == ENOENT; }

// Bound the lookahead used to recognize keys. Longer keys already on disk pass through.
constexpr size_t MAX_METADATA_KEY_LENGTH = 32;
constexpr std::string_view ROUTE_NAME_KEY = "name";
constexpr std::string_view ROUTE_TIME_CORRECTION_KEY = "d";
constexpr std::string_view ROUTE_PREFIX_COUNT_KEY = "n";
using MetadataFields = std::initializer_list<StorageService::MetadataField>;

bool valid_metadata_fields(MetadataFields fields) {
  using namespace std::string_view_literals;
  constexpr auto invalid_key_chars = "=\r\n\0"sv;
  constexpr auto invalid_value_chars = "\r\n\0"sv;

  for (auto field = fields.begin(); field != fields.end(); ++field) {
    if (field->key.empty() || field->key.size() > MAX_METADATA_KEY_LENGTH) {
      return false;
    }
    if (field->key.find_first_of(invalid_key_chars) != std::string_view::npos) {
      return false;
    }
    if (field->value.find_first_of(invalid_value_chars) != std::string_view::npos) {
      return false;
    }
    for (auto previous = fields.begin(); previous != field; ++previous) {
      if (previous->key == field->key) {
        return false;
      }
    }
  }
  return true;
}

size_t read_metadata_key(FILE *file, int &ch, char (&key)[MAX_METADATA_KEY_LENGTH]) {
  size_t length = 0;
  while (length < sizeof(key) && ch != '=' && ch != '\n' && ch != EOF) {
    key[length++] = static_cast<char>(ch);
    ch = fgetc(file);
  }
  return length;
}

// Stream unchanged lines verbatim, even when their keys or values exceed the buffer.
bool copy_unchanged_metadata(FILE *source, FILE *destination, MetadataFields fields) {
  int ch = fgetc(source);
  while (ch != EOF) {
    char key[MAX_METADATA_KEY_LENGTH];
    const size_t key_length = read_metadata_key(source, ch, key);
    const std::string_view prefix{key, key_length};
    const bool replaced =
        ch == '=' && std::any_of(fields.begin(), fields.end(),
                                 [&](const auto &field) { return field.key == prefix; });
    if (!replaced && fwrite(key, 1, prefix.size(), destination) != prefix.size()) {
      return false;
    }
    while (ch != EOF) {
      if (!replaced && fputc(ch, destination) == EOF) {
        return false;
      }
      if (ch == '\n') {
        break;
      }
      ch = fgetc(source);
    }
    if (ch == EOF) {
      return false; // Unterminated line or read failure. Keep the original file.
    }
    ch = fgetc(source);
  }
  return !ferror(source);
}

bool write_metadata_fields(FILE *file, MetadataFields fields) {
  for (const auto &field : fields) {
    if (fwrite(field.key.data(), 1, field.key.size(), file) != field.key.size() ||
        fputc('=', file) == EOF ||
        (!field.value.empty() &&
         fwrite(field.value.data(), 1, field.value.size(), file) != field.value.size()) ||
        fputc('\n', file) == EOF) {
      return false;
    }
  }
  return true;
}

// FATFS cannot rename over an existing destination. Restore the committed backup
// if publication was interrupted. An uncommitted .tmp alone is never promoted.
bool recover_route_metadata(const char *path, const char *backup) {
  struct stat st{};
  if (stat(path, &st) == 0) {
    return S_ISREG(st.st_mode);
  }
  if (errno != ENOENT) {
    return false;
  }
  if (stat(backup, &st) != 0) {
    return errno == ENOENT;
  }
  return S_ISREG(st.st_mode) && rename(backup, path) == 0;
}

// Read a line with bounded memory. Long unknown fields are ignored in full.
bool parse_route_time_metadata(FILE *file, RouteTimeMetadata &out) {
  constexpr unsigned DELTA = 1;
  constexpr unsigned COUNT = 2;
  unsigned seen = 0;
  RouteTimeMetadata parsed{};
  char line[64];
  size_t length = 0;
  int ch;
  while ((ch = fgetc(file)) != EOF) {
    if (ch != '\n') {
      if (length < sizeof(line)) {
        line[length++] = static_cast<char>(ch);
      }
      continue;
    }

    const auto key = std::string_view(line, length).substr(0, 1);
    const unsigned field = key == ROUTE_TIME_CORRECTION_KEY ? DELTA
                           : key == ROUTE_PREFIX_COUNT_KEY  ? COUNT
                                                            : 0;
    if (field != 0 && (length == 1 || line[1] == '=')) {
      if ((seen & field) != 0 || length < 3 || length == sizeof(line)) {
        return false;
      }
      int64_t value = 0;
      const auto result = std::from_chars(line + 2, line + length, value);
      if (result.ec != std::errc{} || result.ptr != line + length) {
        return false;
      }
      if (field == DELTA) {
        parsed.correction_s = value;
      } else {
        if (value < 0 || value > UINT32_MAX) {
          return false;
        }
        parsed.prefix_count = static_cast<uint32_t>(value);
      }
      seen |= field;
    }
    length = 0;
  }
  // Require complete LF-terminated lines, including the last field.
  if (ferror(file) || length != 0 || seen != (DELTA | COUNT)) {
    return false;
  }
  out = parsed;
  return true;
}

uint32_t log_sequence(const char *name) {
  uint32_t id = 0;
  int length = 0;
  if (sscanf(name, "log_%10" SCNu32 ".bin%n", &id, &length) != 1 || length == 0 ||
      name[length] != '\0') {
    return 0;
  }
  return id;
}
} // namespace

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

StorageService::StorageService(PayloadCache &cache, NandStorage &nand)
    : _cache(cache), _nand(nand) {}

// ---------------------------------------------------------------------------
// Initialization
// ---------------------------------------------------------------------------

bool StorageService::init() {
  if (!_nand.init()) {
    AG_LOGE(TAG, "init: NAND mount failed");
    return false;
  }

  AG_LOGI(TAG, "init: NAND mounted at %s", _nand.mount_path());
  return true;
}

bool StorageService::is_mounted() const { return _nand.is_mounted(); }

const char *StorageService::mount_path() const { return _nand.mount_path(); }

// ---------------------------------------------------------------------------
// Temporary (chart) operations
// ---------------------------------------------------------------------------

void StorageService::cache_measurement(const MeasuresAGo &m) { _cache.push(m); }

uint16_t StorageService::read_cached_field(CacheField field, float *out, uint16_t max_count) const {
  const uint16_t count = std::min(cached_count(), max_count);
  for (uint16_t i = 0; i < count; ++i) {
    MeasuresAGo entry{};
    _cache.peek_at_index(i, entry);

    switch (field) {
    case CacheField::Temperature:
      out[i] = entry.temp_hum_a.is_temp_valid() ? entry.temp_hum_a.temperature
                                                : MeasuresInvalid::TEMPERATURE;
      break;
    case CacheField::Humidity:
      out[i] =
          entry.temp_hum_a.is_hum_valid() ? entry.temp_hum_a.humidity : MeasuresInvalid::HUMIDITY;
      break;
    case CacheField::PM01:
      out[i] = entry.pm_a.is_pm_01_valid() ? entry.pm_a.pm_01 : MeasuresInvalid::PM;
      break;
    case CacheField::PM25:
      out[i] = entry.pm_a.is_pm_25_valid() ? entry.pm_a.pm_25 : MeasuresInvalid::PM;
      break;
    case CacheField::PM10:
      out[i] = entry.pm_a.is_pm_10_valid() ? entry.pm_a.pm_10 : MeasuresInvalid::PM;
      break;
    case CacheField::CO2:
      out[i] = entry.co2.is_valid() ? static_cast<float>(entry.co2.co2)
                                    : static_cast<float>(MeasuresInvalid::CO2);
      break;
    case CacheField::TvocIndex:
      out[i] = entry.tvoc_nox.is_tvoc_index_valid() ? static_cast<float>(entry.tvoc_nox.tvoc_index)
                                                    : static_cast<float>(MeasuresInvalid::TVOC);
      break;
    case CacheField::NoxIndex:
      out[i] = entry.tvoc_nox.is_nox_index_valid() ? static_cast<float>(entry.tvoc_nox.nox_index)
                                                   : static_cast<float>(MeasuresInvalid::NOX);
      break;
    }
  }
  return count;
}

uint16_t StorageService::read_cache(MeasuresAGo *out, uint16_t max_count) const {
  const uint16_t count = std::min(cached_count(), max_count);
  for (uint16_t i = 0; i < count; ++i) {
    _cache.peek_at_index(i, out[i]);
  }
  return count;
}

uint16_t StorageService::cached_count() const { return _cache.get_size(); }

bool StorageService::read_latest_cached_measurement(MeasuresAGo &out) const {
  const uint16_t count = cached_count();
  return count > 0 && _cache.peek_at_index(count - 1, out);
}

void StorageService::backup_cache() const { _cache.backup(); }

void StorageService::restore_cache() { _cache.restore(); }

void StorageService::clear_cache() { _cache.clean(); }

// ---------------------------------------------------------------------------
// Persistent (route) operations
// ---------------------------------------------------------------------------

bool StorageService::create_route(uint32_t session_id) {
  const auto lock = lock_route_metadata();
  if (!lock) {
    return false;
  }

  if (session_id == 0 || _write_file != nullptr) {
    AG_LOGW(TAG, "create_route: invalid session or a writer is already active");
    return false;
  }

  if (!_nand.is_mounted()) {
    AG_LOGE(TAG, "create_route: NAND not mounted");
    return false;
  }

  if (!ensure_route_dir()) {
    AG_LOGE(TAG, "create_route: failed to ensure routes directory");
    return false;
  }

  char path[MAX_PATH_LEN];
  format_route_path(session_id, path, sizeof(path));

  // Refuse to "wb"-open over an existing file — that would silently
  // truncate the prior session. Only proceed when stat() confirms the
  // file is absent; any other errno could mask a corrupted directory
  // entry and lose real data.
  struct stat st{};
  if (stat(path, &st) == 0) {
    AG_LOGE(TAG, "create_route: file exists for session %" PRIu32, session_id);
    return false;
  }
  if (errno != ENOENT) {
    AG_LOGE(TAG, "create_route: stat probe failed for %s (errno=%d)", path, errno);
    return false;
  }

  // An orphan companion must never be inherited by a reused session ID.
  if (!remove_route_metadata(session_id)) {
    return false;
  }

  _write_file = fopen(path, "wb");
  if (_write_file == nullptr) {
    AG_LOGE(TAG, "create_route: fopen failed for %s (errno=%d)", path, errno);
    return false;
  }

  // fsync the empty file so the directory entry is durable before
  // start_tracking() tells the user / phone the session exists.
  if (!flush_and_sync_writer()) {
    AG_LOGE(TAG, "create_route: initial fsync failed (errno=%d)", errno);
    fclose(_write_file);
    _write_file = nullptr;
    return false;
  }

  _current_session_id = session_id;
  _current_point_count = 0;
  _last_fsync_ms = FSYNC_ANCHOR_NONE; // first append syncs unconditionally

  AG_LOGI(TAG, "create_route: opened %s", path);
  return true;
}

bool StorageService::resume_route(uint32_t session_id) {
  if (session_id == 0 || _write_file != nullptr) {
    AG_LOGW(TAG, "resume_route: invalid session or a writer is already active");
    return false;
  }

  if (!_nand.is_mounted()) {
    AG_LOGE(TAG, "resume_route: NAND not mounted");
    return false;
  }

  if (!ensure_route_dir()) {
    AG_LOGE(TAG, "resume_route: failed to ensure routes directory");
    return false;
  }

  char path[MAX_PATH_LEN];
  format_route_path(session_id, path, sizeof(path));

  struct stat st{};
  if (stat(path, &st) != 0) {
    AG_LOGE(TAG, "resume_route: stat failed for %s (errno=%d)", path, errno);
    return false;
  }

  // Drop a torn trailing record from a prior boot's mid-fwrite crash.
  // ftruncate() on an open fd is portable across ESP-IDF FATFS VFS;
  // path-based truncate() is not.
  const off_t rem = st.st_size % static_cast<off_t>(sizeof(RoutePoint));
  if (rem != 0) {
    FILE *trunc_fp = fopen(path, "rb+");
    if (trunc_fp == nullptr) {
      AG_LOGE(TAG, "resume_route: truncate-open failed for %s (errno=%d)", path, errno);
      return false;
    }
    if (ftruncate(fileno(trunc_fp), st.st_size - rem) != 0) {
      AG_LOGE(TAG, "resume_route: ftruncate failed for %s (errno=%d)", path, errno);
      fclose(trunc_fp);
      return false;
    }
    fclose(trunc_fp);
    AG_LOGW(TAG, "resume_route: dropped %ld torn trailing bytes from %s", static_cast<long>(rem),
            path);
    st.st_size -= rem;
  }

  _write_file = fopen(path, "ab");
  if (_write_file == nullptr) {
    AG_LOGE(TAG, "resume_route: fopen failed for %s (errno=%d)", path, errno);
    return false;
  }

  _current_session_id = session_id;
  _current_point_count = static_cast<uint32_t>(st.st_size / sizeof(RoutePoint));
  _last_fsync_ms = FSYNC_ANCHOR_NONE; // first append syncs unconditionally

  AG_LOGI(TAG, "resume_route: opened %s (%" PRIu32 " points existing)", path, _current_point_count);
  return true;
}

bool StorageService::route_file_exists(uint32_t session_id) const {
  if (!_nand.is_mounted()) {
    return false;
  }

  char path[MAX_PATH_LEN];
  format_route_path(session_id, path, sizeof(path));

  struct stat st{};
  return stat(path, &st) == 0;
}

std::unique_lock<StorageService::MetadataMutex> StorageService::lock_route_metadata() const {
#ifdef TEST_HOST
  return std::unique_lock<MetadataMutex>(_metadata_mutex);
#else
  if (!_metadata_mutex.is_valid() || !_metadata_mutex.lock()) {
    return {};
  }
  return std::unique_lock<MetadataMutex>(_metadata_mutex, std::adopt_lock);
#endif
}

bool StorageService::ensure_route_metadata(uint32_t session_id) {
  return update_route_metadata(session_id, {});
}

bool StorageService::set_route_name(uint32_t session_id, std::string_view name) {
  return update_route_metadata(session_id, {{ROUTE_NAME_KEY, name}});
}

bool StorageService::write_route_time_metadata(uint32_t session_id,
                                               const RouteTimeMetadata &metadata) {
  char correction[DECIMAL64_BUFFER_SIZE];
  char count[DECIMAL64_BUFFER_SIZE];
  return update_route_metadata(
      session_id,
      {{ROUTE_TIME_CORRECTION_KEY, format_int64_decimal(metadata.correction_s, correction)},
       {ROUTE_PREFIX_COUNT_KEY, format_uint64_decimal(metadata.prefix_count, count)}});
}

bool StorageService::update_route_metadata(uint32_t session_id, MetadataFields fields) {
  const auto lock = lock_route_metadata();
  if (!lock || session_id == 0 || !route_file_exists(session_id) ||
      !valid_metadata_fields(fields)) {
    return false;
  }

  char path[MAX_PATH_LEN], temporary[MAX_PATH_LEN], backup[MAX_PATH_LEN];
  format_route_metadata_path(session_id, "", path, sizeof(path));
  format_route_metadata_path(session_id, ".tmp", temporary, sizeof(temporary));
  format_route_metadata_path(session_id, ".bak", backup, sizeof(backup));
  if (!recover_route_metadata(path, backup)) {
    return false;
  }

  FILE *source = fopen(path, "rb");
  const bool exists = source != nullptr;
  // Routes from older firmware can acquire their first fields on edit.
  if (!exists && errno != ENOENT) {
    return false;
  }
  if (exists && fields.size() == 0) {
    return fclose(source) == 0;
  }

  FILE *file = fopen(temporary, "wb");
  if (file == nullptr) {
    if (exists) {
      fclose(source);
    }
    return false;
  }
  bool ok = true;
  if (exists) {
    ok = copy_unchanged_metadata(source, file, fields);
    ok = fclose(source) == 0 && ok;
  }
#ifdef TEST_HOST
  const auto failure = _test_seam ? _test_seam->metadata_failure : MetadataFailure::None;
  if (failure == MetadataFailure::Write) {
    // Leave an incomplete record in the uncommitted file.
    fputc(ROUTE_TIME_CORRECTION_KEY.front(), file);
    ok = false;
  }
#endif
  ok = ok && write_metadata_fields(file, fields);
#ifdef TEST_HOST
  ok = ok && failure != MetadataFailure::Flush;
#endif
  ok = ok && fflush(file) == 0;
#ifdef TEST_HOST
  ok = ok && failure != MetadataFailure::Sync;
#endif
  ok = ok && fsync(fileno(file)) == 0;
  ok = fclose(file) == 0 && ok;
#ifdef TEST_HOST
  ok = ok && failure != MetadataFailure::Close && failure != MetadataFailure::Backup;
#endif
  if (!ok) {
    return false;
  }

  if (exists && (!remove_if_present(backup) || rename(path, backup) != 0)) {
    return false;
  }
#ifdef TEST_HOST
  if (failure == MetadataFailure::Rename) {
    return false;
  }
#endif
  if (rename(temporary, path) != 0) {
    return false;
  }
  // Publication succeeded. A stale backup is safe to clean up on the next update.
  if (exists && !remove_if_present(backup)) {
    AG_LOGW(TAG, "Could not remove metadata backup for session %" PRIu32, session_id);
  }
  return true;
}

FILE *StorageService::open_route_metadata(uint32_t session_id) const {
  if (session_id == 0 || !route_file_exists(session_id)) {
    return nullptr;
  }
  char path[MAX_PATH_LEN], backup[MAX_PATH_LEN];
  format_route_metadata_path(session_id, "", path, sizeof(path));
  format_route_metadata_path(session_id, ".bak", backup, sizeof(backup));
  if (!recover_route_metadata(path, backup)) {
    return nullptr;
  }
  return fopen(path, "rb");
}

bool StorageService::read_route_name(uint32_t session_id, char *out, size_t capacity) const {
  if (out == nullptr || capacity == 0) {
    return false;
  }
  const auto lock = lock_route_metadata();
  FILE *file = lock ? open_route_metadata(session_id) : nullptr;
  if (file == nullptr) {
    return false;
  }
  bool found = false;
  int ch = fgetc(file);
  while (ch != EOF) {
    char prefix[MAX_METADATA_KEY_LENGTH];
    const size_t key_length = read_metadata_key(file, ch, prefix);
    const std::string_view field{prefix, key_length};
    const bool match = ch == '=' && field == ROUTE_NAME_KEY;
    if (match) {
      ch = fgetc(file);
    }
    size_t length = 0;
    while (ch != EOF && ch != '\n') {
      if (match && length < capacity) {
        out[length++] = static_cast<char>(ch);
      }
      ch = fgetc(file);
    }
    if (match) {
      found = ch == '\n' && length < capacity;
      if (found) {
        out[length] = '\0';
      }
      break;
    }
    ch = fgetc(file);
  }
  return fclose(file) == 0 && found;
}

bool StorageService::read_route_time_metadata(uint32_t session_id, RouteTimeMetadata &out) const {
  const auto lock = lock_route_metadata();
  FILE *file = lock ? open_route_metadata(session_id) : nullptr;
  if (file == nullptr) {
    return false;
  }
  RouteTimeMetadata parsed{};
  const bool valid = parse_route_time_metadata(file, parsed);
  const bool closed = fclose(file) == 0;
  if (!valid || !closed) {
    return false;
  }
  out = parsed;
  return true;
}

bool StorageService::append_route_point(const RoutePoint &point) {
  if (!is_route_active()) {
    AG_LOGE(TAG, "append_route_point: no active route");
    return false;
  }

  RoutePoint stored_point = point;
  if (!is_fix_valid(stored_point.gps.fix)) {
    // The GPS driver can retain coordinates after losing its fix.
    stored_point.gps.position.latitude = GPS_LATITUDE_INVALID;
    stored_point.gps.position.longitude = GPS_LONGITUDE_INVALID;
    stored_point.gps.altitude_m = GPS_ALTITUDE_INVALID;
  }

  const size_t written = fwrite(&stored_point, sizeof(RoutePoint), 1, _write_file);
  if (written != 1) {
    AG_LOGE(TAG, "append_route_point: fwrite failed (errno=%d)", errno);
    return false;
  }

  // Count what fwrite buffered; the next successful sync will commit it.
  _current_point_count++;

  // Durability budget: sync at most every CONFIG_TRACKING_FSYNC_INTERVAL_MS.
  // FSYNC_ANCHOR_NONE forces the first post-open append to sync, so the
  // first point reaches NAND regardless of cadence or clock value.
  const uint32_t now_ms = static_cast<uint32_t>(RTOS::get_time_ms());
  const bool sync_due = _last_fsync_ms == FSYNC_ANCHOR_NONE ||
                        (now_ms - _last_fsync_ms) >= CONFIG_TRACKING_FSYNC_INTERVAL_MS;
  if (sync_due) {
    if (!flush_and_sync_writer()) {
      AG_LOGE(TAG, "append_route_point: flush/sync failed (errno=%d)", errno);
      return false; // anchor preserved so the next attempt still crosses
    }
    _last_fsync_ms = now_ms;
  }
  return true;
}

bool StorageService::end_route() {
  if (!is_route_active()) {
    return true;
  }

  const bool ok = close_writer();

  AG_LOGI(TAG, "end_route: session %" PRIu32 " closed (%" PRIu32 " points total)",
          _current_session_id, _current_point_count);

  _current_point_count = 0;
  _current_session_id = 0;
  return ok;
}

bool StorageService::close_writer() {
  if (_write_file == nullptr) {
    return true;
  }
  const bool synced = flush_and_sync_writer();
  const bool closed = fclose(_write_file) == 0;
  if (!closed) {
    AG_LOGE(TAG, "close_writer: fclose failed (errno=%d)", errno);
  }
  _write_file = nullptr;
  _last_fsync_ms = FSYNC_ANCHOR_NONE;
  return synced && closed;
}

bool StorageService::flush_and_sync_writer() {
  if (_write_file == nullptr) {
    return false;
  }
#ifdef TEST_HOST
  if (_test_seam != nullptr) {
    ++_test_seam->fflush_count;
    if (_test_seam->fflush_return != 0) {
      return false;
    }
    ++_test_seam->fsync_count;
    if (_test_seam->fsync_return != 0) {
      return false;
    }
  }
#endif
  return sync_file(_write_file);
}

bool StorageService::is_route_active() const {
  return _write_file != nullptr && _current_session_id != 0;
}

uint32_t StorageService::current_route_point_count() const { return _current_point_count; }

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

void StorageService::format_route_path(uint32_t session_id, char *out, size_t out_len) const {
  snprintf(out, out_len, "%s/routes/route_%05" PRIu32 ".bin", _nand.mount_path(), session_id);
}

void StorageService::format_route_metadata_path(uint32_t session_id, const char *suffix, char *out,
                                                size_t out_len) const {
  snprintf(out, out_len, "%s/routes/route_%05" PRIu32 ".meta%s", _nand.mount_path(), session_id,
           suffix);
}

bool StorageService::remove_route_metadata(uint32_t session_id) const {
  char path[MAX_PATH_LEN];
  for (const char *suffix : {".bak", ".tmp", ""}) {
    format_route_metadata_path(session_id, suffix, path, sizeof(path));
    if (!remove_if_present(path)) {
      return false;
    }
  }
  return true;
}

bool StorageService::ensure_route_dir() const {
  if (!_nand.is_mounted()) {
    return false;
  }

  char dir_path[MAX_PATH_LEN];
  snprintf(dir_path, sizeof(dir_path), "%s/routes", _nand.mount_path());

  struct stat st{};
  if (stat(dir_path, &st) == 0) {
    // Path already exists — assume it is a directory.
    return true;
  }

  // Directory does not exist; create it.
  if (mkdir(dir_path, 0755) != 0) {
    AG_LOGE(TAG, "ensure_route_dir: mkdir failed for %s (errno=%d)", dir_path, errno);
    return false;
  }

  AG_LOGI(TAG, "ensure_route_dir: created %s", dir_path);
  return true;
}

// ---------------------------------------------------------------------------
// Persistent (route) read operations — BLE history export
// ---------------------------------------------------------------------------

/// Filename prefix and format for route files: "route_NNNNN.bin"
static constexpr const char *ROUTE_FILE_PREFIX = "route_";
static constexpr const char *ROUTE_FILE_SUFFIX = ".bin";
static constexpr size_t ROUTE_PREFIX_LEN = 6; // strlen("route_")
static constexpr size_t ROUTE_ID_DIGITS = 5;

uint16_t StorageService::session_count() const {
  if (!_nand.is_mounted()) {
    return 0;
  }

  char dir_path[MAX_PATH_LEN];
  snprintf(dir_path, sizeof(dir_path), "%s/routes", _nand.mount_path());

  DIR *dir = opendir(dir_path);
  if (dir == nullptr) {
    return 0;
  }

  uint16_t count = 0;
  struct dirent *entry = nullptr;

  while ((entry = readdir(dir)) != nullptr) {
    if (strncmp(entry->d_name, ROUTE_FILE_PREFIX, ROUTE_PREFIX_LEN) != 0) {
      continue;
    }
    if (strstr(entry->d_name, ROUTE_FILE_SUFFIX) != nullptr) {
      count++;
    }
  }

  closedir(dir);
  AG_LOGI(TAG, "session_count: %u", static_cast<unsigned>(count));
  return count;
}

uint16_t StorageService::list_sessions(uint32_t *out, uint16_t max_count) const {
  if (out == nullptr || max_count == 0 || !_nand.is_mounted()) {
    return 0;
  }

  char dir_path[MAX_PATH_LEN];
  snprintf(dir_path, sizeof(dir_path), "%s/routes", _nand.mount_path());

  DIR *dir = opendir(dir_path);
  if (dir == nullptr) {
    return 0;
  }

  uint16_t count = 0;
  struct dirent *entry = nullptr;

  while ((entry = readdir(dir)) != nullptr && count < max_count) {
    // Match "route_NNNNN.bin" pattern
    if (strncmp(entry->d_name, ROUTE_FILE_PREFIX, ROUTE_PREFIX_LEN) != 0) {
      continue;
    }

    const char *suffix = strstr(entry->d_name, ROUTE_FILE_SUFFIX);
    if (suffix == nullptr) {
      continue;
    }

    // Parse the 5-digit session ID between prefix and suffix
    uint32_t session_id = 0;
    if (sscanf(entry->d_name + ROUTE_PREFIX_LEN, "%05" SCNu32, &session_id) == 1) {
      out[count++] = session_id;
    }
  }

  closedir(dir);

  // Sort ascending
  std::sort(out, out + count);

  return count;
}

uint32_t StorageService::get_session_point_count(uint32_t session_id) const {
  if (!_nand.is_mounted()) {
    return 0;
  }

  char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/routes/route_%05" PRIu32 ".bin", _nand.mount_path(), session_id);

  struct stat st{};
  if (stat(path, &st) != 0) {
    return 0;
  }

  return static_cast<uint32_t>(st.st_size / sizeof(RoutePoint));
}

bool StorageService::try_get_session_point_count(uint32_t session_id, uint32_t &count) const {
  if (!_nand.is_mounted()) {
    return false;
  }

  if (is_route_active() && _current_session_id == session_id) {
    count = _current_point_count;
    return true;
  }

  char path[MAX_PATH_LEN];
  format_route_path(session_id, path, sizeof(path));

  struct stat st{};
  if (stat(path, &st) != 0) {
    return false;
  }

  count = static_cast<uint32_t>(st.st_size / sizeof(RoutePoint));
  return true;
}

uint16_t StorageService::read_route_points(uint32_t session_id, uint32_t offset, RoutePoint *out,
                                           uint16_t count) const {
  if (out == nullptr || count == 0 || !_nand.is_mounted()) {
    return 0;
  }

  char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/routes/route_%05" PRIu32 ".bin", _nand.mount_path(), session_id);

  FILE *f = fopen(path, "rb");
  if (f == nullptr) {
    return 0;
  }

  long byte_offset;
  if (__builtin_mul_overflow(offset, sizeof(RoutePoint), &byte_offset) ||
      fseek(f, byte_offset, SEEK_SET) != 0) {
    fclose(f);
    return 0;
  }

  const size_t read = fread(out, sizeof(RoutePoint), count, f);
  fclose(f);

  RouteTimeMetadata metadata{};
  if (read != 0 && read_route_time_metadata(session_id, metadata) &&
      offset < metadata.prefix_count) {
    const size_t prefix = std::min<size_t>(read, metadata.prefix_count - offset);
    for (size_t i = 0; i < prefix; ++i) {
      // Route history carries unsigned 32-bit Unix seconds. Preserve the stored
      // timestamp if adding the signed correction cannot produce a wire timestamp.
      uint32_t corrected;
      if (!__builtin_add_overflow(out[i].timestamp, metadata.correction_s, &corrected)) {
        out[i].timestamp = corrected;
      }
    }
  }
  return static_cast<uint16_t>(read);
}

time_t StorageService::get_session_start_time(uint32_t session_id) const {
  RoutePoint first{};
  if (read_route_points(session_id, 0, &first, 1) == 0) {
    return 0;
  }
  return first.timestamp;
}

bool StorageService::delete_route(uint32_t session_id) {
  const auto lock = lock_route_metadata();
  if (!lock) {
    return false;
  }

  if (!_nand.is_mounted()) {
    AG_LOGE(TAG, "delete_route: NAND not mounted");
    return false;
  }

  char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/routes/route_%05" PRIu32 ".bin", _nand.mount_path(), session_id);

  struct stat st{};
  if (stat(path, &st) != 0) {
    AG_LOGW(TAG, "delete_route: file not found for session %" PRIu32, session_id);
    return false;
  }

  if (!remove_route_metadata(session_id) || unlink(path) != 0) {
    AG_LOGE(TAG, "delete_route: unlink failed for %s (errno=%d)", path, errno);
    return false;
  }

  return true;
}

uint32_t StorageService::current_route_session_id() const { return _current_session_id; }

bool StorageService::clear_routes() {
  const auto lock = lock_route_metadata();
  if (!lock) {
    return false;
  }

  if (is_route_active()) {
    end_route();
  }

  if (!_nand.is_mounted()) {
    AG_LOGE(TAG, "clear_routes: NAND not mounted");
    return false;
  }

  char dir_path[MAX_PATH_LEN];
  snprintf(dir_path, sizeof(dir_path), "%s/routes", _nand.mount_path());

  DIR *dir = opendir(dir_path);
  if (dir == nullptr) {
    if (errno == ENOENT) {
      return true;
    }

    AG_LOGE(TAG, "clear_routes: opendir failed for %s (errno=%d)", dir_path, errno);
    return false;
  }

  bool success = true;
  struct dirent *entry = nullptr;

  while ((entry = readdir(dir)) != nullptr) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }

    char path[MAX_FILE_PATH_LEN];
    const int written = snprintf(path, sizeof(path), "%s/%s", dir_path, entry->d_name);
    if (written < 0 || static_cast<size_t>(written) >= sizeof(path)) {
      AG_LOGE(TAG, "clear_routes: path too long for entry %s", entry->d_name);
      success = false;
      continue;
    }

    struct stat st{};
    if (stat(path, &st) != 0) {
      AG_LOGE(TAG, "clear_routes: stat failed for %s (errno=%d)", path, errno);
      success = false;
      continue;
    }

    if (!S_ISREG(st.st_mode)) {
      AG_LOGW(TAG, "clear_routes: skipping non-regular entry %s", path);
      continue;
    }

    if (unlink(path) != 0) {
      AG_LOGE(TAG, "clear_routes: unlink failed for %s (errno=%d)", path, errno);
      success = false;
    }
  }

  closedir(dir);
  return success;
}

// ---------------------------------------------------------------------------
// Persistent (measurement log) operations
// ---------------------------------------------------------------------------

void StorageService::format_log_path(uint32_t sequence, char *out, size_t capacity) const {
  snprintf(out, capacity, "%s/measures/log_%010" PRIu32 ".bin", mount_path(), sequence);
}

bool StorageService::has_measurement_space() const {
  uint64_t total_bytes = 0;
  uint64_t free_bytes = 0;
  return query_space(total_bytes, free_bytes) && free_bytes / 1024ULL > STORAGE_RESERVE_KB;
}

bool StorageService::finish_measurements() {
  const bool ok = close_measurements();
  if (!ok) {
    AG_LOGE(TAG, "failed to finish measurement log");
  }
  _log_sequence = 0;
  return ok;
}

bool StorageService::sync_measurements() {
  if (_write_file == nullptr || is_route_active()) {
    return true;
  }
  return flush_and_sync_writer();
}

bool StorageService::close_measurements() {
  if (is_route_active()) {
    return true;
  }
  return close_writer();
}

bool StorageService::measurement_log_info(uint32_t sequence, MeasurementLogInfo &out) const {
  if (!is_mounted() || sequence == 0) {
    return false;
  }
  char path[MAX_PATH_LEN];
  format_log_path(sequence, path, sizeof(path));
  FILE *file = fopen(path, "rb");
  if (file == nullptr) {
    return false;
  }
  LogHeader header{};
  struct stat st{};
  const bool valid =
      fread(&header, sizeof(header), 1, file) == 1 && valid_header(header, sequence) &&
      fstat(fileno(file), &st) == 0 && st.st_size >= (off_t)sizeof(header) &&
      (st.st_size - sizeof(header)) / sizeof(MeasurementLogRecord) <= LOG_RECORD_LIMIT;
  if (!valid) {
    fclose(file);
    return false;
  }
  out = {};
  out.sequence = sequence;
  out.count = (st.st_size - sizeof(header)) / sizeof(MeasurementLogRecord);
  MeasurementLogRecord record{};
  bool ok = true;
  if (out.count != 0) {
    ok = fread(&record, sizeof(record), 1, file) == 1;
    out.first_timestamp = record.timestamp;
    ok = ok && fseek(file, sizeof(header) + (out.count - 1) * sizeof(record), SEEK_SET) == 0 &&
         fread(&record, sizeof(record), 1, file) == 1;
    out.last_timestamp = record.timestamp;
  }
  fclose(file);
  return ok;
}

bool StorageService::next_measurement_log(uint32_t after, MeasurementLogInfo &out) const {
  uint32_t next = 0;
  while (next_measurement_sequence(after, next) && next != 0) {
    if (measurement_log_info(next, out)) {
      return true;
    }
    after = next;
  }
  return false;
}

bool StorageService::next_measurement_sequence(uint32_t after, uint32_t &next) const {
  next = 0;
  if (!is_mounted()) {
    return false;
  }
  char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/measures", mount_path());
  DIR *dir = opendir(path);
  if (dir == nullptr) {
    return false;
  }
  errno = 0;
  while (auto *entry = readdir(dir)) {
    const uint32_t id = log_sequence(entry->d_name);
    if (id > after && (next == 0 || id < next)) {
      next = id;
    }
  }
  const bool ok = errno == 0;
  closedir(dir);
  return ok;
}

bool StorageService::read_measurement(uint32_t sequence, uint32_t index,
                                      MeasurementLogRecord &out) const {
  if (!is_mounted() || index >= LOG_RECORD_LIMIT) {
    return false;
  }
  char path[MAX_PATH_LEN];
  format_log_path(sequence, path, sizeof(path));
  FILE *file = fopen(path, "rb");
  if (file == nullptr) {
    return false;
  }
  LogHeader header{};
  const bool ok = fread(&header, sizeof(header), 1, file) == 1 && valid_header(header, sequence) &&
                  fseek(file, sizeof(header) + index * sizeof(out), SEEK_SET) == 0 &&
                  fread(&out, sizeof(out), 1, file) == 1;
  fclose(file);
  return ok;
}

bool StorageService::delete_measurement_log(uint32_t sequence) {
  if (!is_mounted() || sequence == 0 || sequence == _protected_log || sequence == _log_sequence) {
    return false;
  }
  char path[MAX_PATH_LEN];
  format_log_path(sequence, path, sizeof(path));
  if (unlink(path) != 0) {
    return false;
  }
#ifdef TEST_HOST
  if (_test_seam != nullptr) {
    ++_test_seam->deleted_logs;
    if (_test_seam->free_kb >= 0) {
      _test_seam->free_kb += _test_seam->reclaimed_kb;
    }
  }
#endif
  return true;
}

bool StorageService::reclaim_measurement_space() {
  uint32_t after = 0;
  while (true) {
    uint64_t total_bytes = 0;
    uint64_t free_bytes = 0;
    if (!query_space(total_bytes, free_bytes)) {
      return false;
    }
    if (free_bytes / 1024ULL > STORAGE_RESERVE_KB) {
      return true;
    }
    uint32_t next = 0;
    if (!next_measurement_sequence(after, next) || next == 0) {
      AG_LOGE(TAG, "no eligible measurement log can supply space");
      return false;
    }
    after = next;
    if (next == _protected_log || next == _log_sequence) {
      continue;
    }
    if (!delete_measurement_log(next)) {
      return false;
    }
  }
}

bool StorageService::create_measurement_log() {
  if (!is_mounted()) {
    return false;
  }
  char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/measures", mount_path());
  if (mkdir(path, 0755) != 0 && errno != EEXIST) {
    return false;
  }

  // Preserve IDs across normal deletion. Recover damaged counters from filenames,
  // including unreadable logs, so an existing file is never overwritten.
  snprintf(path, sizeof(path), "%s/measures/sequence.bin", mount_path());
  uint32_t counter[2] = {0, UINT32_MAX};
  FILE *sequence_file = fopen(path, "rb");
  bool valid_counter = false;
  if (sequence_file != nullptr) {
    struct stat counter_stat{};
    const bool stat_ok = fstat(fileno(sequence_file), &counter_stat) == 0;
    valid_counter = stat_ok && counter_stat.st_size == sizeof(counter) &&
                    fread(counter, sizeof(counter), 1, sequence_file) == 1 &&
                    counter[0] == ~counter[1];
    const bool io_error = !stat_ok || ferror(sequence_file);
    const bool closed = fclose(sequence_file) == 0;
    if (io_error || !closed) {
      return false;
    }
  } else if (errno != ENOENT) {
    return false;
  }
  if (!valid_counter) {
    counter[0] = 0;
    char directory[MAX_PATH_LEN];
    snprintf(directory, sizeof(directory), "%s/measures", mount_path());
    DIR *dir = opendir(directory);
    if (dir == nullptr) {
      return false;
    }
    errno = 0;
    while (auto *entry = readdir(dir)) {
      counter[0] = std::max(counter[0], log_sequence(entry->d_name));
    }
    const bool ok = errno == 0;
    closedir(dir);
    if (!ok) {
      return false;
    }
  }
  if (counter[0] == UINT32_MAX || !reclaim_measurement_space()) {
    return false;
  }
  const uint32_t next = counter[0] + 1;
  counter[0] = next;
  counter[1] = ~next;
  sequence_file = fopen(path, valid_counter ? "r+b" : "wb");
  if (sequence_file == nullptr) {
    return false;
  }
  const bool saved =
      fwrite(counter, sizeof(counter), 1, sequence_file) == 1 && sync_file(sequence_file);
  const bool closed = fclose(sequence_file) == 0;
  if (!saved || !closed) {
    return false;
  }
  format_log_path(next, path, sizeof(path));
  struct stat st{};
  if (stat(path, &st) == 0 || errno != ENOENT) {
    return false;
  }
  _write_file = fopen(path, "wb");
  if (_write_file == nullptr) {
    return false;
  }
  LogHeader header{};
  header.sequence = next;
  if (fwrite(&header, sizeof(header), 1, _write_file) != 1 || !sync_measurements()) {
    close_measurements();
    return false;
  }
  _log_sequence = next;
  _log_count = 0;
  _last_fsync_ms = FSYNC_ANCHOR_NONE;
  return true;
}

bool StorageService::resume_measurements(uint32_t sequence) {
  if (is_route_active()) {
    return false;
  }
  if (_write_file != nullptr) {
    return sequence == _log_sequence;
  }
  _log_sequence = sequence;
  if (!is_mounted()) {
    return false;
  }
  char path[MAX_PATH_LEN];
  format_log_path(sequence, path, sizeof(path));
  FILE *file = fopen(path, "r+b");
  if (file == nullptr) {
    if (errno == ENOENT) {
      _log_sequence = 0;
      return true;
    }
    return false;
  }
  LogHeader header{};
  struct stat st{};
  const bool read = fread(&header, sizeof(header), 1, file) == 1;
  if (ferror(file) || fstat(fileno(file), &st) != 0) {
    fclose(file);
    return false;
  }
  if (!read || !valid_header(header, sequence) || st.st_size < (off_t)sizeof(header) ||
      (st.st_size - sizeof(header)) / sizeof(MeasurementLogRecord) > LOG_RECORD_LIMIT) {
    fclose(file);
    _log_sequence = 0;
    return true;
  }
  const uint32_t count = (st.st_size - sizeof(header)) / sizeof(MeasurementLogRecord);
  const off_t length = sizeof(header) + count * sizeof(MeasurementLogRecord);
  if ((st.st_size != length && ftruncate(fileno(file), length) != 0) ||
      fseek(file, length, SEEK_SET) != 0) {
    fclose(file);
    return false;
  }
  _write_file = file;
  _log_sequence = sequence;
  _log_count = count;
  _last_fsync_ms = FSYNC_ANCHOR_NONE;
  return true;
}

bool StorageService::append_measurement(const MeasurementLogRecord &record) {
  if (is_route_active()) {
    return false;
  }
  if (_write_file == nullptr && _log_sequence != 0 && !resume_measurements(_log_sequence)) {
    return false;
  }
  if (_write_file != nullptr && _log_count >= LOG_RECORD_LIMIT && !finish_measurements()) {
    return false;
  }
  if (!has_measurement_space() && _write_file != nullptr) {
    // Close the writer so older records in this file can also become reclaimable.
    if (!finish_measurements()) {
      return false;
    }
  }
  if (_write_file == nullptr && !create_measurement_log()) {
    return false;
  }
  MeasurementLogRecord stored = record;
  if (stored.timestamp < GO_MIN_VALID_UTC) {
    stored.timestamp = 0;
  }
  size_t bytes = sizeof(stored);
#ifdef TEST_HOST
  if (_test_seam != nullptr && _test_seam->write_bytes >= 0) {
    bytes = std::min(bytes, static_cast<size_t>(_test_seam->write_bytes));
  }
#endif
  const size_t written = fwrite(&stored, 1, bytes, _write_file);
  if (written != sizeof(stored)) {
    // Never append another record after a partial write without repairing the tail.
    close_measurements();
    return false;
  }
  ++_log_count;
  const uint32_t now = RTOS::get_time_ms();
  if (_last_fsync_ms == FSYNC_ANCHOR_NONE ||
      now - _last_fsync_ms >= CONFIG_TRACKING_FSYNC_INTERVAL_MS) {
    if (!sync_measurements()) {
      return false;
    }
    _last_fsync_ms = now;
  }
  return true;
}

bool StorageService::protect_measurement_log(uint32_t sequence, MeasurementLogInfo &snapshot) {
  if (!is_mounted() || _protected_log != 0 || sequence == 0) {
    return false;
  }
  if (sequence == _log_sequence && _write_file != nullptr && !is_route_active()) {
    if (!sync_measurements()) {
      return false;
    }
  }
  if (!measurement_log_info(sequence, snapshot)) {
    return false;
  }
  _protected_log = sequence;
  return true;
}

bool StorageService::clear_measurements() {
  if (!is_mounted() || _protected_log != 0 || !close_measurements()) {
    return false;
  }
  _log_sequence = 0;
  char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/measures", mount_path());
  DIR *dir = opendir(path);
  if (dir == nullptr) {
    return errno == ENOENT;
  }
  bool ok = true;
  while (auto *entry = readdir(dir)) {
    const uint32_t id = log_sequence(entry->d_name);
    if (id != 0) {
      if (!delete_measurement_log(id)) {
        ok = false;
      }
    }
  }
  closedir(dir);
  return ok;
}

// ---------------------------------------------------------------------------
// Filesystem capacity
// ---------------------------------------------------------------------------

uint32_t StorageService::total_capacity_kb() const {
  uint64_t total_bytes = 0;
  uint64_t free_bytes = 0;
  if (!query_space(total_bytes, free_bytes)) {
    return 0;
  }
  return static_cast<uint32_t>(total_bytes / 1024ULL);
}

uint32_t StorageService::used_kb() const {
  uint64_t total_bytes = 0;
  uint64_t free_bytes = 0;
  if (!query_space(total_bytes, free_bytes)) {
    return 0;
  }
  return static_cast<uint32_t>((total_bytes - free_bytes) / 1024ULL);
}

bool StorageService::query_space(uint64_t &total_bytes, uint64_t &free_bytes) const {
  if (!is_mounted()) {
    return false;
  }
#ifdef TEST_HOST
  if (_test_seam != nullptr && !_test_seam->space_query_ok) {
    return false;
  }
  struct statvfs stats{};
  if (statvfs(mount_path(), &stats) != 0) {
    AG_LOGW(TAG, "query_space: statvfs failed for %s (errno=%d)", mount_path(), errno);
    return false;
  }
  total_bytes = static_cast<uint64_t>(stats.f_blocks) * stats.f_frsize;
  free_bytes = static_cast<uint64_t>(stats.f_bfree) * stats.f_frsize;
  if (_test_seam != nullptr && _test_seam->free_kb >= 0) {
    free_bytes = static_cast<uint64_t>(_test_seam->free_kb) * 1024ULL;
  }
#else
  const esp_err_t err = esp_vfs_fat_info(mount_path(), &total_bytes, &free_bytes);
  if (err != ESP_OK) {
    AG_LOGW(TAG, "query_space: esp_vfs_fat_info failed for %s (%s)", mount_path(),
            esp_err_to_name(err));
    return false;
  }
#endif
  return true;
}

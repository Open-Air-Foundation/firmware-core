#include "go_storage.h"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "rtos.h"
#include "ag_log.h"

namespace {
constexpr const char *TAG = "MeasurementLog";
constexpr uint32_t LOG_MAGIC = 0x41474c31;
constexpr uint32_t LOG_VERSION = 1;
constexpr size_t LOG_PATH_SIZE = 256;
constexpr int64_t MIN_VALID_UTC = 1577836800; // 2020-01-01
struct LogHeader {
  uint32_t magic = LOG_MAGIC;
  uint32_t version = LOG_VERSION;
  uint32_t record_size = sizeof(MeasurementLogRecord);
  uint32_t sequence = 0;
  uint32_t reserved = 0; // Retains the version 1 record offset; old reason values are ignored.
};
static_assert(sizeof(LogHeader) == 20);

bool valid_header(const LogHeader &h, uint32_t sequence) {
  return h.magic == LOG_MAGIC && h.version == LOG_VERSION &&
         h.record_size == sizeof(MeasurementLogRecord) && h.sequence == sequence && sequence != 0;
}
bool sync_file(FILE *file) { return fflush(file) == 0 && fsync(fileno(file)) == 0; }

uint32_t log_sequence(const char *name) {
  uint32_t id = 0;
  int length = 0;
  return sscanf(name, "log_%10" SCNu32 ".bin%n", &id, &length) == 1 && length != 0 &&
                 name[length] == '\0'
             ? id
             : 0;
}
} // namespace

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
  if (!ok)
    AG_LOGE(TAG, "failed to finish measurement log");
  _log_sequence = 0;
  return ok;
}

bool StorageService::sync_measurements() {
  return _log_file == nullptr || sync_measurement_file(_log_file);
}

bool StorageService::sync_measurement_file(FILE *file) {
#ifdef TEST_HOST
  if (_test_seam != nullptr) {
    ++_test_seam->fflush_count;
    if (_test_seam->fflush_return != 0)
      return false;
    ++_test_seam->fsync_count;
    if (_test_seam->fsync_return != 0)
      return false;
  }
#endif
  return sync_file(file);
}

bool StorageService::close_measurements() {
  if (_log_file == nullptr)
    return true;
  const bool synced = sync_measurements();
  const bool closed = fclose(_log_file) == 0;
  _log_file = nullptr;
  return synced && closed;
}

bool StorageService::measurement_log_info(uint32_t sequence, MeasurementLogInfo &out) const {
  if (!is_mounted() || sequence == 0)
    return false;
  char path[LOG_PATH_SIZE];
  format_log_path(sequence, path, sizeof(path));
  FILE *file = fopen(path, "rb");
  if (file == nullptr)
    return false;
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
    if (measurement_log_info(next, out))
      return true;
    after = next;
  }
  return false;
}

bool StorageService::next_measurement_sequence(uint32_t after, uint32_t &next) const {
  next = 0;
  if (!is_mounted())
    return false;
  char path[LOG_PATH_SIZE];
  snprintf(path, sizeof(path), "%s/measures", mount_path());
  DIR *dir = opendir(path);
  if (dir == nullptr)
    return false;
  errno = 0;
  while (auto *entry = readdir(dir)) {
    const uint32_t id = log_sequence(entry->d_name);
    if (id > after && (next == 0 || id < next))
      next = id;
  }
  const bool ok = errno == 0;
  closedir(dir);
  return ok;
}

bool StorageService::read_measurement(uint32_t sequence, uint32_t index,
                                      MeasurementLogRecord &out) const {
  if (!is_mounted() || index >= LOG_RECORD_LIMIT)
    return false;
  char path[LOG_PATH_SIZE];
  format_log_path(sequence, path, sizeof(path));
  FILE *file = fopen(path, "rb");
  if (file == nullptr)
    return false;
  LogHeader header{};
  const bool ok = fread(&header, sizeof(header), 1, file) == 1 && valid_header(header, sequence) &&
                  fseek(file, sizeof(header) + index * sizeof(out), SEEK_SET) == 0 &&
                  fread(&out, sizeof(out), 1, file) == 1;
  fclose(file);
  return ok;
}

bool StorageService::delete_measurement_log(uint32_t sequence) {
  if (!is_mounted() || sequence == 0 || sequence == _protected_log || sequence == _log_sequence)
    return false;
  char path[LOG_PATH_SIZE];
  format_log_path(sequence, path, sizeof(path));
  if (unlink(path) != 0)
    return false;
#ifdef TEST_HOST
  if (_test_seam != nullptr) {
    ++_test_seam->deleted_logs;
    if (_test_seam->free_kb >= 0)
      _test_seam->free_kb += _test_seam->reclaimed_kb;
  }
#endif
  return true;
}

bool StorageService::reclaim_measurement_space() {
  uint32_t after = 0;
  while (true) {
    uint64_t total_bytes = 0;
    uint64_t free_bytes = 0;
    if (!query_space(total_bytes, free_bytes))
      return false;
    if (free_bytes / 1024ULL > STORAGE_RESERVE_KB)
      return true;
    uint32_t next = 0;
    if (!next_measurement_sequence(after, next) || next == 0) {
      AG_LOGE(TAG, "no eligible measurement log can supply space");
      return false;
    }
    after = next;
    if (next == _protected_log || next == _log_sequence)
      continue;
    if (!delete_measurement_log(next))
      return false;
  }
}

bool StorageService::create_measurement_log() {
  if (!is_mounted())
    return false;
  char path[LOG_PATH_SIZE];
  snprintf(path, sizeof(path), "%s/measures", mount_path());
  if (mkdir(path, 0755) != 0 && errno != EEXIST)
    return false;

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
    if (io_error || !closed)
      return false;
  } else if (errno != ENOENT) {
    return false;
  }
  if (!valid_counter) {
    counter[0] = 0;
    char directory[LOG_PATH_SIZE];
    snprintf(directory, sizeof(directory), "%s/measures", mount_path());
    DIR *dir = opendir(directory);
    if (dir == nullptr)
      return false;
    errno = 0;
    while (auto *entry = readdir(dir))
      counter[0] = std::max(counter[0], log_sequence(entry->d_name));
    const bool ok = errno == 0;
    closedir(dir);
    if (!ok)
      return false;
  }
  if (counter[0] == UINT32_MAX || !reclaim_measurement_space())
    return false;
  const uint32_t next = counter[0] + 1;
  counter[0] = next;
  counter[1] = ~next;
  sequence_file = fopen(path, valid_counter ? "r+b" : "wb");
  if (sequence_file == nullptr)
    return false;
  const bool saved =
      fwrite(counter, sizeof(counter), 1, sequence_file) == 1 && sync_file(sequence_file);
  const bool closed = fclose(sequence_file) == 0;
  if (!saved || !closed)
    return false;
  format_log_path(next, path, sizeof(path));
  struct stat st{};
  if (stat(path, &st) == 0 || errno != ENOENT)
    return false;
  _log_file = fopen(path, "wb");
  if (_log_file == nullptr)
    return false;
  LogHeader header{};
  header.sequence = next;
  if (fwrite(&header, sizeof(header), 1, _log_file) != 1 || !sync_measurements()) {
    close_measurements();
    return false;
  }
  _log_sequence = next;
  _log_count = 0;
  _log_sync_ms = FSYNC_ANCHOR_NONE;
  return true;
}

bool StorageService::resume_measurements(uint32_t sequence) {
  if (_log_file != nullptr)
    return sequence == _log_sequence;
  _log_sequence = sequence;
  if (!is_mounted())
    return false;
  char path[LOG_PATH_SIZE];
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
  _log_file = file;
  _log_sequence = sequence;
  _log_count = count;
  _log_sync_ms = FSYNC_ANCHOR_NONE;
  return true;
}

bool StorageService::append_measurement(const MeasurementLogRecord &record) {
  if (_log_file == nullptr && _log_sequence != 0 && !resume_measurements(_log_sequence))
    return false;
  if (_log_file != nullptr && _log_count >= LOG_RECORD_LIMIT && !finish_measurements())
    return false;
  if (!has_measurement_space() && _log_file != nullptr) {
    // Close the writer so older records in this file can also become reclaimable.
    if (!finish_measurements())
      return false;
  }
  if (_log_file == nullptr && !create_measurement_log())
    return false;
  MeasurementLogRecord stored = record;
  if (stored.timestamp < MIN_VALID_UTC)
    stored.timestamp = 0;
  size_t bytes = sizeof(stored);
#ifdef TEST_HOST
  if (_test_seam != nullptr && _test_seam->write_bytes >= 0)
    bytes = std::min(bytes, static_cast<size_t>(_test_seam->write_bytes));
#endif
  const size_t written = fwrite(&stored, 1, bytes, _log_file);
  if (written != sizeof(stored)) {
    // Never append another record after a partial write without repairing the tail.
    close_measurements();
    return false;
  }
  ++_log_count;
  const uint32_t now = RTOS::get_time_ms();
  if (_log_sync_ms == FSYNC_ANCHOR_NONE ||
      now - _log_sync_ms >= CONFIG_TRACKING_FSYNC_INTERVAL_MS) {
    if (!sync_measurements())
      return false;
    _log_sync_ms = now;
  }
  return true;
}

bool StorageService::protect_measurement_log(uint32_t sequence, MeasurementLogInfo &snapshot) {
  if (!is_mounted() || _protected_log != 0 || sequence == 0)
    return false;
  if (sequence == _log_sequence && _log_file != nullptr) {
    if (!sync_measurements())
      return false;
  }
  if (!measurement_log_info(sequence, snapshot))
    return false;
  _protected_log = sequence;
  return true;
}

bool StorageService::clear_measurements() {
  if (!is_mounted() || _protected_log != 0 || !close_measurements())
    return false;
  _log_sequence = 0;
  char path[LOG_PATH_SIZE];
  snprintf(path, sizeof(path), "%s/measures", mount_path());
  DIR *dir = opendir(path);
  if (dir == nullptr)
    return errno == ENOENT;
  bool ok = true;
  while (auto *entry = readdir(dir)) {
    const uint32_t id = log_sequence(entry->d_name);
    if (id != 0) {
      if (!delete_measurement_log(id))
        ok = false;
    }
  }
  closedir(dir);
  return ok;
}

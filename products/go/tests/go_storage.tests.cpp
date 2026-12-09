/**
 * AirGradient Go — StorageService unit tests
 *
 * Covers two tiers independently:
 *
 * Cache tier  — read_cached_field() field extraction: valid values, invalid
 *               sentinels, oldest-first ordering, max_count cap.
 *
 * Route tier  — start/end lifecycle, file naming, append, binary round-trip,
 *               and sleep-resume (point count derived from file size).
 *
 * Route tests use a real POSIX temp directory so fopen/fwrite/stat/mkdir run
 * natively on the host without any ESP-IDF dependency.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <trompeloeil.hpp>
#include <trompeloeil/mock.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "go_storage.h"
#include "hal/payload_cache_storage.h"
#include "nand_storage.h"
#include "rtos.h"
#include "services/payload_cache.h"

// ============================================================================
// FakeRTOS — virtual clock for tests that exercise the durability budget.
//
// `append_route_point()` calls `RTOS::get_time_ms()`, so every test in this
// translation unit needs a valid RTOS singleton installed. The fake reads
// 0 by default; tests that exercise the fsync cadence call advance() to
// move the virtual clock forward.
// ============================================================================

class FakeRTOS : public RTOS {
public:
  void delay_ms_impl(uint32_t /*ms*/) override {}
  uint64_t get_time_ms_impl() override { return _now_ms; }

  void set(uint64_t now_ms) { _now_ms = now_ms; }
  void advance(uint64_t delta_ms) { _now_ms += delta_ms; }

private:
  uint64_t _now_ms = 0;
};

static FakeRTOS s_fake_rtos;

struct GlobalSetup {
  GlobalSetup() { RTOS::set_instance(&s_fake_rtos); }
  ~GlobalSetup() { RTOS::set_instance(nullptr); }
};

static GlobalSetup s_global_setup;

// ============================================================================
// MockNandStorage — for testing init() failure paths
// ============================================================================

class MockNandStorage : public trompeloeil::mock_interface<NandStorage> {
public:
  IMPLEMENT_MOCK0(init);
  IMPLEMENT_MOCK0(deinit);
  IMPLEMENT_MOCK0(format);
  IMPLEMENT_CONST_MOCK0(is_mounted);
  IMPLEMENT_CONST_MOCK0(mount_path);
};

// ============================================================================
// FakeNandStorage — simple concrete stub for route-tier tests.
//
// Always reports mounted and returns the path supplied at construction.
// Avoids trompeloeil complexity for tests that only care about file I/O
// behaviour, not about how many times the NandStorage methods are called.
// ============================================================================

class FakeNandStorage : public NandStorage {
public:
  explicit FakeNandStorage(const char *path) : _path(path) {}

  bool init() override { return true; }
  void deinit() override {}
  bool format() override { return true; }
  bool is_mounted() const override { return true; }
  const char *mount_path() const override { return _path; }

private:
  const char *_path;
};

// ============================================================================
// StubPayloadCacheStorage
//
// Silent in-memory stub — load() always signals "no saved state" so the cache
// starts empty; save() silently succeeds.  Avoids per-test mock wiring noise
// for tests that only care about read_cached_field() behaviour.
// ============================================================================

class StubPayloadCacheStorage : public PayloadCacheStorage {
public:
  bool load(PayloadCacheStorageData &) override { return false; }
  bool save(const PayloadCacheStorageData &) override { return true; }
  bool clear() override { return true; }
};

// ============================================================================
// TempDir
//
// RAII helper that creates a unique temp directory via mkdtemp() and removes
// it (recursively) in the destructor.
// ============================================================================

struct TempDir {
  char path[256];

  TempDir() {
    std::snprintf(path, sizeof(path), "/tmp/go_storage_test_XXXXXX");
    REQUIRE(mkdtemp(path) != nullptr);
  }

  ~TempDir() { std::filesystem::remove_all(path); }

  // Returns the full path to a file under this directory.
  std::string operator/(const char *rel) const { return std::string(path) + "/" + rel; }
};

// ============================================================================
// Helpers
// ============================================================================

// Build a MeasuresAGo with distinct, in-range values seeded from an integer.
static MeasuresAGo make_valid_entry(int seed) {
  MeasuresAGo m{};
  m.temp_hum_a.temperature = static_cast<float>(seed) + 0.1f;   // valid: -40..125
  m.temp_hum_a.humidity = static_cast<float>(seed % 90) + 5.0f; // valid: 0..100
  m.pm_a.pm_01 = static_cast<float>(seed) + 1.0f;               // valid: >= 0
  m.pm_a.pm_25 = static_cast<float>(seed) + 2.0f;
  m.pm_a.pm_10 = static_cast<float>(seed) + 3.0f;
  m.co2.co2 = seed + 400;            // valid: 0..10000
  m.tvoc_nox.tvoc_index = seed + 10; // valid: >= 0
  m.tvoc_nox.nox_index = seed + 20;
  // fill remaining PMData sub-fields to valid (>= 0)
  m.pm_a.pm_01_sp = m.pm_a.pm_25_sp = m.pm_a.pm_10_sp = 0.0f;
  m.pm_a.pm_03_pc = m.pm_a.pm_05_pc = m.pm_a.pm_01_pc = 0.0f;
  m.pm_a.pm_25_pc = m.pm_a.pm_5_pc = m.pm_a.pm_10_pc = 0.0f;
  m.tvoc_nox.tvoc_raw = seed + 50;
  m.tvoc_nox.nox_raw = seed + 60;
  return m;
}

// Build an entry where every field carries an invalid sentinel value.
static MeasuresAGo make_invalid_entry() {
  MeasuresAGo m{};
  m.temp_hum_a.temperature = MeasuresInvalid::TEMPERATURE;          // -1000
  m.temp_hum_a.humidity = MeasuresInvalid::HUMIDITY;                // -1
  m.pm_a.pm_01 = m.pm_a.pm_25 = m.pm_a.pm_10 = MeasuresInvalid::PM; // -1
  m.pm_a.pm_01_sp = m.pm_a.pm_25_sp = m.pm_a.pm_10_sp = MeasuresInvalid::PM;
  m.pm_a.pm_03_pc = m.pm_a.pm_05_pc = m.pm_a.pm_01_pc = MeasuresInvalid::PM;
  m.pm_a.pm_25_pc = m.pm_a.pm_5_pc = m.pm_a.pm_10_pc = MeasuresInvalid::PM;
  m.co2.co2 = MeasuresInvalid::CO2;              // -1
  m.tvoc_nox.tvoc_index = MeasuresInvalid::TVOC; // -1
  m.tvoc_nox.tvoc_raw = MeasuresInvalid::TVOC;
  m.tvoc_nox.nox_index = MeasuresInvalid::NOX; // -1
  m.tvoc_nox.nox_raw = MeasuresInvalid::NOX;
  return m;
}

// Build a minimal RoutePoint with identifiable values for binary verification.
static RoutePoint make_route_point(int seed) {
  RoutePoint p{};
  p.timestamp = static_cast<time_t>(1000 + seed);
  p.gps.position.latitude = static_cast<double>(seed);
  p.gps.position.longitude = static_cast<double>(seed) + 0.5;
  p.gps.altitude_m = static_cast<float>(seed) + 100.0f;
  p.gps.fix.fix_type = GpsFixType::Fix3D;
  p.sensors = make_valid_entry(seed);
  return p;
}

// ============================================================================
// TEST CASE 1 — Cache: read_cached_field field extraction
// ============================================================================

TEST_CASE("Cache: read_cached_field field extraction", "[StorageService][cache]") {
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  MockNandStorage mock_nand;
  StorageService svc(cache, mock_nand);

  static constexpr uint16_t BUF = 16;
  float out[BUF] = {};

  SECTION("empty cache returns 0") { CHECK(svc.read_cached_field(CacheField::CO2, out, BUF) == 0); }

  SECTION("Temperature: valid readings oldest-first") {
    svc.cache_measurement(make_valid_entry(10)); // temp = 10.1
    svc.cache_measurement(make_valid_entry(20)); // temp = 20.1
    svc.cache_measurement(make_valid_entry(30)); // temp = 30.1

    const uint16_t n = svc.read_cached_field(CacheField::Temperature, out, BUF);

    REQUIRE(n == 3);
    CHECK(out[0] == Catch::Approx(10.1f));
    CHECK(out[1] == Catch::Approx(20.1f));
    CHECK(out[2] == Catch::Approx(30.1f));
  }

  SECTION("Temperature: invalid entry writes MeasuresInvalid::TEMPERATURE") {
    svc.cache_measurement(make_invalid_entry());

    const uint16_t n = svc.read_cached_field(CacheField::Temperature, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(MeasuresInvalid::TEMPERATURE));
  }

  SECTION("Humidity: valid entry") {
    svc.cache_measurement(make_valid_entry(5)); // humidity = (5 % 90) + 5 = 10.0

    const uint16_t n = svc.read_cached_field(CacheField::Humidity, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(10.0f));
  }

  SECTION("Humidity: invalid entry writes MeasuresInvalid::HUMIDITY") {
    svc.cache_measurement(make_invalid_entry());

    const uint16_t n = svc.read_cached_field(CacheField::Humidity, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(MeasuresInvalid::HUMIDITY));
  }

  SECTION("PM01: valid entry") {
    svc.cache_measurement(make_valid_entry(7)); // pm_01 = 8.0

    const uint16_t n = svc.read_cached_field(CacheField::PM01, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(8.0f));
  }

  SECTION("PM25: valid entry") {
    svc.cache_measurement(make_valid_entry(7)); // pm_25 = 9.0

    const uint16_t n = svc.read_cached_field(CacheField::PM25, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(9.0f));
  }

  SECTION("PM10: valid entry") {
    svc.cache_measurement(make_valid_entry(7)); // pm_10 = 10.0

    const uint16_t n = svc.read_cached_field(CacheField::PM10, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(10.0f));
  }

  SECTION("PM01: invalid entry writes MeasuresInvalid::PM") {
    svc.cache_measurement(make_invalid_entry());

    const uint16_t n = svc.read_cached_field(CacheField::PM01, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(MeasuresInvalid::PM));
  }

  SECTION("CO2: valid entry cast to float") {
    svc.cache_measurement(make_valid_entry(10)); // co2 = 410

    const uint16_t n = svc.read_cached_field(CacheField::CO2, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(410.0f));
  }

  SECTION("CO2: invalid entry writes float(MeasuresInvalid::CO2)") {
    svc.cache_measurement(make_invalid_entry());

    const uint16_t n = svc.read_cached_field(CacheField::CO2, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(static_cast<float>(MeasuresInvalid::CO2)));
  }

  SECTION("TvocIndex: valid entry cast to float") {
    svc.cache_measurement(make_valid_entry(10)); // tvoc_index = 20

    const uint16_t n = svc.read_cached_field(CacheField::TvocIndex, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(20.0f));
  }

  SECTION("TvocIndex: invalid entry writes float(MeasuresInvalid::TVOC)") {
    svc.cache_measurement(make_invalid_entry());

    const uint16_t n = svc.read_cached_field(CacheField::TvocIndex, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(static_cast<float>(MeasuresInvalid::TVOC)));
  }

  SECTION("NoxIndex: valid entry cast to float") {
    svc.cache_measurement(make_valid_entry(10)); // nox_index = 30

    const uint16_t n = svc.read_cached_field(CacheField::NoxIndex, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(30.0f));
  }

  SECTION("NoxIndex: invalid entry writes float(MeasuresInvalid::NOX)") {
    svc.cache_measurement(make_invalid_entry());

    const uint16_t n = svc.read_cached_field(CacheField::NoxIndex, out, BUF);

    REQUIRE(n == 1);
    CHECK(out[0] == Catch::Approx(static_cast<float>(MeasuresInvalid::NOX)));
  }

  SECTION("mixed valid and invalid entries: each slot independently correct") {
    svc.cache_measurement(make_valid_entry(5));  // temp = 5.1
    svc.cache_measurement(make_invalid_entry()); // temp = MeasuresInvalid::TEMPERATURE
    svc.cache_measurement(make_valid_entry(15)); // temp = 15.1

    const uint16_t n = svc.read_cached_field(CacheField::Temperature, out, BUF);

    REQUIRE(n == 3);
    CHECK(out[0] == Catch::Approx(5.1f));
    CHECK(out[1] == Catch::Approx(MeasuresInvalid::TEMPERATURE));
    CHECK(out[2] == Catch::Approx(15.1f));
  }

  SECTION("max_count caps output to requested size") {
    for (int i = 0; i < 5; ++i) {
      svc.cache_measurement(make_valid_entry(i * 10));
    }

    const uint16_t n = svc.read_cached_field(CacheField::CO2, out, 3);

    REQUIRE(n == 3);
    // Only first 3 entries written — verify seed 0, 10, 20
    CHECK(out[0] == Catch::Approx(400.0f));
    CHECK(out[1] == Catch::Approx(410.0f));
    CHECK(out[2] == Catch::Approx(420.0f));
  }
}

// ============================================================================
// TEST CASE 2 — Route: init
// ============================================================================

TEST_CASE("Route: init", "[StorageService][route]") {
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  MockNandStorage mock_nand;
  StorageService svc(cache, mock_nand);

  SECTION("init succeeds when NAND mounts successfully") {
    REQUIRE_CALL(mock_nand, init()).RETURN(true);
    ALLOW_CALL(mock_nand, mount_path()).RETURN("/tmp");

    CHECK(svc.init() == true);
  }

  SECTION("init fails when NAND mount fails") {
    REQUIRE_CALL(mock_nand, init()).RETURN(false);

    CHECK(svc.init() == false);
  }
}

// ============================================================================
// TEST CASE 3 — Route: end_route edge cases
//
// The start / failure / already-active semantics are covered by the
// "Route: create_route / resume_route / route_file_exists" TEST_CASE
// further down.
// ============================================================================

TEST_CASE("Route: end_route edge cases", "[StorageService][route]") {
  TempDir tmp;
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  FakeNandStorage fake_nand(tmp.path);
  StorageService svc(cache, fake_nand);

  SECTION("end_route closes file: is_route_active false, counts reset") {
    REQUIRE(svc.create_route(12345));
    svc.end_route();

    CHECK_FALSE(svc.is_route_active());
    CHECK(svc.current_route_point_count() == 0);
  }

  SECTION("end_route with no active route is a no-op") {
    CHECK_FALSE(svc.is_route_active());
    svc.end_route(); // must not crash
    CHECK_FALSE(svc.is_route_active());
  }
}

// ============================================================================
// TEST CASE 4 — Route: append_route_point
// ============================================================================

TEST_CASE("Route: append_route_point", "[StorageService][route]") {
  TempDir tmp;
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  FakeNandStorage fake_nand(tmp.path);
  StorageService svc(cache, fake_nand);

  SECTION("append returns false when no route is active") {
    CHECK_FALSE(svc.append_route_point(make_route_point(0)));
  }

  SECTION("single append increments point count to 1") {
    REQUIRE(svc.create_route(11111));

    CHECK(svc.append_route_point(make_route_point(1)));
    CHECK(svc.current_route_point_count() == 1);

    svc.end_route();
  }

  SECTION("multiple appends accumulate the count correctly") {
    REQUIRE(svc.create_route(22222));

    for (int i = 0; i < 5; ++i) {
      REQUIRE(svc.append_route_point(make_route_point(i)));
      CHECK(svc.current_route_point_count() == static_cast<uint32_t>(i + 1));
    }

    svc.end_route();
  }

  SECTION("fix loss clears stored coordinates until a valid fix returns") {
    constexpr uint32_t SESSION_ID = 33333;
    RoutePoint first = make_route_point(7);
    first.gps.fix.fix_type = GpsFixType::Fix2D;
    RoutePoint lost = make_route_point(8);
    lost.gps.position = first.gps.position;
    lost.gps.altitude_m = first.gps.altitude_m;
    lost.gps.fix.fix_type = GpsFixType::NoFix;
    lost.gps.fix.satellite_count = 3;
    lost.battery_percentage = 75.0f;
    const RoutePoint regained = make_route_point(9);

    REQUIRE(svc.create_route(SESSION_ID));
    REQUIRE(svc.append_route_point(first));
    REQUIRE(svc.append_route_point(lost));
    REQUIRE(svc.append_route_point(regained));
    CHECK(svc.current_route_point_count() == 3);
    REQUIRE(svc.end_route());

    const std::string path = tmp / "routes/route_33333.bin";
    FILE *f = fopen(path.c_str(), "rb");
    REQUIRE(f != nullptr);
    RoutePoint points[3]{};
    const size_t count = fread(points, sizeof(RoutePoint), 3, f);
    fclose(f);
    REQUIRE(count == 3);

    CHECK(points[0].gps.fix.fix_type == GpsFixType::Fix2D);
    CHECK(points[0].gps.position.latitude == first.gps.position.latitude);
    CHECK(points[0].gps.position.longitude == first.gps.position.longitude);
    CHECK(points[0].gps.altitude_m == first.gps.altitude_m);

    CHECK(points[1].gps.fix.fix_type == GpsFixType::NoFix);
    CHECK(points[1].gps.position.latitude == GPS_LATITUDE_INVALID);
    CHECK(points[1].gps.position.longitude == GPS_LONGITUDE_INVALID);
    CHECK(points[1].gps.altitude_m == GPS_ALTITUDE_INVALID);
    CHECK(points[1].gps.fix.satellite_count == lost.gps.fix.satellite_count);
    CHECK(points[1].timestamp == lost.timestamp);
    CHECK(points[1].sensors.temp_hum_a.temperature == lost.sensors.temp_hum_a.temperature);
    CHECK(points[1].sensors.temp_hum_a.humidity == lost.sensors.temp_hum_a.humidity);
    CHECK(points[1].sensors.pm_a.pm_25 == lost.sensors.pm_a.pm_25);
    CHECK(points[1].sensors.co2.co2 == lost.sensors.co2.co2);
    CHECK(points[1].battery_percentage == lost.battery_percentage);

    CHECK(points[2].gps.fix.fix_type == GpsFixType::Fix3D);
    CHECK(points[2].gps.position.latitude == regained.gps.position.latitude);
    CHECK(points[2].gps.position.longitude == regained.gps.position.longitude);
    CHECK(points[2].gps.altitude_m == regained.gps.altitude_m);
    CHECK(lost.gps.position.latitude == first.gps.position.latitude);
    CHECK(lost.gps.position.longitude == first.gps.position.longitude);
    CHECK(lost.gps.altitude_m == first.gps.altitude_m);
  }

  SECTION("binary round-trip: written RoutePoints match field-by-field when read back") {
    constexpr uint32_t SESSION_ID = 33333;
    const RoutePoint p0 = make_route_point(7);
    const RoutePoint p1 = make_route_point(42);

    REQUIRE(svc.create_route(SESSION_ID));
    REQUIRE(svc.append_route_point(p0));
    REQUIRE(svc.append_route_point(p1));
    svc.end_route();

    // Reopen the file and read back the raw structs.
    const std::string path = tmp / "routes/route_33333.bin";
    FILE *f = fopen(path.c_str(), "rb");
    REQUIRE(f != nullptr);

    RoutePoint read0{}, read1{};
    REQUIRE(fread(&read0, sizeof(RoutePoint), 1, f) == 1);
    REQUIRE(fread(&read1, sizeof(RoutePoint), 1, f) == 1);
    fclose(f);

    CHECK(read0.timestamp == p0.timestamp);
    CHECK(read0.gps.position.latitude == Catch::Approx(p0.gps.position.latitude));
    CHECK(read0.gps.position.longitude == Catch::Approx(p0.gps.position.longitude));
    CHECK(read0.sensors.co2.co2 == p0.sensors.co2.co2);

    CHECK(read1.timestamp == p1.timestamp);
    CHECK(read1.gps.position.latitude == Catch::Approx(p1.gps.position.latitude));
    CHECK(read1.gps.position.longitude == Catch::Approx(p1.gps.position.longitude));
    CHECK(read1.sensors.co2.co2 == p1.sensors.co2.co2);
  }
}

// ============================================================================
// TEST CASE 5 — Route: sleep resume (resume_route restores file state)
// ============================================================================

TEST_CASE("Route: sleep resume", "[StorageService][route]") {
  TempDir tmp;
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  FakeNandStorage fake_nand(tmp.path);
  StorageService svc(cache, fake_nand);

  SECTION("resume_route opens existing file in append mode; point count restored") {
    // First session: write 3 points.
    REQUIRE(svc.create_route(55555));
    for (int i = 0; i < 3; ++i) {
      REQUIRE(svc.append_route_point(make_route_point(i)));
    }
    svc.end_route();

    // Simulate wake: resume same session.
    REQUIRE(svc.resume_route(55555));

    CHECK(svc.current_route_point_count() == 3);

    svc.end_route();
  }

  SECTION("append after resume continues from restored count") {
    // First session: 3 points.
    REQUIRE(svc.create_route(66666));
    for (int i = 0; i < 3; ++i) {
      REQUIRE(svc.append_route_point(make_route_point(i)));
    }
    svc.end_route();

    // Resume and append 2 more.
    REQUIRE(svc.resume_route(66666));
    REQUIRE(svc.append_route_point(make_route_point(10)));
    REQUIRE(svc.append_route_point(make_route_point(11)));

    CHECK(svc.current_route_point_count() == 5);

    svc.end_route();
  }

  SECTION("full N+M cycle: file on disk contains N+M RoutePoints") {
    constexpr uint32_t SESSION_ID = 77777;
    const RoutePoint p0 = make_route_point(1);
    const RoutePoint p1 = make_route_point(2);
    const RoutePoint p2 = make_route_point(3); // written in second boot

    // First boot: write 2 points.
    REQUIRE(svc.create_route(SESSION_ID));
    REQUIRE(svc.append_route_point(p0));
    REQUIRE(svc.append_route_point(p1));
    svc.end_route();

    // Second boot (resume): write 1 more point.
    REQUIRE(svc.resume_route(SESSION_ID));
    REQUIRE(svc.append_route_point(p2));
    svc.end_route();

    // Verify file contains exactly 3 RoutePoints.
    const std::string path = tmp / "routes/route_77777.bin";
    FILE *f = fopen(path.c_str(), "rb");
    REQUIRE(f != nullptr);

    RoutePoint pts[3]{};
    REQUIRE(fread(pts, sizeof(RoutePoint), 3, f) == 3);
    // No fourth point should exist.
    RoutePoint extra{};
    CHECK(fread(&extra, sizeof(RoutePoint), 1, f) == 0);
    fclose(f);

    CHECK(pts[0].timestamp == p0.timestamp);
    CHECK(pts[1].timestamp == p1.timestamp);
    CHECK(pts[2].timestamp == p2.timestamp);
  }
}

// ============================================================================
// TEST CASE 6 - Clear data helpers
// ============================================================================

TEST_CASE("Storage clear helpers", "[StorageService][clear]") {
  TempDir tmp;
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  FakeNandStorage fake_nand(tmp.path);
  StorageService svc(cache, fake_nand);

  SECTION("clear_cache removes all cached measurements") {
    svc.cache_measurement(make_valid_entry(1));
    svc.cache_measurement(make_valid_entry(2));
    REQUIRE(svc.cached_count() == 2);

    svc.clear_cache();

    CHECK(svc.cached_count() == 0);
  }

  SECTION("clear_routes deletes all files under the routes directory") {
    REQUIRE(svc.create_route(12345));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    svc.end_route();

    REQUIRE(svc.create_route(23456));
    REQUIRE(svc.append_route_point(make_route_point(2)));
    svc.end_route();

    REQUIRE(std::filesystem::exists(tmp / "routes/route_12345.bin"));
    REQUIRE(std::filesystem::exists(tmp / "routes/route_23456.bin"));

    REQUIRE(svc.clear_routes());

    CHECK_FALSE(std::filesystem::exists(tmp / "routes/route_12345.bin"));
    CHECK_FALSE(std::filesystem::exists(tmp / "routes/route_23456.bin"));
  }

  SECTION("clear_routes succeeds when the routes directory does not exist") {
    CHECK(svc.clear_routes());
  }
}

// ============================================================================
// TEST CASE — Route: create_route / resume_route / route_file_exists
// ============================================================================

TEST_CASE("Route: create_route / resume_route / route_file_exists",
          "[StorageService][route][api-split]") {
  TempDir tmp;
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  FakeNandStorage fake_nand(tmp.path);
  StorageService svc(cache, fake_nand);

  SECTION("create_route opens a fresh file when none exists") {
    CHECK_FALSE(svc.is_route_active());
    REQUIRE(svc.create_route(12345));

    CHECK(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 12345);
    CHECK(svc.current_route_point_count() == 0);
    CHECK(std::filesystem::exists(tmp / "routes/route_12345.bin"));

    svc.end_route();
  }

  SECTION("create_route refuses to truncate an existing file") {
    // Pre-populate a session file.
    REQUIRE(svc.create_route(33333));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    svc.end_route();

    // Same session_id — create_route must refuse so the existing file is
    // not silently truncated. Post-condition: no route active, ids zero.
    CHECK_FALSE(svc.create_route(33333));
    CHECK_FALSE(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 0);
    CHECK(svc.current_route_point_count() == 0);

    // Existing file is intact (one full RoutePoint).
    const std::string path = tmp / "routes/route_33333.bin";
    struct stat st{};
    REQUIRE(::stat(path.c_str(), &st) == 0);
    CHECK(static_cast<size_t>(st.st_size) == sizeof(RoutePoint));
  }

  SECTION("create_route returns false when NAND is not mounted") {
    MockNandStorage unmounted;
    REQUIRE_CALL(unmounted, is_mounted()).RETURN(false);
    StubPayloadCacheStorage stub2;
    PayloadCache cache2(stub2, 16);
    StorageService svc2(cache2, unmounted);

    CHECK_FALSE(svc2.create_route(12345));
    CHECK_FALSE(svc2.is_route_active());
    CHECK(svc2.current_route_session_id() == 0);
  }

  SECTION("create_route returns false when a route is already active and leaves it untouched") {
    REQUIRE(svc.create_route(11111));
    CHECK(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 11111);

    CHECK_FALSE(svc.create_route(22222));

    // Active route from the first call must be intact.
    CHECK(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 11111);

    svc.end_route();
  }

  SECTION("resume_route opens an existing file and restores the point count") {
    // Seed a session with three points.
    REQUIRE(svc.create_route(55555));
    for (int i = 0; i < 3; ++i) {
      REQUIRE(svc.append_route_point(make_route_point(i)));
    }
    svc.end_route();

    REQUIRE(svc.resume_route(55555));
    CHECK(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 55555);
    CHECK(svc.current_route_point_count() == 3);

    svc.end_route();
  }

  SECTION("resume_route fails when the file does not exist") {
    CHECK_FALSE(svc.resume_route(42424));
    CHECK_FALSE(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 0);
    CHECK(svc.current_route_point_count() == 0);
  }

  SECTION("resume_route returns false when a route is already active and leaves it untouched") {
    // Seed a file we could resume.
    REQUIRE(svc.create_route(55555));
    svc.end_route();

    // Open a different session, then try to resume — should refuse.
    REQUIRE(svc.create_route(66666));
    CHECK(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 66666);

    CHECK_FALSE(svc.resume_route(55555));

    CHECK(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 66666);

    svc.end_route();
  }

  SECTION("route_file_exists reports true after create_route + end_route") {
    CHECK_FALSE(svc.route_file_exists(77777));

    REQUIRE(svc.create_route(77777));
    svc.end_route();

    CHECK(svc.route_file_exists(77777));
    CHECK_FALSE(svc.route_file_exists(77778));
  }

  SECTION("route_file_exists returns false when NAND is not mounted") {
    MockNandStorage unmounted;
    REQUIRE_CALL(unmounted, is_mounted()).RETURN(false);
    StubPayloadCacheStorage stub2;
    PayloadCache cache2(stub2, 16);
    StorageService svc2(cache2, unmounted);

    CHECK_FALSE(svc2.route_file_exists(12345));
  }

  SECTION("resume_route truncates a torn trailing record and keeps the rest intact") {
    constexpr uint32_t SESSION_ID = 80808;
    const std::string path = tmp / "routes/route_80808.bin";

    // Seed the routes directory and lay down 3 full RoutePoints + a torn tail.
    REQUIRE(svc.create_route(SESSION_ID));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    REQUIRE(svc.append_route_point(make_route_point(2)));
    REQUIRE(svc.append_route_point(make_route_point(3)));
    svc.end_route();

    // Append a half-record manually to simulate a power cut mid-fwrite.
    constexpr size_t TORN_BYTES = sizeof(RoutePoint) / 2;
    FILE *fp = fopen(path.c_str(), "ab");
    REQUIRE(fp != nullptr);
    std::vector<uint8_t> garbage(TORN_BYTES, 0xAA);
    REQUIRE(fwrite(garbage.data(), 1, TORN_BYTES, fp) == TORN_BYTES);
    fclose(fp);

    {
      struct stat st{};
      REQUIRE(::stat(path.c_str(), &st) == 0);
      REQUIRE(static_cast<size_t>(st.st_size) == 3 * sizeof(RoutePoint) + TORN_BYTES);
    }

    // Resume: the torn tail must be dropped to the nearest record boundary.
    REQUIRE(svc.resume_route(SESSION_ID));
    CHECK(svc.is_route_active());
    CHECK(svc.current_route_point_count() == 3);

    // The next append must land on a clean boundary — read the whole file
    // back and verify exactly 4 RoutePoints, no leftover torn bytes.
    REQUIRE(svc.append_route_point(make_route_point(4)));
    svc.end_route();

    struct stat st{};
    REQUIRE(::stat(path.c_str(), &st) == 0);
    CHECK(static_cast<size_t>(st.st_size) == 4 * sizeof(RoutePoint));
  }
}

// ============================================================================
// TEST CASE — Route: durability budget (via StorageTestSeam)
//
// stat() only sees FATFS cache state, not NAND, and libc auto-flushes
// confound size-based cadence assertions.  These tests use the
// `TEST_HOST`-only seam to verify fflush / fsync cadence directly via
// call counts.
// ============================================================================

TEST_CASE("Route: durability budget", "[StorageService][route][durability]") {
  TempDir tmp;
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  FakeNandStorage fake_nand(tmp.path);
  StorageService svc(cache, fake_nand);

  // Each test owns its seam — reset() is implicit via the new instance.
  StorageTestSeam seam{};
  svc.set_test_seam(&seam);
  s_fake_rtos.set(0);

  SECTION("pause close reports sync failure but releases the route") {
    REQUIRE(svc.create_route(40001));
    seam.fsync_return = -1;
    CHECK_FALSE(svc.end_route());
    CHECK_FALSE(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 0);
    CHECK(svc.route_file_exists(40001));
    seam.fsync_return = 0;
    REQUIRE(svc.resume_route(40001));
    CHECK(svc.end_route());
    CHECK(svc.end_route());
  }

  SECTION("pause close reports fflush failure and allows a later resume") {
    REQUIRE(svc.create_route(40001));
    seam.fflush_return = -1;
    CHECK_FALSE(svc.end_route());
    CHECK_FALSE(svc.is_route_active());
    seam.fflush_return = 0;
    CHECK(svc.resume_route(40001));
    CHECK(svc.end_route());
  }

  SECTION("empty-file fsync: create_route flushes + fsyncs before returning") {
    REQUIRE(svc.create_route(40001));
    // Pre-append: counts must already reflect the create-time sync.
    CHECK(seam.fflush_count == 1);
    CHECK(seam.fsync_count == 1);

    svc.end_route();
  }

  SECTION("empty-file fsync failure leaves no half-open route") {
    seam.fsync_return = -1;

    CHECK_FALSE(svc.create_route(40002));

    CHECK_FALSE(svc.is_route_active());
    CHECK(svc.current_route_session_id() == 0);
    CHECK(svc.current_route_point_count() == 0);
  }

  SECTION("first-append fsync: first append after create increments counts again") {
    REQUIRE(svc.create_route(40003));
    REQUIRE(seam.fflush_count == 1);
    REQUIRE(seam.fsync_count == 1);

    // Inside the budget window — would normally not sync — but the
    // first-append guarantee (_last_fsync_ms = 0) forces it.
    REQUIRE(svc.append_route_point(make_route_point(1)));
    CHECK(seam.fflush_count == 2);
    CHECK(seam.fsync_count == 2);

    // A second append inside the same window must NOT cross the budget.
    REQUIRE(svc.append_route_point(make_route_point(2)));
    CHECK(seam.fflush_count == 2);
    CHECK(seam.fsync_count == 2);

    svc.end_route();
  }

  SECTION("first-append fsync for resume_route") {
    REQUIRE(svc.create_route(40004));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    svc.end_route();

    // Reset counts to isolate post-resume behaviour from the seed session.
    seam = {};
    svc.set_test_seam(&seam);

    REQUIRE(svc.resume_route(40004));
    // resume_route() does not sync on open.
    CHECK(seam.fflush_count == 0);
    CHECK(seam.fsync_count == 0);

    // First post-resume append crosses the budget unconditionally.
    REQUIRE(svc.append_route_point(make_route_point(2)));
    CHECK(seam.fflush_count == 1);
    CHECK(seam.fsync_count == 1);

    svc.end_route();
  }

  SECTION("fsync cadence: appends within one budget window do not re-sync; "
          "next sync fires after the window") {
    REQUIRE(svc.create_route(40005));
    // Seed: empty-file sync (counts == 1) + first-append sync (counts == 2).
    REQUIRE(svc.append_route_point(make_route_point(1)));
    REQUIRE(seam.fsync_count == 2);

    // N further appends inside the same window — no new syncs.
    for (int i = 0; i < 5; ++i) {
      s_fake_rtos.advance(CONFIG_TRACKING_FSYNC_INTERVAL_MS / 10); // well under budget
      REQUIRE(svc.append_route_point(make_route_point(i + 10)));
    }
    CHECK(seam.fsync_count == 2);

    // Cross the window — next append must sync.
    s_fake_rtos.advance(CONFIG_TRACKING_FSYNC_INTERVAL_MS);
    REQUIRE(svc.append_route_point(make_route_point(99)));
    CHECK(seam.fflush_count == 3);
    CHECK(seam.fsync_count == 3);

    svc.end_route();
  }

  SECTION("fsync failure: append returns false AND the anchor is preserved") {
    REQUIRE(svc.create_route(40006));
    // Burn the first-append sync.
    REQUIRE(svc.append_route_point(make_route_point(1)));
    REQUIRE(seam.fsync_count == 2);

    // Advance past the budget so the next append crosses the threshold,
    // then make the sync fail.
    s_fake_rtos.advance(CONFIG_TRACKING_FSYNC_INTERVAL_MS + 100);
    seam.fsync_return = -1;
    CHECK_FALSE(svc.append_route_point(make_route_point(2)));

    // The anchor must NOT have advanced — the next budget crossing
    // should still fire as if no prior sync occurred. Re-arm by
    // clearing the failure, advance the clock again, and observe.
    seam.fsync_return = 0;
    s_fake_rtos.advance(CONFIG_TRACKING_FSYNC_INTERVAL_MS + 100);
    REQUIRE(svc.append_route_point(make_route_point(3)));
    // first-append (1) + create-time (1) + failed sync (1) + recovery (1)
    // = 4 fsync calls.
    CHECK(seam.fsync_count == 4);

    svc.end_route();
  }

  SECTION("update-on-success: _last_fsync_ms advances to virtual now on success") {
    REQUIRE(svc.create_route(40007));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    const int after_first_sync = seam.fsync_count;

    // Cross the budget twice in a row and verify the second crossing
    // *does* sync (i.e. the anchor was updated to the moment of the
    // first crossing, not left at zero).
    s_fake_rtos.advance(CONFIG_TRACKING_FSYNC_INTERVAL_MS + 100);
    REQUIRE(svc.append_route_point(make_route_point(2)));
    CHECK(seam.fsync_count == after_first_sync + 1);

    // Inside one window of the previous sync — must NOT sync.
    s_fake_rtos.advance(CONFIG_TRACKING_FSYNC_INTERVAL_MS / 4);
    REQUIRE(svc.append_route_point(make_route_point(3)));
    CHECK(seam.fsync_count == after_first_sync + 1);

    svc.end_route();
  }

  SECTION("end_route always flushes + syncs regardless of budget state") {
    REQUIRE(svc.create_route(40008));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    const int before_end_flush = seam.fflush_count;
    const int before_end_sync = seam.fsync_count;

    svc.end_route();

    CHECK(seam.fflush_count == before_end_flush + 1);
    CHECK(seam.fsync_count == before_end_sync + 1);
  }
}

// ============================================================================
// TEST CASE — Route: on-demand point count
// ============================================================================

TEST_CASE("Route: on-demand point count", "[StorageService][route][point-count]") {
  TempDir tmp;
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  FakeNandStorage fake_nand(tmp.path);
  StorageService svc(cache, fake_nand);
  constexpr uint32_t SESSION_ID = 12345;
  constexpr uint32_t UNCHANGED_COUNT = 99;
  uint32_t count = UNCHANGED_COUNT;
  s_fake_rtos.set(0);

  SECTION("empty open and closed sessions succeed with zero") {
    REQUIRE(svc.create_route(SESSION_ID));
    CHECK(svc.try_get_session_point_count(SESSION_ID, count));
    CHECK(count == 0);
    REQUIRE(svc.end_route());
    count = UNCHANGED_COUNT;
    CHECK(svc.try_get_session_point_count(SESSION_ID, count));
    CHECK(count == 0);
  }

  SECTION("missing file fails without changing output or creating files") {
    CHECK_FALSE(svc.try_get_session_point_count(SESSION_ID, count));
    CHECK(count == UNCHANGED_COUNT);
    CHECK_FALSE(std::filesystem::exists(tmp / "routes"));
  }

  SECTION("unmounted NAND preserves output even with a matching writer") {
    MockNandStorage nand;
    bool mounted = true;
    ALLOW_CALL(nand, is_mounted()).LR_RETURN(mounted);
    ALLOW_CALL(nand, mount_path()).LR_RETURN(tmp.path);
    StorageService mounted_svc(cache, nand);
    REQUIRE(mounted_svc.create_route(SESSION_ID));
    REQUIRE(mounted_svc.append_route_point(make_route_point(1)));
    mounted = false;

    CHECK_FALSE(mounted_svc.try_get_session_point_count(SESSION_ID, count));
    CHECK(count == UNCHANGED_COUNT);
    REQUIRE(mounted_svc.end_route());
    CHECK_FALSE(mounted_svc.try_get_session_point_count(SESSION_ID, count));
    CHECK(count == UNCHANGED_COUNT);
  }

  SECTION("active writer includes buffered points without flushing or syncing") {
    REQUIRE(svc.create_route(SESSION_ID));
    REQUIRE(svc.append_route_point(make_route_point(1))); // First append syncs.
    REQUIRE(svc.append_route_point(make_route_point(2))); // Inside the sync budget.
    const std::string path = tmp / "routes/route_12345.bin";
    const auto size_before = std::filesystem::file_size(path);
    REQUIRE(size_before == sizeof(RoutePoint));
    REQUIRE(svc.current_route_point_count() == 2);

    StorageTestSeam seam{};
    svc.set_test_seam(&seam);
    CHECK(svc.try_get_session_point_count(SESSION_ID, count));
    CHECK(count == 2);
    CHECK(seam.fflush_count == 0);
    CHECK(seam.fsync_count == 0);
    CHECK(std::filesystem::file_size(path) == size_before);
    CHECK(svc.get_session_point_count(SESSION_ID) == 1);
    CHECK(svc.is_route_active());
    CHECK(svc.current_route_session_id() == SESSION_ID);
    svc.set_test_seam(nullptr);
    REQUIRE(svc.end_route());
  }

  SECTION("paused closed session derives count from file without reopening") {
    REQUIRE(svc.create_route(SESSION_ID));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    REQUIRE(svc.append_route_point(make_route_point(2)));
    REQUIRE(svc.end_route());
    StorageService restored_svc(cache, fake_nand);

    CHECK(restored_svc.try_get_session_point_count(SESSION_ID, count));
    CHECK(count == 2);
    CHECK_FALSE(restored_svc.is_route_active());
    CHECK(restored_svc.current_route_point_count() == 0);
    CHECK(restored_svc.current_route_session_id() == 0);
  }

  SECTION("another session uses its file count while a writer stays open") {
    constexpr uint32_t OTHER_SESSION_ID = 23456;
    REQUIRE(svc.create_route(OTHER_SESSION_ID));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    REQUIRE(svc.end_route());
    REQUIRE(svc.create_route(SESSION_ID));
    REQUIRE(svc.append_route_point(make_route_point(2)));
    REQUIRE(svc.append_route_point(make_route_point(3)));

    StorageTestSeam seam{};
    svc.set_test_seam(&seam);
    CHECK(svc.try_get_session_point_count(OTHER_SESSION_ID, count));
    CHECK(count == 1);
    CHECK_FALSE(svc.try_get_session_point_count(34567, count));
    CHECK(count == 1);
    CHECK(seam.fflush_count == 0);
    CHECK(seam.fsync_count == 0);
    CHECK(svc.is_route_active());
    CHECK(svc.current_route_session_id() == SESSION_ID);
    CHECK(svc.current_route_point_count() == 2);
    svc.set_test_seam(nullptr);
    REQUIRE(svc.end_route());
  }

  SECTION("torn trailing bytes are excluded without truncating the file") {
    REQUIRE(svc.create_route(SESSION_ID));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    REQUIRE(svc.end_route());
    const std::string path = tmp / "routes/route_12345.bin";
    constexpr size_t TORN_SIZE = sizeof(RoutePoint) + sizeof(RoutePoint) / 2;
    std::filesystem::resize_file(path, TORN_SIZE);

    CHECK(svc.try_get_session_point_count(SESSION_ID, count));
    CHECK(count == 1);
    CHECK(std::filesystem::file_size(path) == TORN_SIZE);
    CHECK_FALSE(svc.is_route_active());
  }
}

TEST_CASE("Route: complete writes count despite sync failure",
          "[StorageService][route][durability][point-count]") {
  TempDir tmp;
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  FakeNandStorage fake_nand(tmp.path);
  StorageService svc(cache, fake_nand);
  StorageTestSeam seam{};
  svc.set_test_seam(&seam);
  s_fake_rtos.set(0);
  constexpr uint32_t SESSION_ID = 12345;
  REQUIRE(svc.create_route(SESSION_ID));
  REQUIRE(svc.append_route_point(make_route_point(1)));
  REQUIRE(svc.current_route_point_count() == 1);
  s_fake_rtos.advance(CONFIG_TRACKING_FSYNC_INTERVAL_MS);

  SECTION("fflush failure") { seam.fflush_return = -1; }
  SECTION("fsync failure") { seam.fsync_return = -1; }

  CHECK_FALSE(svc.append_route_point(make_route_point(2)));
  CHECK(svc.current_route_point_count() == 2);
  const int flush_count = seam.fflush_count;
  const int sync_count = seam.fsync_count;
  uint32_t count = 0;
  CHECK(svc.try_get_session_point_count(SESSION_ID, count));
  CHECK(count == 2);
  CHECK(seam.fflush_count == flush_count);
  CHECK(seam.fsync_count == sync_count);
  CHECK(svc.is_route_active());
  svc.set_test_seam(nullptr);
  REQUIRE(svc.end_route());
}

// ============================================================================
// TEST CASE 7 — Route: session_count and list_sessions
// ============================================================================

TEST_CASE("Route: session_count and list_sessions", "[StorageService][route]") {
  TempDir tmp;
  StubPayloadCacheStorage stub_storage;
  PayloadCache cache(stub_storage, 16);
  FakeNandStorage fake_nand(tmp.path);
  StorageService svc(cache, fake_nand);

  SECTION("session_count returns 0 when no routes directory exists") {
    CHECK(svc.session_count() == 0);
  }

  SECTION("session_count returns 0 when routes directory is empty") {
    // Create the routes directory but no files
    std::filesystem::create_directories(tmp / "routes");
    CHECK(svc.session_count() == 0);
  }

  SECTION("session_count returns correct count after creating sessions") {
    REQUIRE(svc.create_route(10001));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    svc.end_route();

    REQUIRE(svc.create_route(10002));
    REQUIRE(svc.append_route_point(make_route_point(2)));
    svc.end_route();

    REQUIRE(svc.create_route(10003));
    REQUIRE(svc.append_route_point(make_route_point(3)));
    svc.end_route();

    CHECK(svc.session_count() == 3);
  }

  SECTION("session_count returns 0 when NAND is not mounted") {
    MockNandStorage unmounted_nand;
    REQUIRE_CALL(unmounted_nand, is_mounted()).RETURN(false);
    StubPayloadCacheStorage stub2;
    PayloadCache cache2(stub2, 16);
    StorageService svc2(cache2, unmounted_nand);

    CHECK(svc2.session_count() == 0);
  }

  SECTION("list_sessions returns sorted session IDs") {
    // Create sessions in non-sorted order
    REQUIRE(svc.create_route(10003));
    svc.end_route();
    REQUIRE(svc.create_route(10001));
    svc.end_route();
    REQUIRE(svc.create_route(10002));
    svc.end_route();

    uint32_t ids[4] = {};
    uint16_t count = svc.list_sessions(ids, 4);

    REQUIRE(count == 3);
    CHECK(ids[0] == 10001);
    CHECK(ids[1] == 10002);
    CHECK(ids[2] == 10003);
  }

  SECTION("list_sessions respects max_count") {
    REQUIRE(svc.create_route(10001));
    svc.end_route();
    REQUIRE(svc.create_route(10002));
    svc.end_route();
    REQUIRE(svc.create_route(10003));
    svc.end_route();

    uint32_t ids[2] = {};
    uint16_t count = svc.list_sessions(ids, 2);

    // Should return at most 2 (max_count), though order within the
    // directory scan before sorting is filesystem-dependent
    CHECK(count == 2);
  }

  SECTION("list_sessions returns 0 with nullptr output") {
    REQUIRE(svc.create_route(10001));
    svc.end_route();

    CHECK(svc.list_sessions(nullptr, 10) == 0);
  }

  SECTION("list_sessions returns 0 with zero max_count") {
    REQUIRE(svc.create_route(10001));
    svc.end_route();

    uint32_t ids[1] = {};
    CHECK(svc.list_sessions(ids, 0) == 0);
  }

  SECTION("session_count and list_sessions are consistent") {
    REQUIRE(svc.create_route(10001));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    svc.end_route();

    REQUIRE(svc.create_route(10002));
    REQUIRE(svc.append_route_point(make_route_point(2)));
    svc.end_route();

    uint16_t count = svc.session_count();
    uint32_t ids[10] = {};
    uint16_t listed = svc.list_sessions(ids, 10);

    CHECK(count == listed);
    CHECK(count == 2);
  }

  SECTION("session_count updates after deleting a session") {
    REQUIRE(svc.create_route(10001));
    REQUIRE(svc.append_route_point(make_route_point(1)));
    svc.end_route();

    REQUIRE(svc.create_route(10002));
    REQUIRE(svc.append_route_point(make_route_point(2)));
    svc.end_route();

    CHECK(svc.session_count() == 2);

    REQUIRE(svc.delete_route(10001));

    CHECK(svc.session_count() == 1);

    // Remaining session should be 10002
    uint32_t ids[2] = {};
    uint16_t listed = svc.list_sessions(ids, 2);
    REQUIRE(listed == 1);
    CHECK(ids[0] == 10002);
  }

  SECTION("session_count updates after clear_routes") {
    REQUIRE(svc.create_route(10001));
    svc.end_route();
    REQUIRE(svc.create_route(10002));
    svc.end_route();

    CHECK(svc.session_count() == 2);

    REQUIRE(svc.clear_routes());

    CHECK(svc.session_count() == 0);
  }
}

TEST_CASE("Cache: latest raw measurement handles wraparound and empty history",
          "[StorageService][cache]") {
  StubPayloadCacheStorage stub_storage;
  constexpr uint16_t capacity = 4;
  PayloadCache cache(stub_storage, capacity);
  MockNandStorage mock_nand;
  StorageService svc(cache, mock_nand);
  MeasuresAGo latest{};

  CHECK_FALSE(svc.read_latest_cached_measurement(latest));
  for (int seed = 1; seed <= capacity * 2; ++seed) {
    const auto sample = make_valid_entry(seed);
    svc.cache_measurement(sample);
    REQUIRE(svc.read_latest_cached_measurement(latest));
    CHECK(latest.co2.co2 == sample.co2.co2);
    CHECK(latest.pm_a.pm_25 == sample.pm_a.pm_25);
    CHECK(latest.temp_hum_a.temperature == sample.temp_hum_a.temperature);
  }

  svc.cache_measurement(make_invalid_entry());
  REQUIRE(svc.read_latest_cached_measurement(latest));
  CHECK_FALSE(latest.co2.is_valid());
  CHECK_FALSE(latest.temp_hum_a.is_temp_valid());
  CHECK_FALSE(latest.temp_hum_a.is_hum_valid());
  CHECK_FALSE(latest.pm_a.is_pm_25_valid());

  svc.clear_cache();
  CHECK_FALSE(svc.read_latest_cached_measurement(latest));
}

TEST_CASE("Measurement logs continue across sleep and retain ordering without UTC",
          "[Storage][logs]") {
  TempDir dir;
  FakeNandStorage nand(dir.path);
  StubPayloadCacheStorage backing;
  PayloadCache cache(backing, 16);
  StorageService storage(cache, nand);
  StorageTestSeam seam{};
  seam.free_kb = 8192;
  storage.set_test_seam(&seam);
  REQUIRE(storage.init());
  s_fake_rtos.set(0);
  MeasurementLogRecord record{};
  record.timestamp = 42;
  record.sensors = make_valid_entry(10);
  REQUIRE(storage.append_measurement(record));
  const auto first = storage.current_measurement_log();
  CHECK(first != 0);
  CHECK(seam.fsync_count == 2); // header, first append
  REQUIRE(storage.append_measurement(record));
  CHECK(seam.fsync_count == 2);
  s_fake_rtos.advance(CONFIG_TRACKING_FSYNC_INTERVAL_MS);
  REQUIRE(storage.append_measurement(record));
  CHECK(seam.fsync_count == 3);
  REQUIRE(storage.close_measurements());
  REQUIRE(storage.resume_measurements(first));
  REQUIRE(storage.append_measurement(record));
  REQUIRE(storage.close_measurements());
  MeasurementLogInfo info{};
  REQUIRE(storage.measurement_log_info(first, info));
  CHECK(info.count == 4);
  CHECK(info.first_timestamp == 0);
  MeasurementLogRecord loaded{};
  REQUIRE(storage.read_measurement(first, 3, loaded));
  CHECK(loaded.sensors.pm_a.pm_25 == record.sensors.pm_a.pm_25);
  CHECK(storage.cached_count() == 0); // persistent logs never populate charts
  storage.finish_measurements();
  REQUIRE(storage.append_measurement(record));
  REQUIRE(storage.close_measurements());
  REQUIRE(storage.next_measurement_log(first, info));
  CHECK(info.sequence > first);
  REQUIRE(storage.clear_measurements());
  REQUIRE(storage.append_measurement(record));
  CHECK(storage.current_measurement_log() > info.sequence);
  REQUIRE(storage.close_measurements());
}

TEST_CASE("Measurement logs rotate by count and repair torn tails", "[Storage][logs]") {
  TempDir dir;
  FakeNandStorage nand(dir.path);
  StubPayloadCacheStorage backing;
  PayloadCache cache(backing, 16);
  StorageService storage(cache, nand);
  StorageTestSeam seam{};
  seam.free_kb = 8192;
  storage.set_test_seam(&seam);
  REQUIRE(storage.init());
  MeasurementLogRecord record{};
  record.timestamp = 1737000000;
  for (uint32_t i = 0; i < StorageService::LOG_RECORD_LIMIT; ++i)
    REQUIRE(storage.append_measurement(record));
  const auto first = storage.current_measurement_log();
  REQUIRE(storage.append_measurement(record));
  const auto second = storage.current_measurement_log();
  REQUIRE(second > first);
  REQUIRE(storage.close_measurements());
  MeasurementLogInfo info{};
  REQUIRE(storage.measurement_log_info(second, info));
  CHECK(info.count == 1);
  char filename[64];
  snprintf(filename, sizeof(filename), "measures/log_%010u.bin", second);
  FILE *file = fopen((dir / filename).c_str(), "ab");
  REQUIRE(file != nullptr);
  REQUIRE(fwrite("torn", 4, 1, file) == 1);
  REQUIRE(fclose(file) == 0);
  REQUIRE(storage.resume_measurements(second));
  record.timestamp += 1;
  REQUIRE(storage.append_measurement(record));
  REQUIRE(storage.close_measurements());
  REQUIRE(storage.measurement_log_info(second, info));
  CHECK(info.count == 2);
  CHECK(info.last_timestamp == record.timestamp);
}

TEST_CASE("Measurement exports protect a fixed snapshot and rolling never deletes tracking",
          "[Storage][logs]") {
  TempDir dir;
  FakeNandStorage nand(dir.path);
  StubPayloadCacheStorage backing;
  PayloadCache cache(backing, 16);
  StorageService storage(cache, nand);
  StorageTestSeam seam{};
  seam.free_kb = 8192;
  storage.set_test_seam(&seam);
  REQUIRE(storage.init());
  REQUIRE(storage.create_route(10001));
  REQUIRE(storage.end_route());
  REQUIRE(storage.append_measurement({}));
  const auto first = storage.current_measurement_log();
  MeasurementLogInfo snapshot{};
  REQUIRE(storage.protect_measurement_log(first, snapshot));
  REQUIRE(snapshot.count == 1);
  REQUIRE(storage.append_measurement({}));
  CHECK(snapshot.count == 1);
  storage.finish_measurements();
  REQUIRE_FALSE(storage.delete_measurement_log(first));
  REQUIRE(storage.append_measurement({}));
  const auto second = storage.current_measurement_log();
  storage.finish_measurements();
  seam.free_kb = StorageService::STORAGE_RESERVE_KB;
  CHECK_FALSE(storage.append_measurement({}));
  MeasurementLogInfo info{};
  CHECK(storage.measurement_log_info(first, info));
  CHECK_FALSE(storage.measurement_log_info(second, info));
  CHECK(storage.route_file_exists(10001));
  storage.release_measurement_log();
  REQUIRE(storage.delete_measurement_log(first));
}

TEST_CASE("Measurement log sync failure is reported and file is still closed", "[Storage][logs]") {
  TempDir dir;
  FakeNandStorage nand(dir.path);
  StubPayloadCacheStorage backing;
  PayloadCache cache(backing, 16);
  StorageService storage(cache, nand);
  StorageTestSeam seam{};
  seam.free_kb = 8192;
  storage.set_test_seam(&seam);
  REQUIRE(storage.init());
  REQUIRE(storage.append_measurement({}));
  const auto id = storage.current_measurement_log();
  seam.fsync_return = -1;
  CHECK_FALSE(storage.close_measurements());
  seam.fsync_return = 0;
  REQUIRE(storage.resume_measurements(id));
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.close_measurements());
}

struct LogFixture {
  TempDir dir;
  FakeNandStorage nand{dir.path};
  StubPayloadCacheStorage backing;
  PayloadCache cache{backing, 16};
  StorageService storage{cache, nand};
  StorageTestSeam seam{};
  LogFixture() {
    seam.free_kb = 8192;
    storage.set_test_seam(&seam);
    REQUIRE(storage.init());
    s_fake_rtos.set(0);
  }
  ~LogFixture() { storage.close_measurements(); }
};

TEST_CASE_METHOD(LogFixture, "Logging repairs a failed partial append before retry",
                 "[Storage][logs]") {
  MeasurementLogRecord record{};
  record.timestamp = 1737000000;
  record.sensors = make_valid_entry(20);
  REQUIRE(storage.append_measurement(record));
  const auto sequence = storage.current_measurement_log();
  seam.write_bytes = 13;
  CHECK_FALSE(storage.append_measurement(record));
  seam.write_bytes = -1;
  record.timestamp++;
  REQUIRE(storage.append_measurement(record));
  REQUIRE(storage.close_measurements());
  MeasurementLogInfo info{};
  REQUIRE(storage.measurement_log_info(sequence, info));
  CHECK(info.count == 2);
  CHECK(info.last_timestamp == record.timestamp);
  MeasurementLogRecord loaded{};
  REQUIRE(storage.read_measurement(sequence, 1, loaded));
  CHECK(loaded.sensors.temp_hum_a.temperature == record.sensors.temp_hum_a.temperature);
}

TEST_CASE_METHOD(LogFixture, "Logging recovers damaged counters without replacing existing logs",
                 "[Storage][logs]") {
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.finish_measurements());
  // Even an unreadable log reserves its filename during recovery.
  const auto unreadable = dir / "measures/log_0000000020.bin";
  FILE *file = fopen(unreadable.c_str(), "wb");
  REQUIRE(file != nullptr);
  REQUIRE(fclose(file) == 0);
  const auto counter_path = dir / "measures/sequence.bin";
  SECTION("missing counter") { REQUIRE(std::filesystem::remove(counter_path)); }
  SECTION("corrupt counter") {
    const uint32_t counter[2] = {7, 7};
    file = fopen(counter_path.c_str(), "wb");
    REQUIRE(file != nullptr);
    REQUIRE(fwrite(counter, sizeof(counter), 1, file) == 1);
    REQUIRE(fclose(file) == 0);
  }
  SECTION("truncated counter") { std::filesystem::resize_file(counter_path, 3); }
  REQUIRE(storage.append_measurement({}));
  CHECK(storage.current_measurement_log() == 21);
  CHECK(std::filesystem::file_size(unreadable) == 0);
  MeasurementLogRecord record{};
  REQUIRE(storage.read_measurement(1, 0, record));
  REQUIRE(storage.finish_measurements());
  REQUIRE(storage.clear_measurements());
  REQUIRE(storage.append_measurement({}));
  CHECK(storage.current_measurement_log() == 22);
}

TEST_CASE_METHOD(LogFixture, "Logging does not wrap exhausted identifiers", "[Storage][logs]") {
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.finish_measurements());
  const uint32_t counter[2] = {UINT32_MAX, 0};
  FILE *file = fopen((dir / "measures/sequence.bin").c_str(), "wb");
  REQUIRE(file != nullptr);
  REQUIRE(fwrite(counter, sizeof(counter), 1, file) == 1);
  REQUIRE(fclose(file) == 0);
  CHECK_FALSE(storage.append_measurement({}));
  MeasurementLogInfo info{};
  REQUIRE(storage.next_measurement_log(0, info));
  CHECK(info.sequence == 1);
  CHECK_FALSE(storage.next_measurement_log(1, info));
}

TEST_CASE_METHOD(LogFixture,
                 "Logging recovers after Clear Data removes logs with a damaged counter",
                 "[Storage][logs]") {
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.finish_measurements());
  std::filesystem::resize_file(dir / "measures/sequence.bin", 0);
  REQUIRE(storage.clear_measurements());
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.close_measurements());
  MeasurementLogInfo info{};
  REQUIRE(storage.measurement_log_info(storage.current_measurement_log(), info));
  CHECK(info.count == 1);
}

TEST_CASE_METHOD(LogFixture, "Logging starts a successor for a missing or invalid retained file",
                 "[Storage][logs]") {
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.close_measurements());
  const auto path = dir / "measures/log_0000000001.bin";
  bool missing = false;
  SECTION("missing") {
    missing = true;
    REQUIRE(std::filesystem::remove(path));
  }
  SECTION("short header") { std::filesystem::resize_file(path, 3); }
  SECTION("invalid header") {
    FILE *file = fopen(path.c_str(), "r+b");
    REQUIRE(file != nullptr);
    REQUIRE(fputc(0, file) != EOF);
    REQUIRE(fclose(file) == 0);
  }
  REQUIRE(storage.resume_measurements(1));
  CHECK(storage.current_measurement_log() == 0);
  REQUIRE(storage.append_measurement({}));
  CHECK(storage.current_measurement_log() == 2);
  CHECK(std::filesystem::exists(path) == !missing);
}

TEST_CASE_METHOD(LogFixture, "Logging retries file access failures without allocating another ID",
                 "[Storage][logs]") {
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.close_measurements());
  auto path = dir / "measures/log_0000000001.bin";
  bool counter = false;
  SECTION("log access") {}
  SECTION("counter access") {
    REQUIRE(storage.finish_measurements());
    path = dir / "measures/sequence.bin";
    counter = true;
  }
  const auto saved = dir / "saved.bin";
  std::filesystem::rename(path, saved);
  REQUIRE(std::filesystem::create_directory(path));
  CHECK_FALSE(storage.append_measurement({}));
  CHECK(storage.current_measurement_log() == (counter ? 0 : 1));
  REQUIRE(std::filesystem::remove(path));
  std::filesystem::rename(saved, path);
  REQUIRE(storage.append_measurement({}));
  CHECK(storage.current_measurement_log() == (counter ? 2 : 1));
}

TEST_CASE_METHOD(LogFixture, "Old log headers remain readable without reason metadata",
                 "[Storage][logs]") {
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.close_measurements());
  FILE *file = fopen((dir / "measures/log_0000000001.bin").c_str(), "r+b");
  REQUIRE(file != nullptr);
  const uint32_t old_reason = 4;
  REQUIRE(fseek(file, 16, SEEK_SET) == 0);
  REQUIRE(fwrite(&old_reason, sizeof(old_reason), 1, file) == 1);
  REQUIRE(fclose(file) == 0);
  REQUIRE(storage.resume_measurements(1));
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.close_measurements());
  MeasurementLogInfo info{};
  REQUIRE(storage.measurement_log_info(1, info));
  CHECK(info.count == 2);
}

TEST_CASE_METHOD(LogFixture, "Finishing a log creates no file until append", "[Storage][logs]") {
  REQUIRE(storage.finish_measurements());
  MeasurementLogInfo info{};
  CHECK_FALSE(storage.next_measurement_log(0, info));
  REQUIRE(storage.append_measurement({}));
  const auto first = storage.current_measurement_log();
  REQUIRE(storage.finish_measurements());
  CHECK(storage.current_measurement_log() == 0);
  REQUIRE(storage.next_measurement_log(0, info));
  CHECK(info.sequence == first);
  CHECK_FALSE(storage.next_measurement_log(first, info));
  REQUIRE(storage.append_measurement({}));
  CHECK(storage.current_measurement_log() > first);
}

TEST_CASE_METHOD(LogFixture, "Rolling deletes oldest eligible log and preserves export",
                 "[Storage][logs]") {
  REQUIRE(storage.append_measurement({}));
  MeasurementLogInfo snapshot{};
  REQUIRE(storage.protect_measurement_log(1, snapshot));
  REQUIRE(storage.finish_measurements());
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.finish_measurements());
  REQUIRE(storage.append_measurement({}));
  CHECK_FALSE(storage.delete_measurement_log(3));
  seam.free_kb = StorageService::STORAGE_RESERVE_KB;
  seam.reclaimed_kb = 10;
  REQUIRE(storage.append_measurement({}));
  CHECK(seam.deleted_logs == 1);
  MeasurementLogInfo info{};
  CHECK(storage.measurement_log_info(1, info));
  CHECK_FALSE(storage.measurement_log_info(2, info));
  CHECK(storage.measurement_log_info(3, info));
  CHECK(storage.current_measurement_log() == 4);
  storage.release_measurement_log();
}

TEST_CASE_METHOD(LogFixture, "Export snapshot requires sync and retry preserves append budget",
                 "[Storage][logs]") {
  REQUIRE(storage.append_measurement({}));
  s_fake_rtos.advance(CONFIG_TRACKING_FSYNC_INTERVAL_MS);
  seam.fsync_return = -1;
  CHECK_FALSE(storage.append_measurement({}));
  MeasurementLogInfo snapshot{};
  CHECK_FALSE(storage.protect_measurement_log(1, snapshot));
  const int syncs = seam.fsync_count;
  seam.fsync_return = 0;
  REQUIRE(storage.append_measurement({}));
  CHECK(seam.fsync_count == syncs + 1);
  REQUIRE(storage.protect_measurement_log(1, snapshot));
  CHECK(snapshot.count == 3);
  storage.release_measurement_log();
}

TEST_CASE_METHOD(LogFixture, "Closed log exports require no writes or sync", "[Storage][logs]") {
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.finish_measurements());
  MeasurementLogInfo snapshot{};
  const int syncs = seam.fsync_count;
  seam.fsync_return = -1;
  REQUIRE(storage.protect_measurement_log(1, snapshot));
  CHECK(seam.fsync_count == syncs);
  CHECK(snapshot.count == 1);
  CHECK_FALSE(storage.delete_measurement_log(1));
  storage.release_measurement_log();
  CHECK(storage.delete_measurement_log(1));
}

TEST_CASE_METHOD(LogFixture, "Capacity reporting shares total and free space results",
                 "[Storage][space]") {
  const uint32_t total = storage.total_capacity_kb();
  REQUIRE(total > 8192);
  CHECK(storage.used_kb() == total - 8192);
  seam.free_kb = 0;
  CHECK(storage.total_capacity_kb() == total);
  CHECK(storage.used_kb() == total);
  seam.space_query_ok = false;
  CHECK(storage.total_capacity_kb() == 0);
  CHECK(storage.used_kb() == 0);
}

TEST_CASE_METHOD(LogFixture, "Capacity query failures do not reclaim logs", "[Storage][space]") {
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.finish_measurements());
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.finish_measurements());
  seam.free_kb = 0;
  seam.reclaimed_kb = 10;
  seam.space_query_ok = false;
  CHECK_FALSE(storage.append_measurement({}));
  CHECK(seam.deleted_logs == 0);
  MeasurementLogInfo info{};
  REQUIRE(storage.measurement_log_info(1, info));
  REQUIRE(storage.measurement_log_info(2, info));
  seam.space_query_ok = true;
  REQUIRE(storage.append_measurement({}));
  CHECK(seam.deleted_logs == 1);
  CHECK_FALSE(storage.measurement_log_info(1, info));
  REQUIRE(storage.measurement_log_info(2, info));
}

TEST_CASE("Capacity reporting returns zero for unmounted or unavailable filesystems",
          "[Storage][space]") {
  TempDir dir;
  MockNandStorage nand;
  StubPayloadCacheStorage backing;
  PayloadCache cache(backing, 16);
  StorageService storage(cache, nand);
  SECTION("unmounted") {
    ALLOW_CALL(nand, is_mounted()).RETURN(false);
    FORBID_CALL(nand, mount_path());
    CHECK(storage.total_capacity_kb() == 0);
    CHECK(storage.used_kb() == 0);
  }
  SECTION("filesystem query fails") {
    const auto missing = dir / "missing";
    ALLOW_CALL(nand, is_mounted()).RETURN(true);
    ALLOW_CALL(nand, mount_path()).LR_RETURN(missing.c_str());
    CHECK(storage.total_capacity_kb() == 0);
    CHECK(storage.used_kb() == 0);
  }
}

TEST_CASE_METHOD(LogFixture, "Route writer rejects measurement writes and survives log cleanup",
                 "[Storage][writer]") {
  REQUIRE(storage.append_measurement({}));
  const auto sequence = storage.current_measurement_log();
  REQUIRE(storage.close_measurements());
  REQUIRE(storage.create_route(12345));
  REQUIRE(storage.append_route_point(make_route_point(1)));
  const int syncs = seam.fsync_count;
  CHECK_FALSE(storage.append_measurement({}));
  CHECK_FALSE(storage.resume_measurements(sequence));
  REQUIRE(storage.sync_measurements());
  REQUIRE(storage.close_measurements());
  CHECK(seam.fsync_count == syncs);
  CHECK(storage.current_route_session_id() == 12345);
  CHECK(storage.current_route_point_count() == 1);

  // A closed measurement log can be exported while a route owns the writer.
  seam.fsync_return = -1;
  MeasurementLogInfo snapshot{};
  REQUIRE(storage.protect_measurement_log(sequence, snapshot));
  CHECK(snapshot.count == 1);
  CHECK(seam.fsync_count == syncs);
  storage.release_measurement_log();
  seam.fsync_return = 0;
  REQUIRE(storage.finish_measurements());
  REQUIRE(storage.clear_measurements());
  CHECK(storage.is_route_active());
  REQUIRE(storage.append_route_point(make_route_point(2)));
  REQUIRE(storage.end_route());
  CHECK(storage.get_session_point_count(12345) == 2);
}

TEST_CASE_METHOD(LogFixture, "Log writer rejects route writes and survives route cleanup",
                 "[Storage][writer]") {
  REQUIRE(storage.create_route(12345));
  REQUIRE(storage.end_route());
  REQUIRE(storage.append_measurement({}));
  const auto sequence = storage.current_measurement_log();
  const int syncs = seam.fsync_count;
  CHECK_FALSE(storage.is_route_active());
  CHECK_FALSE(storage.create_route(23456));
  CHECK_FALSE(storage.resume_route(12345));
  CHECK_FALSE(storage.append_route_point(make_route_point(1)));
  REQUIRE(storage.end_route());
  REQUIRE(storage.clear_routes());
  CHECK(seam.fsync_count == syncs);
  CHECK(storage.current_route_session_id() == 0);
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.close_measurements());
  MeasurementLogInfo info{};
  REQUIRE(storage.measurement_log_info(sequence, info));
  CHECK(info.count == 2);
  CHECK_FALSE(storage.route_file_exists(12345));
  CHECK_FALSE(storage.route_file_exists(23456));
}

TEST_CASE_METHOD(LogFixture, "Switching writers resets the first-append sync deadline",
                 "[Storage][writer]") {
  s_fake_rtos.set(1000);
  REQUIRE(storage.append_measurement({}));
  const auto sequence = storage.current_measurement_log();
  int syncs = seam.fsync_count;
  REQUIRE(storage.append_measurement({}));
  CHECK(seam.fsync_count == syncs);
  REQUIRE(storage.close_measurements());

  REQUIRE(storage.create_route(12345));
  syncs = seam.fsync_count;
  REQUIRE(storage.append_route_point(make_route_point(1)));
  CHECK(seam.fsync_count == syncs + 1);
  REQUIRE(storage.append_route_point(make_route_point(2)));
  CHECK(seam.fsync_count == syncs + 1);
  REQUIRE(storage.end_route());

  REQUIRE(storage.resume_measurements(sequence));
  syncs = seam.fsync_count;
  REQUIRE(storage.append_measurement({}));
  CHECK(seam.fsync_count == syncs + 1);
  REQUIRE(storage.append_measurement({}));
  CHECK(seam.fsync_count == syncs + 1);
  REQUIRE(storage.close_measurements());

  REQUIRE(storage.resume_route(12345));
  syncs = seam.fsync_count;
  REQUIRE(storage.append_route_point(make_route_point(3)));
  CHECK(seam.fsync_count == syncs + 1);
  REQUIRE(storage.end_route());
  CHECK(storage.get_session_point_count(12345) == 3);
  MeasurementLogInfo info{};
  REQUIRE(storage.measurement_log_info(sequence, info));
  CHECK(info.count == 4);
}

TEST_CASE_METHOD(LogFixture, "Failed close releases the writer for the other record type",
                 "[Storage][writer]") {
  SECTION("measurement close fails") {
    REQUIRE(storage.append_measurement({}));
    seam.fsync_return = -1;
    CHECK_FALSE(storage.close_measurements());
    seam.fsync_return = 0;
    REQUIRE(storage.create_route(12345));
    REQUIRE(storage.append_route_point(make_route_point(1)));
    REQUIRE(storage.end_route());
    CHECK(storage.get_session_point_count(12345) == 1);
  }
  SECTION("route close fails") {
    REQUIRE(storage.create_route(12345));
    REQUIRE(storage.append_route_point(make_route_point(1)));
    seam.fsync_return = -1;
    CHECK_FALSE(storage.end_route());
    seam.fsync_return = 0;
    REQUIRE(storage.append_measurement({}));
    REQUIRE(storage.close_measurements());
    MeasurementLogInfo info{};
    REQUIRE(storage.measurement_log_info(storage.current_measurement_log(), info));
    CHECK(info.count == 1);
  }
}

TEST_CASE_METHOD(LogFixture, "Zero cannot identify a route writer", "[Storage][writer]") {
  CHECK_FALSE(storage.create_route(0));
  CHECK_FALSE(storage.resume_route(0));
  CHECK_FALSE(storage.is_route_active());
  CHECK_FALSE(storage.route_file_exists(0));
  REQUIRE(storage.append_measurement({}));
  REQUIRE(storage.close_measurements());
}

struct RouteMetadataFixture {
  TempDir dir;
  FakeNandStorage nand{dir.path};
  StubPayloadCacheStorage backing;
  PayloadCache cache{backing, 16};
  StorageService storage{cache, nand};
  StorageTestSeam seam{};
  const char *route = "routes/route_12345.bin";
  const char *meta = "routes/route_12345.meta";
  const char *temporary = "routes/route_12345.meta.tmp";
  RouteTimeMetadata mapping{1799999900, 5};

  RouteMetadataFixture() {
    storage.set_test_seam(&seam);
    REQUIRE(storage.create_route(12345));
    REQUIRE(storage.end_route());
  }
  ~RouteMetadataFixture() { storage.end_route(); }

  void write(const char *name, const std::string &contents) {
    std::ofstream file(dir / name, std::ios::binary);
    file.write(contents.data(), contents.size());
    file.close();
    REQUIRE(file.good());
  }
  std::string read(const char *name) {
    std::ifstream file(dir / name, std::ios::binary);
    REQUIRE(file.is_open());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  }
};

TEST_CASE_METHOD(RouteMetadataFixture, "Session metadata initialization is idempotent",
                 "[Storage][metadata]") {
  SECTION("fails without a route") { REQUIRE_FALSE(storage.ensure_route_metadata(54321)); }
  SECTION("retry after failed creation") {
    seam.metadata_failure = MetadataFailure::Rename;
    REQUIRE_FALSE(storage.ensure_route_metadata(12345));
    REQUIRE_FALSE(std::filesystem::exists(dir / meta));
    seam.metadata_failure = MetadataFailure::None;
  }
  REQUIRE(storage.ensure_route_metadata(12345));
  CHECK(read(meta).empty());
  RouteTimeMetadata loaded{};
  CHECK_FALSE(storage.read_route_time_metadata(12345, loaded));

  write(meta, "name=Morning walk\nd=0\nn=0\n");
  REQUIRE(storage.ensure_route_metadata(12345));
  CHECK(read(meta) == "name=Morning walk\nd=0\nn=0\n");
  CHECK(storage.read_route_time_metadata(12345, loaded));
}

TEST_CASE_METHOD(RouteMetadataFixture, "Metadata edits merge with the latest committed fields",
                 "[Storage][metadata]") {
  const std::string unrelated =
      std::string(100, 'k') + "=" + std::string(512, 'x') + "\ndescription=keep=this too\n";
  write(meta, unrelated);
  auto rename_route = [&] { return storage.set_route_name(12345, "Walk"); };
  auto correct_time = [&] { return storage.write_route_time_metadata(12345, mapping); };

  SECTION("name before clock sync") {
    REQUIRE(rename_route());
    REQUIRE(correct_time());
  }
  SECTION("name after clock sync") {
    REQUIRE(correct_time());
    REQUIRE(rename_route());
  }
  SECTION("rename between failed publish and retry") {
    seam.metadata_failure = MetadataFailure::Rename;
    REQUIRE_FALSE(correct_time());
    seam.metadata_failure = MetadataFailure::None;
    REQUIRE(rename_route());
    REQUIRE(correct_time());
  }
  SECTION("concurrent callers") {
    std::promise<void> start;
    auto ready = start.get_future().share();
    auto rename = std::async(std::launch::async, [&] {
      ready.wait();
      return rename_route();
    });
    auto sync = std::async(std::launch::async, [&] {
      ready.wait();
      return correct_time();
    });
    start.set_value();
    REQUIRE(rename.get());
    REQUIRE(sync.get());
  }
  const auto contents = read(meta);
  CHECK((contents == unrelated + "name=Walk\nd=1799999900\nn=5\n" ||
         contents == unrelated + "d=1799999900\nn=5\nname=Walk\n"));
}

TEST_CASE_METHOD(RouteMetadataFixture, "Reading a route name after edits and timing updates",
                 "[Storage][metadata]") {
  char out[33]{};
  CHECK_FALSE(storage.read_route_name(12345, out, sizeof(out)));
  write(meta, std::string(100, 'x') + "=old\nfuture=" + std::string(100, 'y') + "\n");
  const std::string name = std::string(26, 'x') + u8"= 🌳";
  REQUIRE(storage.set_route_name(12345, name));
  REQUIRE(storage.write_route_time_metadata(12345, mapping));
  StorageService reloaded(cache, nand);
  CHECK_FALSE(reloaded.read_route_name(12345, out, name.size()));
  REQUIRE(reloaded.read_route_name(12345, out, sizeof(out)));
  CHECK(out == name);
  REQUIRE(reloaded.set_route_name(12345, ""));
  REQUIRE(reloaded.read_route_name(12345, out, sizeof(out)));
  CHECK(out[0] == '\0');
  RouteTimeMetadata timing{};
  REQUIRE(reloaded.read_route_time_metadata(12345, timing));
  CHECK(timing.correction_s == mapping.correction_s);
  CHECK(timing.prefix_count == mapping.prefix_count);
}

TEST_CASE_METHOD(RouteMetadataFixture, "Deleting a route serializes with metadata edits",
                 "[Storage][metadata]") {
  REQUIRE(storage.ensure_route_metadata(12345));
  std::promise<void> start;
  auto ready = start.get_future().share();
  auto edit = std::async(std::launch::async, [&] {
    ready.wait();
    return storage.set_route_name(12345, "Walk");
  });
  start.set_value();
  REQUIRE(storage.delete_route(12345));
  // The edit can finish before deletion, or find the session already gone.
  (void)edit.get();
  CHECK(std::filesystem::is_empty(dir / "routes"));
}

TEST_CASE_METHOD(RouteMetadataFixture, "Committed metadata takes precedence over a stale backup",
                 "[Storage][metadata]") {
  write(meta, "name=Walk\nd=1\nn=3\n");
  write("routes/route_12345.meta.bak", "name=Old\nd=-4\nn=1\n");
  RouteTimeMetadata loaded{};
  REQUIRE(storage.read_route_time_metadata(12345, loaded));
  CHECK(loaded.correction_s == 1);
  REQUIRE(storage.write_route_time_metadata(12345, mapping));
  CHECK(read(meta) == "name=Walk\nd=1799999900\nn=5\n");
  CHECK_FALSE(std::filesystem::exists(dir / "routes/route_12345.meta.bak"));
}

TEST_CASE_METHOD(RouteMetadataFixture, "Metadata update failures preserve the original fields",
                 "[Storage][metadata]") {
  SECTION("unterminated source") {
    write(meta, "name=truncated");
    CHECK_FALSE(storage.write_route_time_metadata(12345, mapping));
    CHECK(read(meta) == "name=truncated");
  }
  SECTION("unreadable source") {
    REQUIRE(std::filesystem::create_directory(dir / meta));
    CHECK_FALSE(storage.write_route_time_metadata(12345, mapping));
    CHECK(std::filesystem::is_directory(dir / meta));
  }
  SECTION("invalid field or ambiguous edits") {
    write(meta, "name=original\n");
    CHECK_FALSE(storage.update_route_metadata(12345, {{"", "x"}}));
    CHECK_FALSE(storage.update_route_metadata(12345, {{"name", "walk\nd=1"}}));
    CHECK_FALSE(storage.update_route_metadata(12345, {{"bad=key", "x"}}));
    CHECK_FALSE(storage.update_route_metadata(12345, {{"name", "a"}, {"name", "b"}}));
    CHECK(read(meta) == "name=original\n");
  }
}

TEST_CASE_METHOD(RouteMetadataFixture, "Route metadata round trips without changing route records",
                 "[Storage][metadata]") {
  REQUIRE(storage.resume_route(12345));
  for (int i = 0; i < 5; ++i) {
    REQUIRE(storage.append_route_point(make_route_point(i)));
  }
  REQUIRE(storage.end_route());
  const auto records = read(route);

  RouteTimeMetadata loaded{};
  REQUIRE(storage.write_route_time_metadata(12345, mapping));
  CHECK(read(meta) == "d=1799999900\nn=5\n");
  CHECK_FALSE(std::filesystem::exists(dir / temporary));

  StorageService reloaded(cache, nand);
  REQUIRE(reloaded.read_route_time_metadata(12345, loaded));
  CHECK(loaded.correction_s == mapping.correction_s);
  CHECK(loaded.prefix_count == mapping.prefix_count);
  CHECK(read(route) == records);
  RoutePoint point{};
  REQUIRE(reloaded.read_route_points(12345, 0, &point, 1) == 1);
  CHECK(point.timestamp == make_route_point(0).timestamp + mapping.correction_s);
}

TEST_CASE_METHOD(RouteMetadataFixture, "Route history recovers only the provisional prefix",
                 "[Storage][history][metadata]") {
  int64_t correction = 8;
  SECTION("clock started slow") {}
  SECTION("clock started fast") { correction = -8; }
  SECTION("cold boot") { correction = 1800000000; }
  constexpr uint32_t session = 12345;
  REQUIRE(storage.resume_route(session));
  for (int i = 0; i < 4; ++i) {
    RoutePoint point = make_route_point(i);
    point.timestamp = 100 + 10 * i + (i == 3 ? correction : 0);
    REQUIRE(storage.append_route_point(point));
  }
  REQUIRE(storage.end_route());
  const auto raw = read(route);
  REQUIRE(storage.write_route_time_metadata(session, {correction, 3}));
  StorageService reloaded(cache, nand);
  CHECK(reloaded.get_session_start_time(session) == 100 + correction);

  RoutePoint page[3]{};
  for (const uint32_t offset : {0u, 2u, 3u, 1u, 2u}) {
    const uint32_t count = std::min(3u, 4u - offset);
    REQUIRE(reloaded.read_route_points(session, offset, page, 3) == count);
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t index = offset + i;
      CHECK(page[i].timestamp == 100 + 10 * index + correction);
      // Restore the raw timestamp before comparing every byte of the other fields.
      const char *stored = raw.data() + index * sizeof(RoutePoint);
      std::memcpy(&page[i].timestamp, stored, sizeof(time_t));
      CHECK(std::memcmp(&page[i], stored, sizeof(RoutePoint)) == 0);
    }
  }
  REQUIRE(reloaded.read_route_points(session, 4, page, 3) == 0);
  REQUIRE(reloaded.read_route_points(session, UINT32_MAX, page, 3) == 0);
  CHECK(read(route) == raw);
}

TEST_CASE_METHOD(RouteMetadataFixture, "Route history keeps stored time for unusable corrections",
                 "[Storage][history][metadata]") {
  REQUIRE(storage.resume_route(12345));
  REQUIRE(storage.append_route_point(make_route_point(0)));
  REQUIRE(storage.append_route_point(make_route_point(1)));
  REQUIRE(storage.end_route());
  SECTION("empty prefix") { mapping = {8, 0}; }
  SECTION("signed overflow") { mapping = {INT64_MAX, 2}; }
  SECTION("outside history wire range") { mapping = {UINT32_MAX, 2}; }
  SECTION("only the first timestamp falls below zero") {
    mapping = {-1001, 2};
    REQUIRE(storage.write_route_time_metadata(12345, mapping));
    RoutePoint page[2]{};
    REQUIRE(storage.read_route_points(12345, 0, page, 2) == 2);
    CHECK(page[0].timestamp == 1000);
    CHECK(page[1].timestamp == 0);
    return;
  }
  REQUIRE(storage.write_route_time_metadata(12345, mapping));
  CHECK(storage.get_session_start_time(12345) == 1000);
}

TEST_CASE_METHOD(RouteMetadataFixture, "Route metadata accepts keyed fields and integer limits",
                 "[Storage][metadata]") {
  SECTION("reordered fields and unknown keys") {
    write(meta, "future=" + std::string(300, 'x') + "\nn=5\nd=1799999900\nfuture=2\n");
  }
  SECTION("reordered correction and count") { write(meta, "n=5\nfoo=3\nd=1799999900\n"); }
  SECTION("signed correction and zero boundary") {
    mapping = {-100, 0};
    REQUIRE(storage.write_route_time_metadata(12345, mapping));
  }
  SECTION("maximum representable fields") {
    mapping = {std::numeric_limits<int64_t>::max(), UINT32_MAX};
    REQUIRE(storage.write_route_time_metadata(12345, mapping));
  }
  SECTION("minimum representable clock") {
    mapping.correction_s = std::numeric_limits<int64_t>::min();
    REQUIRE(storage.write_route_time_metadata(12345, mapping));
  }
  RouteTimeMetadata loaded{};
  REQUIRE(storage.read_route_time_metadata(12345, loaded));
  CHECK(loaded.correction_s == mapping.correction_s);
  CHECK(loaded.prefix_count == mapping.prefix_count);
}

TEST_CASE_METHOD(RouteMetadataFixture, "Route metadata rejects incomplete and corrupt mappings",
                 "[Storage][metadata]") {
  const std::vector<std::string> invalid{"",
                                         "d=8\n",
                                         "n=0\n",
                                         "n=3\nd=8",
                                         "d=-8\nn=-1\n",
                                         "d=8\nn=4294967296\n",
                                         "d=1\nn=3\nd=2\n",
                                         "d=no\nn=3\n",
                                         "d=9223372036854775808\nn=3\n",
                                         "c=100\nu=1800000000\nn=5\n",
                                         "c=100\n",
                                         "d=8\nn=1\nn=2\n",
                                         "d=-9223372036854775809\nn=1\n",
                                         "d=+8\nn=3\n",
                                         "d=8\r\nn=3\n",
                                         "d=8\nn=1.5\n",
                                         "d=" + std::string(300, '1') + "\nn=5\n",
                                         std::string("d=8\0junk\n", 9) + "n=5\n"};
  for (const auto &contents : invalid) {
    CAPTURE(contents);
    write(meta, contents);
    RouteTimeMetadata loaded = mapping;
    CHECK_FALSE(storage.read_route_time_metadata(12345, loaded));
    CHECK(loaded.correction_s == mapping.correction_s);
    CHECK(loaded.prefix_count == mapping.prefix_count);
  }
}

TEST_CASE_METHOD(RouteMetadataFixture, "Unavailable route metadata does not prevent route reads",
                 "[Storage][metadata]") {
  REQUIRE(storage.resume_route(12345));
  REQUIRE(storage.append_route_point(make_route_point(1)));
  REQUIRE(storage.end_route());
  SECTION("missing companion") {}
  SECTION("temporary file is ignored even when complete") { write(temporary, "d=8\nn=1\n"); }
  SECTION("unreadable companion") { REQUIRE(std::filesystem::create_directory(dir / meta)); }
  SECTION("corrupt companion") { write(meta, "d=bad\nn=1\n"); }
  RouteTimeMetadata loaded{};
  CHECK_FALSE(storage.read_route_time_metadata(12345, loaded));
  RoutePoint point{};
  REQUIRE(storage.read_route_points(12345, 0, &point, 1) == 1);
  CHECK(point.timestamp == make_route_point(1).timestamp);
}

TEST_CASE_METHOD(RouteMetadataFixture, "Metadata replacement failures never publish partial data",
                 "[Storage][metadata]") {
  write(meta, "d=-4\nn=1\n");
  const auto records = read(route);
  SECTION("partial write") { seam.metadata_failure = MetadataFailure::Write; }
  SECTION("flush") { seam.metadata_failure = MetadataFailure::Flush; }
  SECTION("sync") { seam.metadata_failure = MetadataFailure::Sync; }
  SECTION("close") { seam.metadata_failure = MetadataFailure::Close; }
  SECTION("backup") { seam.metadata_failure = MetadataFailure::Backup; }
  SECTION("rename after backup") { seam.metadata_failure = MetadataFailure::Rename; }
  SECTION("cannot open temporary") { REQUIRE(std::filesystem::create_directory(dir / temporary)); }

  CHECK_FALSE(storage.write_route_time_metadata(12345, mapping));
  RouteTimeMetadata loaded{};
  // A fresh service must recover the last committed mapping after a failed publish.
  StorageService reloaded(cache, nand);
  REQUIRE(reloaded.read_route_time_metadata(12345, loaded));
  CHECK(loaded.correction_s == -4);
  CHECK(loaded.prefix_count == 1);
  CHECK(read(meta) == "d=-4\nn=1\n");
  CHECK(read(route) == records);

  seam.metadata_failure = MetadataFailure::None;
  if (std::filesystem::is_directory(dir / temporary)) {
    REQUIRE(std::filesystem::remove(dir / temporary));
  }
  REQUIRE(storage.write_route_time_metadata(12345, mapping));
  REQUIRE(storage.read_route_time_metadata(12345, loaded));
  CHECK(loaded.prefix_count == 5);
}

TEST_CASE_METHOD(RouteMetadataFixture, "Route metadata follows deletion clearing and ID reuse",
                 "[Storage][metadata]") {
  REQUIRE(storage.write_route_time_metadata(12345, mapping));
  write(temporary, "d=100\nn=");
  write("routes/route_12345.meta.bak", "name=old\n");
  SECTION("delete empty route") { REQUIRE(storage.delete_route(12345)); }
  SECTION("delete populated route") {
    REQUIRE(storage.resume_route(12345));
    REQUIRE(storage.append_route_point(make_route_point(1)));
    REQUIRE(storage.end_route());
    REQUIRE(storage.delete_route(12345));
  }
  SECTION("clear includes orphan companions") {
    write("routes/route_54321.meta", "d=2\nn=0\n");
    write("routes/route_54321.meta.tmp", "d=2\nn=0\n");
    REQUIRE(storage.clear_routes());
    CHECK(std::filesystem::is_empty(dir / "routes"));
  }
  SECTION("ID reuse removes orphan metadata") {
    REQUIRE(std::filesystem::remove(dir / route));
    REQUIRE(storage.create_route(12345));
    REQUIRE(storage.end_route());
    CHECK(storage.get_session_point_count(12345) == 0);
  }
  CHECK_FALSE(std::filesystem::exists(dir / meta));
  CHECK_FALSE(std::filesystem::exists(dir / temporary));
  CHECK_FALSE(std::filesystem::exists(dir / "routes/route_12345.meta.bak"));
}

TEST_CASE_METHOD(RouteMetadataFixture, "Companions do not appear in route listings",
                 "[Storage][metadata]") {
  REQUIRE(storage.write_route_time_metadata(12345, mapping));
  write(temporary, "d=1\nn=0\n");
  write("routes/route_54321.meta", "d=2\nn=0\n");
  write("routes/route_54321.meta.tmp", "d=2\nn=0\n");
  CHECK(storage.session_count() == 1);
  uint32_t sessions[4]{};
  REQUIRE(storage.list_sessions(sessions, 4) == 1);
  CHECK(sessions[0] == 12345);

  CHECK_FALSE(storage.create_route(12345));
  CHECK(read(meta) == "d=1799999900\nn=5\n");
  REQUIRE(storage.resume_route(12345));
  REQUIRE(storage.end_route());
  CHECK(read(meta) == "d=1799999900\nn=5\n");
}

TEST_CASE_METHOD(RouteMetadataFixture, "Metadata cleanup failure prevents unsafe session reuse",
                 "[Storage][metadata]") {
  SECTION("final companion cannot be removed") {
    REQUIRE(std::filesystem::create_directory(dir / meta));
  }
  SECTION("temporary companion cannot be removed") {
    REQUIRE(std::filesystem::create_directory(dir / temporary));
  }
  CHECK_FALSE(storage.delete_route(12345));
  CHECK(storage.route_file_exists(12345));
  REQUIRE(std::filesystem::remove(dir / route));
  CHECK_FALSE(storage.create_route(12345));
  CHECK_FALSE(storage.is_route_active());
  CHECK_FALSE(storage.route_file_exists(12345));
}

TEST_CASE_METHOD(RouteMetadataFixture,
                 "Metadata operations require valid input and an existing route",
                 "[Storage][metadata]") {
  RouteTimeMetadata loaded{};
  CHECK_FALSE(storage.write_route_time_metadata(0, mapping));
  CHECK_FALSE(storage.read_route_time_metadata(0, loaded));
  CHECK_FALSE(storage.write_route_time_metadata(54321, mapping));
  CHECK_FALSE(storage.read_route_time_metadata(54321, loaded));
  CHECK_FALSE(std::filesystem::exists(dir / meta));
  CHECK_FALSE(std::filesystem::exists(dir / temporary));

  MockNandStorage unmounted;
  ALLOW_CALL(unmounted, is_mounted()).RETURN(false);
  StorageService unavailable(cache, unmounted);
  CHECK_FALSE(unavailable.write_route_time_metadata(12345, mapping));
  CHECK_FALSE(unavailable.read_route_time_metadata(12345, loaded));
}

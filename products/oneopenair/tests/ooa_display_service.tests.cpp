/**
 * AirGradient OneOpenAir — Display service tests
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <vector>

#include "display/ooa_display_service.h"
#include "led/ooa_led_service.h"
#include "ooa_event_queue_fixture.h"
#include "ooa_orchestrator.h"
#include "ooa_settings.h"
#include "fake_config_store.h"
#include "sensor/ooa_sensor_producer.h"
#include "services/sensor_manager.h"
#include "touch/ooa_touch_service.h"

class DisplayServiceTestAccess {
public:
  // Host RTOS tasks are stepped synchronously.
  static void attach_worker(DisplayService &service) {
    REQUIRE(service._finished.create());
    service._task = &service;
  }
  static uint32_t step(DisplayService &service) { return service.refresh_if_due(); }
};

namespace {
class RecordingFrontlight final : public Frontlight {
public:
  bool set_brightness(uint8_t percent) override {
    requests.push_back(percent);
    return write_ok;
  }

  std::vector<uint8_t> requests;
  bool write_ok = true;
};

class RecordingPanel final : public EpaperPanel {
public:
  bool init() override { return init_ok; }
  bool refresh_full(const uint8_t *pixels, size_t size) override {
    return record(Refresh::Full, pixels, size);
  }
  bool refresh_fast(const uint8_t *pixels, size_t size) override {
    return record(Refresh::Fast, pixels, size);
  }
  bool refresh_partial(Region region, const uint8_t *pixels, size_t size) override {
    partial_region = region;
    return record(Refresh::Partial, pixels, size);
  }
  bool deep_sleep() override { return false; }

  // On the mounted Gen 10 panel, each RAM row is a landscape column.
  bool is_black(int x, int y) const { return (frame[x * 16 + y / 8] & (0x80 >> (y % 8))) == 0; }

  std::vector<bool> region_pixels(int x, int y, int width, int height) const {
    std::vector<bool> result;
    for (int row = y; row < y + height; ++row) {
      for (int column = x; column < x + width; ++column) {
        result.push_back(is_black(column, row));
      }
    }
    return result;
  }

  unsigned refreshes = 0; // every mode
  std::vector<Refresh> modes;
  Region partial_region{};
  std::function<void()> during_refresh;
  bool init_ok = true;
  bool refresh_ok = true;
  std::vector<uint8_t> frame;

private:
  bool record(Refresh mode, const uint8_t *pixels, size_t size) {
    ++refreshes;
    modes.push_back(mode);
    frame.assign(pixels, pixels + size);
    if (during_refresh) {
      during_refresh();
    }
    return refresh_ok;
  }
};

TEST_CASE_METHOD(EventQueueFixture, "Frontlight brightness is independent of display refresh",
                 "[oneopenair][display_service]") {
  RecordingPanel panel;
  RecordingFrontlight frontlight;
  DisplayService display;
  REQUIRE(display.init(panel, &frontlight));
  DisplayServiceTestAccess::attach_worker(display);

  CHECK(display.set_frontlight_brightness(0));
  CHECK(display.set_frontlight_brightness(50));
  CHECK(display.set_frontlight_brightness(100));
  CHECK_FALSE(display.set_frontlight_brightness(101));
  frontlight.write_ok = false;
  CHECK_FALSE(display.set_frontlight_brightness(25));
  CHECK(frontlight.requests == std::vector<uint8_t>{0, 50, 100, 25});
  CHECK(rtos.task_notifications == 0);
  CHECK(DisplayServiceTestAccess::step(display) == UINT32_MAX);
  CHECK(panel.refreshes == 0);
}

TEST_CASE_METHOD(EventQueueFixture,
                 "The Gen 10 Summary frame is upright and leaves RAM padding white",
                 "[oneopenair][display_service]") {
  RecordingPanel panel;
  DisplayService service;
  REQUIRE(service.init(panel));
  CHECK_FALSE(service.set_frontlight_brightness(50));
  DisplayServiceTestAccess::attach_worker(service);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  REQUIRE(panel.frame.empty());
  service.update(UIManager{}.build_update({}, 0));
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  constexpr unsigned stride = 16;
  constexpr unsigned rows = 250;
  REQUIRE(panel.frame.size() == rows * stride);
  for (unsigned row = 0; row < rows; ++row) {
    const auto *pixels = &panel.frame[row * stride];
    REQUIRE((pixels[15] & 0x3f) == 0x3f); // White RAM padding at native x=122..127.
  }
  // The rule under the view marks spans the top of the landscape frame.
  for (int x = 0; x < 250; ++x) {
    REQUIRE(panel.is_black(x, 13));
    REQUIRE(panel.is_black(x, 14));
  }
  // Summary is the first of eight views: a filled bar, then outlined squares.
  CHECK(panel.is_black(76, 5));
  CHECK(panel.is_black(90, 5));
  CHECK_FALSE(panel.is_black(92, 5));
  CHECK(panel.is_black(95, 5));
  CHECK_FALSE(panel.is_black(98, 5));
}

TEST_CASE_METHOD(EventQueueFixture, "Sensor events coalesce on the Summary display",
                 "[oneopenair][display_service][orchestrator]") {
  RecordingPanel panel;
  RecordingFrontlight frontlight;
  DisplayService display;
  REQUIRE(display.init(panel, &frontlight));
  DisplayServiceTestAccess::attach_worker(display);
  class FakeCO2 final : public CO2Sensor {
  public:
    bool init() override { return true; }
    TempHumData temp_hum_data() override { return {}; }
    bool read(CO2Data &out) override {
      out.co2 = ppm;
      return true;
    }
    int ppm = 450;
  } co2;
  Sensors sensors{};
  sensors.co2 = &co2;
  SensorProducer producer(events, sensors);
  PeriodicTimer watchdog([] {});
  LedService leds;
  const gpio::Operations gpio_ops{};
  TouchService touch(gpio::Hal{gpio_ops});
  FakeConfigStore store;
  Settings settings(store);
  store.set_int("db", 40);
  REQUIRE(settings.load() == ConfigStoreResult::OK);
  Orchestrator orchestrator(events, {producer, touch, leds, display, watchdog}, settings);
  (void)orchestrator.start(); // The host RTOS does not create a sensor task.
  CHECK(frontlight.requests == std::vector<uint8_t>{40});
  REQUIRE(rtos.task_notifications == 1);
  REQUIRE(DisplayServiceTestAccess::step(display) == UINT32_MAX);
  REQUIRE(panel.refreshes == 1);
  // Summary value areas: the CO2 and PM2.5 figures, then the five strip cells.
  const auto co2_area = [&] { return panel.region_pixels(0, 36, 124, 42); };
  const auto pm25_area = [&] { return panel.region_pixels(126, 36, 124, 42); };
  const auto cell = [&](int i) { return panel.region_pixels(i * 50, 98, 48, 21); };
  const auto co2_placeholder = co2_area();
  const auto pm25_placeholder = pm25_area();
  std::vector<std::vector<bool>> cell_placeholders;
  for (int i = 0; i < 5; ++i) {
    cell_placeholders.push_back(cell(i));
  }
  auto publish = [&](const SensorData &sample) {
    const Event event{.type = EventType::SensorDataReady, .sensor_data = sample};
    REQUIRE(RTOS::queue_send(events, &event));
    REQUIRE(orchestrator.process_next_event());
  };
  producer.begin_sampling();
  rtos.now_ms = 4000;
  producer.sample_due();
  REQUIRE(orchestrator.process_next_event());
  co2.ppm = 640;
  rtos.now_ms = 8000;
  producer.sample_due();
  REQUIRE(orchestrator.process_next_event());
  publish({.type = SensorType::PM, .pm = {.pm_01 = 0, .pm_10 = 42}});
  publish({.type = SensorType::Gas, .gas = {.tvoc_raw = 12345}});
  publish({.type = SensorType::TempHum, .temp_hum = {.humidity = 40}});
  publish({.type = SensorType::Pressure, .pressure = {1000}});
  CHECK(rtos.task_notifications == 2);
  rtos.now_ms = RefreshPolicy::INTERVAL_MS - 1;
  REQUIRE(DisplayServiceTestAccess::step(display) == 10);
  REQUIRE(panel.refreshes == 1);

  panel.during_refresh = [&] { publish({.type = SensorType::CO2, .co2 = {}}); };
  rtos.now_ms = RefreshPolicy::INTERVAL_MS;
  DisplayServiceTestAccess::step(display);
  REQUIRE(panel.refreshes == 2);
  CHECK(rtos.task_notifications ==
        3); // The sample delivered during refresh wakes the worker again.
  CHECK(co2_area() != co2_placeholder);
  CHECK(pm25_area() == pm25_placeholder); // only PM1 and PM10 arrived
  CHECK(cell(0) == cell_placeholders[0]); // temperature
  CHECK(cell(1) != cell_placeholders[1]); // humidity
  CHECK(cell(2) != cell_placeholders[2]); // pressure, no altitude
  CHECK(cell(3) == cell_placeholders[3]); // VOC index, raw signal only
  CHECK(cell(4) == cell_placeholders[4]); // NOx index
  const auto pressure = cell(2);
  const auto averaged_co2_pixels = co2_area();

  CHECK(panel.modes.back() == Refresh::Partial); // sensor updates after the first image
  panel.during_refresh = {};
  rtos.now_ms = 2 * RefreshPolicy::INTERVAL_MS;
  DisplayServiceTestAccess::step(display);
  CHECK(panel.refreshes == 3);
  CHECK(co2_area() == co2_placeholder); // Failed CO2 sample arrived during refresh.
  CHECK(cell(2) == pressure);
  rtos.now_ms = 3 * RefreshPolicy::INTERVAL_MS;
  CHECK(DisplayServiceTestAccess::step(display) == UINT32_MAX);
  CHECK(panel.refreshes == 3);
  publish({.type = SensorType::CO2, .co2 = {545}});
  DisplayServiceTestAccess::step(display);
  CHECK(co2_area() == averaged_co2_pixels); // (450 + 640) / 2.
}

TEST_CASE_METHOD(EventQueueFixture,
                 "Display service tolerates missing hardware and retries a failed frame",
                 "[oneopenair][display_service]") {
  RecordingPanel panel;
  DisplayService service;
  SECTION("no panel") {
    CHECK(service.start());
    service.update(UIManager{}.build_update({}, 0));
    CHECK(panel.refreshes == 0);
  }
  SECTION("panel initialization fails") {
    panel.init_ok = false;
    REQUIRE_FALSE(service.init(panel));
    CHECK(service.start());
    CHECK(panel.frame.empty());
  }
  SECTION("worker unavailable") {
    REQUIRE(service.init(panel));
    CHECK_FALSE(service.start());
    service.update(UIManager{}.build_update({}, 0));
    CHECK(panel.frame.empty());
  }
  SECTION("panel rejects the frame") {
    REQUIRE(service.init(panel));
    DisplayServiceTestAccess::attach_worker(service);
    service.update(UIManager{}.build_update({}, 0));
    panel.refresh_ok = false;
    CHECK(DisplayServiceTestAccess::step(service) == RefreshPolicy::INTERVAL_MS);
    panel.refresh_ok = true;
    rtos.now_ms = RefreshPolicy::INTERVAL_MS / 2;
    CHECK(DisplayServiceTestAccess::step(service) == RefreshPolicy::INTERVAL_MS / 2);
    CHECK(panel.refreshes == 1);
    rtos.now_ms = RefreshPolicy::INTERVAL_MS;
    CHECK(DisplayServiceTestAccess::step(service) == UINT32_MAX);
    CHECK(panel.refreshes == 2);
  }
}
} // namespace

TEST_CASE_METHOD(EventQueueFixture, "Immediate snapshots skip the interval and use their refresh",
                 "[oneopenair][display_service]") {
  RecordingPanel panel;
  DisplayService service;
  REQUIRE(service.init(panel));
  DisplayServiceTestAccess::attach_worker(service);
  const DisplayUpdate reading{{Screen::Summary, {}}, {}};
  const DisplayUpdate fast{{Screen::Summary, {}}, {Refresh::Fast, true}};
  const DisplayUpdate partial{{Screen::Summary, {}}, {Refresh::Partial, true}};

  // The first image is always a full refresh, whatever was asked.
  service.update(partial);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(panel.modes == std::vector<Refresh>{Refresh::Full});

  // A sensor update waits for the interval; an immediate request does not,
  // and uses its own refresh rather than the pending sensor update's.
  rtos.now_ms = 1000;
  service.update(reading);
  CHECK(DisplayServiceTestAccess::step(service) == RefreshPolicy::INTERVAL_MS - 1000);
  service.update(partial);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(panel.modes.back() == Refresh::Partial);

  // A sensor update after an immediate request does not change its refresh.
  service.update(partial);
  service.update(reading);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(panel.modes.back() == Refresh::Partial);

  service.update(partial);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(panel.modes.back() == Refresh::Partial);
  CHECK(panel.partial_region.x == 0);
  CHECK(panel.partial_region.y == 0);
  CHECK(panel.partial_region.width == 128);
  CHECK(panel.partial_region.height == 250);
  CHECK(panel.frame.size() == 250 * 16);

  // Merged updates take the strongest refresh.
  service.update(fast);
  service.update(partial);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(panel.modes.back() == Refresh::Fast);
}

TEST_CASE_METHOD(EventQueueFixture, "A full refresh follows the full interval and a failure",
                 "[oneopenair][display_service]") {
  RecordingPanel panel;
  DisplayService service;
  REQUIRE(service.init(panel));
  DisplayServiceTestAccess::attach_worker(service);
  const DisplayUpdate partial{{Screen::Summary, {}}, {Refresh::Partial, true}};

  service.update(partial);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(panel.modes.back() == Refresh::Full);
  rtos.now_ms = RefreshPolicy::FULL_INTERVAL_MS - 1;
  service.update(partial);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(panel.modes.back() == Refresh::Partial);
  rtos.now_ms = RefreshPolicy::FULL_INTERVAL_MS;
  service.update(partial);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(panel.modes.back() == Refresh::Full);

  panel.refresh_ok = false;
  service.update(partial);
  CHECK(DisplayServiceTestAccess::step(service) == RefreshPolicy::INTERVAL_MS);
  CHECK(panel.modes.back() == Refresh::Partial);
  panel.refresh_ok = true;
  rtos.now_ms += RefreshPolicy::INTERVAL_MS;
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(panel.modes.back() == Refresh::Full);
}

namespace {
// Black pixels inside a landscape rectangle.
unsigned black_in(const RecordingPanel &panel, int x0, int y0, int w, int h) {
  unsigned n = 0;
  for (int x = x0; x < x0 + w; ++x) {
    for (int y = y0; y < y0 + h; ++y) {
      n += panel.is_black(x, y) ? 1 : 0;
    }
  }
  return n;
}
} // namespace

TEST_CASE_METHOD(EventQueueFixture, "Trend and System views draw their content",
                 "[oneopenair][display_service]") {
  RecordingPanel panel;
  DisplayService service;
  REQUIRE(service.init(panel));
  DisplayServiceTestAccess::attach_worker(service);
  // The plot area, right of the axis and above the time labels.
  constexpr int PLOT_X = 32, PLOT_Y = 40, PLOT_W = 210, PLOT_H = 66;

  DisplayUpdate trend_update{{Screen::Co2Trend, {}}, {Refresh::Fast, true}};
  DisplayValues &trend = trend_update.values;
  trend.page = 3;
  trend.page_count = 8;
  service.update(trend_update);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  const unsigned empty = black_in(panel, PLOT_X, PLOT_Y, PLOT_W, PLOT_H);
  CHECK(empty > 0); // "Collecting data" and the grid

  TrendData data;
  data.plot.axis_step = 100;
  data.plot.count = Plot::POINTS;
  for (int i = 0; i < Plot::POINTS; ++i) {
    data.plot.points[i] = static_cast<int16_t>(500 + 2 * i);
  }
  data.plot.points[90] = Plot::GAP;
  trend.data = data;
  service.update(trend_update);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  const unsigned line = black_in(panel, PLOT_X, PLOT_Y, PLOT_W, PLOT_H);
  CHECK(line != empty);
  // The rising line ends at the top right and starts at the bottom left.
  CHECK(black_in(panel, 236, PLOT_Y - 4, 10, 12) > 0);
  CHECK(black_in(panel, PLOT_X, 96, 10, 12) > 0);

  DisplayUpdate system_update{{Screen::System, {}}, {Refresh::Fast, true}};
  DisplayValues &system = system_update.values;
  system.page = 7;
  system.page_count = 8;
  service.update(system_update);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  const unsigned placeholders = black_in(panel, 150, 16, 96, 80);
  SystemData info;
  std::snprintf(info.device.serial, sizeof(info.device.serial), "%s", "744dbdbffe1234");
  std::snprintf(info.device.firmware, sizeof(info.device.firmware), "%s", "1.2.3");
  info.device.model = "I-10PSL-DE";
  info.device.last_reset = "Power on";
  info.uptime_min = 125;
  system.data = info;
  service.update(system_update);
  REQUIRE(DisplayServiceTestAccess::step(service) == UINT32_MAX);
  CHECK(black_in(panel, 150, 16, 96, 80) > placeholders);
}

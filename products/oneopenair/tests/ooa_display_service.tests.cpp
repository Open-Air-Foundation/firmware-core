/**
 * AirGradient OneOpenAir — Display service tests
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include <vector>

#include "display/ooa_display_service.h"

class DisplayServiceTestAccess {
public:
  static bool show_test_frame(DisplayService &service) { return service.show_test_frame(); }
};

namespace {
class RecordingPanel final : public EpaperPanel {
public:
  bool init() override { return init_ok; }
  bool refresh_full(const uint8_t *pixels, size_t size) override {
    frame.assign(pixels, pixels + size);
    return refresh_ok;
  }
  bool refresh_fast(const uint8_t *, size_t) override { return false; }
  bool refresh_partial(Region, const uint8_t *, size_t) override { return false; }
  bool deep_sleep() override { return false; }

  // On the mounted Gen 10 panel, each RAM row is a landscape column.
  bool is_black(int x, int y) const { return (frame[x * 16 + y / 8] & (0x80 >> (y % 8))) == 0; }

  bool has_landscape_ink(int left, int top, int right, int bottom) const {
    for (int x = left; x <= right; ++x) {
      for (int y = top; y <= bottom; ++y) {
        if (is_black(x, y)) {
          return true;
        }
      }
    }
    return false;
  }

  bool init_ok = true;
  bool refresh_ok = true;
  std::vector<uint8_t> frame;
};

TEST_CASE("The Gen 10 alignment frame uses the visible glass and leaves RAM padding white",
          "[oneopenair][display_service]") {
  RecordingPanel panel;
  DisplayService service;
  REQUIRE(service.init(panel));
  REQUIRE(panel.frame.empty());
  REQUIRE(DisplayServiceTestAccess::show_test_frame(service));
  constexpr unsigned stride = 16;
  constexpr unsigned rows = 250;
  REQUIRE(panel.frame.size() == rows * stride);
  for (unsigned row = 0; row < rows; ++row) {
    const auto *pixels = &panel.frame[row * stride];
    REQUIRE((pixels[0] & 0x80) == 0);     // Black border at native x=0.
    REQUIRE((pixels[15] & 0x7f) == 0x3f); // Black at x=121, white at x=122..127.
    if (row == 0 || row == rows - 1) {
      for (unsigned column = 0; column < stride - 1; ++column) {
        REQUIRE(pixels[column] == 0);
      }
    }
  }
  CHECK(panel.frame[30 * stride + 4] == 0xff); // White background inside the border.
  CHECK(panel.has_landscape_ink(2, 2, 22, 14));
  CHECK(panel.has_landscape_ink(228, 2, 247, 14));
  CHECK(panel.has_landscape_ink(2, 105, 22, 119));
  CHECK(panel.has_landscape_ink(228, 105, 247, 119));
  CHECK(panel.has_landscape_ink(60, 45, 190, 77));
  // Top-left "TL": the T has its crossbar at the top, the L its foot at the bottom.
  CHECK(panel.is_black(4, 5));
  CHECK_FALSE(panel.is_black(4, 11));
  CHECK(panel.is_black(10, 5));
  CHECK_FALSE(panel.is_black(14, 5));
  CHECK(panel.is_black(14, 11));
}

TEST_CASE("Display bring-up handles unavailable hardware and refresh failures",
          "[oneopenair][display_service]") {
  RecordingPanel panel;
  DisplayService service;
  SECTION("no panel") { CHECK(service.start()); }
  SECTION("panel initialization fails") {
    panel.init_ok = false;
    REQUIRE_FALSE(service.init(panel));
    CHECK(service.start());
    CHECK(panel.frame.empty());
  }
  SECTION("worker creation fails") {
    REQUIRE(service.init(panel));
    CHECK_FALSE(service.start()); // Native RTOS cannot create a task.
    CHECK_FALSE(service.start()); // A failed start releases the completion semaphore.
    CHECK(panel.frame.empty());
  }
  SECTION("panel rejects the frame") {
    REQUIRE(service.init(panel));
    panel.refresh_ok = false;
    CHECK_FALSE(DisplayServiceTestAccess::show_test_frame(service));
  }
}
} // namespace

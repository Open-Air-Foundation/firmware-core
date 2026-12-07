/**
 * AirGradient OneOpenAir — RMT LED bar driver
 *
 * Configures the addressable strip and transmits pixel colors over RMT.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_rmt_led_bar.h"

#include "ag_log.h"

namespace {
constexpr char TAG[] = "RmtLedBar";
} // namespace

bool RmtLedBar::init() {
  led_strip_config_t strip{};
  strip.strip_gpio_num = _pin;
  strip.max_leds = _pixel_count;
  strip.led_model = LED_MODEL_WS2812;
  strip.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB;
  led_strip_rmt_config_t rmt{};
  const esp_err_t err = led_strip_new_rmt_device(&strip, &rmt, &_strip);
  if (err != ESP_OK) {
    AG_LOGW(TAG, "LED bar RMT initialization failed: %s", esp_err_to_name(err));
    return false;
  }
  AG_LOGI(TAG, "LED bar output ready on GPIO%d (%u pixels)", _pin, _pixel_count);
  return true;
}

bool RmtLedBar::fill(Rgb color) {
  for (unsigned i = 0; i < _pixel_count; ++i) {
    if (led_strip_set_pixel(_strip, i, color.r, color.g, color.b) != ESP_OK) {
      return false;
    }
  }
  return led_strip_refresh(_strip) == ESP_OK;
}

RmtLedBar::~RmtLedBar() {
  if (_strip) {
    led_strip_del(_strip);
  }
}

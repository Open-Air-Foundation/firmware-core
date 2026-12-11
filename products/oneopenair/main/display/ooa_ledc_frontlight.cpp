/**
 * AirGradient OneOpenAir — Display frontlight PWM
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "ooa_ledc_frontlight.h"

#include "driver/ledc.h"

namespace {
constexpr ledc_mode_t MODE = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t TIMER = LEDC_TIMER_0;
constexpr ledc_channel_t CHANNEL = LEDC_CHANNEL_0;
constexpr ledc_timer_bit_t RESOLUTION = LEDC_TIMER_10_BIT;
constexpr uint32_t PWM_FREQUENCY_HZ = 5000;
constexpr uint32_t PERIOD_TICKS = 1u << RESOLUTION;
constexpr uint32_t MIN_DUTY_TICKS = 0;
constexpr uint32_t MAX_DUTY_PERCENT = 15;
constexpr uint32_t MAX_DUTY_TICKS = PERIOD_TICKS * MAX_DUTY_PERCENT / 100;

void release_timer() {
  ledc_timer_pause(MODE, TIMER);
  ledc_timer_config_t timer{};
  timer.speed_mode = MODE;
  timer.timer_num = TIMER;
  timer.deconfigure = true;
  ledc_timer_config(&timer);
}
} // namespace

bool LedcFrontlight::init(gpio_num_t pin) {
  if (_pin != GPIO_NUM_NC) {
    return _pin == pin;
  }

  ledc_timer_config_t timer{};
  timer.speed_mode = MODE;
  timer.timer_num = TIMER;
  timer.duty_resolution = RESOLUTION;
  timer.freq_hz = PWM_FREQUENCY_HZ;
  timer.clk_cfg = LEDC_AUTO_CLK;
  if (ledc_timer_config(&timer) != ESP_OK) {
    return false;
  }

  ledc_channel_config_t channel{};
  channel.gpio_num = pin;
  channel.speed_mode = MODE;
  channel.channel = CHANNEL;
  channel.timer_sel = TIMER;
  channel.duty = 0; // Active-high frontlight starts off.
  if (ledc_channel_config(&channel) != ESP_OK) {
    release_timer();
    return false;
  }
  _pin = pin;
  return true;
}

bool LedcFrontlight::set_brightness(uint8_t percent) {
  if (_pin == GPIO_NUM_NC || percent > MAX_BRIGHTNESS_PERCENT) {
    return false;
  }
  const uint32_t duty =
      MIN_DUTY_TICKS + (MAX_DUTY_TICKS - MIN_DUTY_TICKS) * percent / MAX_BRIGHTNESS_PERCENT;
  if (ledc_set_duty(MODE, CHANNEL, duty) != ESP_OK) {
    return false;
  }
  return ledc_update_duty(MODE, CHANNEL) == ESP_OK;
}

LedcFrontlight::~LedcFrontlight() {
  if (_pin != GPIO_NUM_NC) {
    ledc_stop(MODE, CHANNEL, 0);
    release_timer();
  }
}

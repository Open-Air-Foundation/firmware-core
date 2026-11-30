/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "poc_display.h"

#include <cstdio>
#include <cstring>

#include "esp_log.h"
#include "u8g2.h"

#include "poc_config.h"

// u8g2.h declares the fonts; poc_fonts.c defines the three used here.

static constexpr const char *TAG = "poc_disp";

namespace {

constexpr int kWidth = 128;
constexpr int kHeight = 64;
constexpr int kPages = kHeight / 8;
constexpr uint8_t kCmd = 0x00;
constexpr uint8_t kData = 0x40;
// SH1106 RAM is 132 columns wide; the 128 visible ones start at column 2.
constexpr uint8_t kColumnOffset = 2;
constexpr int kI2cTimeoutMs = 100;

// SH1106 128x64 power-on: display off, clock, multiplex 64, offset 0, start
// line 0, DC-DC on, segment remap, COM scan reversed, COM pins, contrast,
// pre-charge, VCOMH, follow RAM, normal polarity, display on.
constexpr uint8_t kInit[] = {0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0xAD, 0x8B,
                             0xA1, 0xC8, 0xDA, 0x12, 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40,
                             0xA4, 0xA6, 0xAF};

// Layout of the Arduino firmware's ONE dashboard (src/AgOledDisplay.cpp).
constexpr int kTopBaseline = 10;
constexpr int kTopRuleY = 13;
constexpr int kLabelBaseline = 27;
constexpr int kValueBaseline = 48;
constexpr int kUnitBaseline = 61;
constexpr int kCol1X = 0, kCol1W = 52;   // CO2
constexpr int kCol2X = 53, kCol2W = 44;  // PM2.5
constexpr int kCol3X = 98, kCol3W = 30;  // VOC / NOx

const u8x8_display_info_t kDisplayInfo = {
    /* chip_enable_level = */ 0,
    /* chip_disable_level = */ 1,
    /* post_chip_enable_wait_ns = */ 0,
    /* pre_chip_disable_wait_ns = */ 0,
    /* reset_pulse_width_ms = */ 0,
    /* post_reset_wait_ms = */ 0,
    /* sda_setup_time_ns = */ 0,
    /* sck_pulse_width_ns = */ 0,
    /* sck_clock_hz = */ 400000UL,
    /* spi_mode = */ 0,
    /* i2c_bus_clock_100kHz = */ 4,
    /* data_setup_time_ns = */ 0,
    /* write_pulse_width_ns = */ 0,
    /* tile_width = */ kWidth / 8,
    /* tile_hight = */ kPages,
    /* default_x_offset = */ 0,
    /* flipmode_x_offset = */ 0,
    /* pixel_width = */ kWidth,
    /* pixel_height = */ kHeight,
};

// u8g2 renders into RAM only; the panel is written by flush().
uint8_t display_cb(u8x8_t *u8x8, uint8_t msg, uint8_t, void *) {
  if (msg == U8X8_MSG_DISPLAY_SETUP_MEMORY) {
    u8x8_d_helper_display_setup_memory(u8x8, &kDisplayInfo);
  }
  return 1;
}

i2c_master_dev_handle_t s_dev = nullptr;
u8g2_t s_u8g2;
// Full frame, page-major: byte = 8 vertical pixels, as the SH1106 RAM.
uint8_t s_buf[kPages * kWidth];

bool send(uint8_t control, const uint8_t *data, size_t len) {
  uint8_t buf[kWidth + 1];
  buf[0] = control;
  std::memcpy(buf + 1, data, len);
  return i2c_master_transmit(s_dev, buf, len + 1, kI2cTimeoutMs) == ESP_OK;
}

void flush() {
  for (int page = 0; page < kPages; ++page) {
    const uint8_t addr[] = {static_cast<uint8_t>(0xB0 | page),
                            static_cast<uint8_t>(kColumnOffset & 0x0F),
                            static_cast<uint8_t>(0x10 | (kColumnOffset >> 4))};
    if (!send(kCmd, addr, sizeof(addr)) || !send(kData, s_buf + page * kWidth, kWidth)) {
      ESP_LOGW(TAG, "I2C write failed on page %d", page);
      return;
    }
  }
}

// Draws text horizontally centred in [x, x + w).
void draw_centred(int x, int w, int baseline, const char *text) {
  const int tw = u8g2_GetUTF8Width(&s_u8g2, text);
  u8g2_DrawUTF8(&s_u8g2, x + (w - tw) / 2, baseline, text);
}

// Large value in a column; falls back to the 16 px font when too wide.
void draw_value(int x, int w, const char *value) {
  const char *text = value ? value : "-";
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_22b_tf);
  if (u8g2_GetUTF8Width(&s_u8g2, text) > w - 2) {
    u8g2_SetFont(&s_u8g2, u8g2_font_t0_16_tf);
  }
  draw_centred(x, w, kValueBaseline, text);
}

} // namespace

bool poc_display_init(i2c_master_bus_handle_t bus) {
  if (bus == nullptr) {
    return false;
  }
  i2c_device_config_t cfg = {};
  cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  cfg.device_address = poc::kOledAddr;
  cfg.scl_speed_hz = poc::kOledI2cHz;
  if (i2c_master_bus_add_device(bus, &cfg, &s_dev) != ESP_OK) {
    s_dev = nullptr;
    return false;
  }
  if (!send(kCmd, kInit, sizeof(kInit))) {
    ESP_LOGW(TAG, "SH1106 init failed");
    i2c_master_bus_rm_device(s_dev);
    s_dev = nullptr;
    return false;
  }
  u8g2_SetupDisplay(&s_u8g2, display_cb, u8x8_dummy_cb, u8x8_dummy_cb, u8x8_dummy_cb);
  u8g2_SetupBuffer(&s_u8g2, s_buf, kPages, u8g2_ll_hvline_vertical_top_lsb, U8G2_R0);
  u8g2_SetFontMode(&s_u8g2, 1);
  u8g2_ClearBuffer(&s_u8g2);
  flush();
  ESP_LOGI(TAG, "SH1106 ready");
  return true;
}

void poc_display_splash(const char *version) {
  if (s_dev == nullptr) {
    return;
  }
  u8g2_ClearBuffer(&s_u8g2);
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_22b_tf);
  draw_centred(0, kWidth, 30, "ESP-IDF");
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_12_tf);
  draw_centred(0, kWidth, 48, version ? version : "");
  flush();
}

void poc_display_show(const PocDisplayValues &v) {
  if (s_dev == nullptr) {
    return;
  }
  char buf[16];
  u8g2_ClearBuffer(&s_u8g2);

  // Top bar: temperature left, humidity right, "IDF" between them.
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_16_tf);
  snprintf(buf, sizeof(buf), "%s\xc2\xb0" "C", v.temp_c ? v.temp_c : "-");
  u8g2_DrawUTF8(&s_u8g2, 1, kTopBaseline, buf);
  const int gap_left = 1 + u8g2_GetUTF8Width(&s_u8g2, buf);
  snprintf(buf, sizeof(buf), "%s%%", v.hum_pct ? v.hum_pct : "-");
  const int gap_right = kWidth - u8g2_GetUTF8Width(&s_u8g2, buf);
  u8g2_DrawUTF8(&s_u8g2, gap_right, kTopBaseline, buf);
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_12_tf);
  draw_centred(gap_left, gap_right - gap_left, kTopBaseline, "IDF");
  u8g2_DrawHLine(&s_u8g2, 0, kTopRuleY, kWidth);

  // Column rules.
  u8g2_DrawVLine(&s_u8g2, kCol2X - 1, kTopRuleY + 1, kHeight - kTopRuleY - 1);
  u8g2_DrawVLine(&s_u8g2, kCol3X - 1, kTopRuleY + 1, kHeight - kTopRuleY - 1);

  // CO2.
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_12_tf);
  draw_centred(kCol1X, kCol1W, kLabelBaseline, "CO2");
  draw_value(kCol1X, kCol1W, v.co2_ppm);
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_12_tf);
  draw_centred(kCol1X, kCol1W, kUnitBaseline, "ppm");

  // PM2.5.
  draw_centred(kCol2X, kCol2W, kLabelBaseline, "PM2.5");
  draw_value(kCol2X, kCol2W, v.pm25);
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_12_tf);
  draw_centred(kCol2X, kCol2W, kUnitBaseline, "ug/m\xc2\xb3");

  // VOC index (large) and NOx index (small).
  draw_centred(kCol3X, kCol3W, kLabelBaseline, "VOC");
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_16_tf);
  draw_centred(kCol3X, kCol3W, kValueBaseline - 4, v.voc ? v.voc : "-");
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_12_tf);
  // "NOx 1"; without the space, then the value alone, when it does not fit.
  const char *nox = v.nox ? v.nox : "-";
  snprintf(buf, sizeof(buf), "NOx %s", nox);
  if (u8g2_GetUTF8Width(&s_u8g2, buf) > kCol3W) {
    snprintf(buf, sizeof(buf), "NOx%s", nox);
  }
  if (u8g2_GetUTF8Width(&s_u8g2, buf) > kCol3W) {
    snprintf(buf, sizeof(buf), "%s", nox);
  }
  draw_centred(kCol3X, kCol3W, kUnitBaseline, buf);

  flush();
}

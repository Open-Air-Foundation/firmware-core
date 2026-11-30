/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include "poc_epaper.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "u8g2.h"

#include "poc_config.h"
#include "wifi_sta.h"

static constexpr const char *TAG = "poc_epd";

namespace {

// Controller RAM is 128 columns by 250 rows; columns 122..127 are off the
// glass. The gen 10 shows it in landscape: the u8g2 canvas is 250 x 122.
constexpr int kRamWidth = 128;
constexpr int kVisibleWidth = 122;
constexpr int kHeight = 250;
constexpr int kRowBytes = kRamWidth / 8;
constexpr size_t kFrameBytes = static_cast<size_t>(kRowBytes) * kHeight; // 4000
constexpr int kCanvasW = kHeight;                                         // 250
constexpr int kCanvasH = kVisibleWidth;                                   // 122
constexpr int kCanvasTileCols = 32;                                       // 256 px
constexpr int kCanvasTileRows = 16;                                       // 128 px
constexpr int kCanvasRowBytes = kCanvasTileCols;
constexpr size_t kRenderBytes = static_cast<size_t>(kCanvasRowBytes) * kCanvasTileRows * 8;
constexpr uint32_t kBusyPollMs = 10;
constexpr uint32_t kBusyTimeoutMs = 10000;

spi_device_handle_t s_spi = nullptr;
uint8_t *s_tx = nullptr; // DMA-capable frame, panel layout
uint8_t s_render[kRenderBytes];
u8g2_t s_u8g2;
bool s_ok = false;
int s_fast_count = 0;
int64_t s_last_refresh_us = 0;

#define EPD_RETURN_ON_ERR(expr)                                                                    \
  do {                                                                                             \
    const esp_err_t e_ = (expr);                                                                   \
    if (e_ != ESP_OK) {                                                                            \
      return e_;                                                                                   \
    }                                                                                              \
  } while (0)

gpio_num_t pin(int n) { return static_cast<gpio_num_t>(n); }

void delay_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

// BUSY high while the controller works; ESP_ERR_TIMEOUT if it never drops.
esp_err_t wait_busy_low() {
  for (uint32_t waited = 0; gpio_get_level(pin(poc::kEpdBusy)) != 0; waited += kBusyPollMs) {
    if (waited >= kBusyTimeoutMs) {
      return ESP_ERR_TIMEOUT;
    }
    delay_ms(kBusyPollMs);
  }
  return ESP_OK;
}

esp_err_t write(bool data, const uint8_t *bytes, size_t len) {
  gpio_set_level(pin(poc::kEpdDc), data ? 1 : 0);
  gpio_set_level(pin(poc::kEpdCs), 0);
  esp_err_t err = ESP_OK;
  for (size_t off = 0; off < len && err == ESP_OK;) {
    const size_t chunk = len - off > kFrameBytes ? kFrameBytes : len - off;
    spi_transaction_t t = {};
    t.length = chunk * 8;
    if (bytes == s_tx) {
      t.tx_buffer = bytes + off;
    } else if (chunk <= 4) {
      t.flags = SPI_TRANS_USE_TXDATA;
      memcpy(t.tx_data, bytes + off, chunk);
    } else {
      return ESP_ERR_INVALID_SIZE;
    }
    err = spi_device_polling_transmit(s_spi, &t);
    off += chunk;
  }
  gpio_set_level(pin(poc::kEpdCs), 1);
  return err;
}

esp_err_t cmd(uint8_t c) { return write(false, &c, 1); }

esp_err_t data(uint8_t d) { return write(true, &d, 1); }

esp_err_t hw_reset() {
  gpio_set_level(pin(poc::kEpdRst), 0);
  delay_ms(10);
  gpio_set_level(pin(poc::kEpdRst), 1);
  delay_ms(10);
  return wait_busy_low();
}

// Gate lines, data entry (X increment, Y decrement), RAM window and counters.
esp_err_t set_geometry() {
  EPD_RETURN_ON_ERR(cmd(0x01));
  EPD_RETURN_ON_ERR(data((kHeight - 1) % 256));
  EPD_RETURN_ON_ERR(data((kHeight - 1) / 256));
  EPD_RETURN_ON_ERR(data(0x00));
  EPD_RETURN_ON_ERR(cmd(0x11));
  EPD_RETURN_ON_ERR(data(0x01));
  EPD_RETURN_ON_ERR(cmd(0x44));
  EPD_RETURN_ON_ERR(data(0x00));
  EPD_RETURN_ON_ERR(data(kRowBytes - 1));
  EPD_RETURN_ON_ERR(cmd(0x45));
  EPD_RETURN_ON_ERR(data((kHeight - 1) % 256));
  EPD_RETURN_ON_ERR(data((kHeight - 1) / 256));
  EPD_RETURN_ON_ERR(data(0x00));
  EPD_RETURN_ON_ERR(data(0x00));
  return ESP_OK;
}

esp_err_t set_cursor() {
  EPD_RETURN_ON_ERR(cmd(0x4E));
  EPD_RETURN_ON_ERR(data(0x00));
  EPD_RETURN_ON_ERR(cmd(0x4F));
  EPD_RETURN_ON_ERR(data((kHeight - 1) % 256));
  return data((kHeight - 1) / 256);
}

// Both RAM planes get the frame, so the next refresh of either kind starts
// from the image on the glass.
esp_err_t write_planes() {
  EPD_RETURN_ON_ERR(set_cursor());
  EPD_RETURN_ON_ERR(cmd(0x24));
  EPD_RETURN_ON_ERR(write(true, s_tx, kFrameBytes));
  EPD_RETURN_ON_ERR(set_cursor());
  EPD_RETURN_ON_ERR(cmd(0x26));
  return write(true, s_tx, kFrameBytes);
}

// Full GC waveform (flickers, clears afterimages).
esp_err_t refresh_full() {
  EPD_RETURN_ON_ERR(hw_reset());
  EPD_RETURN_ON_ERR(cmd(0x12));
  EPD_RETURN_ON_ERR(wait_busy_low());
  EPD_RETURN_ON_ERR(set_geometry());
  EPD_RETURN_ON_ERR(cmd(0x3C));
  EPD_RETURN_ON_ERR(data(0x05));
  EPD_RETURN_ON_ERR(cmd(0x21));
  EPD_RETURN_ON_ERR(data(0x00));
  EPD_RETURN_ON_ERR(data(0x80));
  EPD_RETURN_ON_ERR(cmd(0x18));
  EPD_RETURN_ON_ERR(data(0x80));
  EPD_RETURN_ON_ERR(write_planes());
  EPD_RETURN_ON_ERR(cmd(0x22));
  EPD_RETURN_ON_ERR(data(0xF7));
  EPD_RETURN_ON_ERR(cmd(0x20));
  return wait_busy_low();
}

// Fast waveform: the temperature register is forced to 100 C so the
// controller loads its shortest OTP LUT; 0xC7 drives every pixel once.
esp_err_t refresh_fast() {
  EPD_RETURN_ON_ERR(hw_reset());
  EPD_RETURN_ON_ERR(cmd(0x12));
  EPD_RETURN_ON_ERR(wait_busy_low());
  EPD_RETURN_ON_ERR(cmd(0x18));
  EPD_RETURN_ON_ERR(data(0x80));
  EPD_RETURN_ON_ERR(cmd(0x22));
  EPD_RETURN_ON_ERR(data(0xB1));
  EPD_RETURN_ON_ERR(cmd(0x20));
  EPD_RETURN_ON_ERR(wait_busy_low());
  EPD_RETURN_ON_ERR(cmd(0x1A));
  EPD_RETURN_ON_ERR(data(0x64));
  EPD_RETURN_ON_ERR(data(0x00));
  EPD_RETURN_ON_ERR(cmd(0x22));
  EPD_RETURN_ON_ERR(data(0x91));
  EPD_RETURN_ON_ERR(cmd(0x20));
  EPD_RETURN_ON_ERR(wait_busy_low());
  EPD_RETURN_ON_ERR(set_geometry());
  EPD_RETURN_ON_ERR(write_planes());
  EPD_RETURN_ON_ERR(cmd(0x22));
  EPD_RETURN_ON_ERR(data(0xC7));
  EPD_RETURN_ON_ERR(cmd(0x20));
  return wait_busy_low();
}

// Deep sleep mode 1; the next refresh starts with a hardware reset.
void sleep_panel() {
  cmd(0x10);
  data(0x01);
}

// u8g2 renders the landscape canvas row-major, leftmost pixel in bit 7
// (u8g2_ll_hvline_horizontal_right_lsb), 1 = ink. Canvas (x, y) goes to RAM
// column y, row x: a quarter turn plus the glass's mirrored column scan. The
// panel takes the leftmost RAM column in bit 7, 1 = white.
void render_to_frame() {
  memset(s_tx, 0xFF, kFrameBytes);
  for (int y = 0; y < kCanvasH; ++y) {
    const uint8_t *row = s_render + static_cast<size_t>(y) * kCanvasRowBytes;
    for (int x = 0; x < kCanvasW; ++x) {
      if (row[x / 8] & (0x80u >> (x % 8))) {
        s_tx[x * kRowBytes + y / 8] &= static_cast<uint8_t>(~(0x80u >> (y % 8)));
      }
    }
  }
}

const u8x8_display_info_t kDisplayInfo = {
    /* chip_enable_level = */ 0,
    /* chip_disable_level = */ 1,
    /* post_chip_enable_wait_ns = */ 0,
    /* pre_chip_disable_wait_ns = */ 0,
    /* reset_pulse_width_ms = */ 0,
    /* post_reset_wait_ms = */ 0,
    /* sda_setup_time_ns = */ 0,
    /* sck_pulse_width_ns = */ 0,
    /* sck_clock_hz = */ 4000000UL,
    /* spi_mode = */ 0,
    /* i2c_bus_clock_100kHz = */ 0,
    /* data_setup_time_ns = */ 0,
    /* write_pulse_width_ns = */ 0,
    /* tile_width = */ kCanvasTileCols,
    /* tile_hight = */ kCanvasTileRows,
    /* default_x_offset = */ 0,
    /* flipmode_x_offset = */ 0,
    /* pixel_width = */ kCanvasW,
    /* pixel_height = */ kCanvasH,
};

uint8_t display_cb(u8x8_t *u8x8, uint8_t msg, uint8_t, void *) {
  if (msg == U8X8_MSG_DISPLAY_SETUP_MEMORY) {
    u8x8_d_helper_display_setup_memory(u8x8, &kDisplayInfo);
  }
  return 1;
}

// Landscape layout (250 x 122):
//
//   +##IDF####################version###################WiFi####+   0  top bar
//   | PM2.5                ug/m3 | CO2                       ppm |  14
//   |            12              |           650                 |  60  headline
//   |      MODERATE  AQI 57      |           GOOD                |  71
//   +#######CLIMATE#######+####GASES####+#######SYSTEM#######+  75  section bar
//   | TEMP        24.5 C  | VOC     106 | WIFI           ON  |  100
//   | HUMID         51 %  | NOX       1 | UP          1h05m  |  116
//   +---------------------+-------------+--------------------+
constexpr int kMidX = 125;
constexpr int kColX[4] = {0, 92, 158, 250}; // lower grid columns
constexpr int kTopBarH = 14;
constexpr int kHeroLabelY = 25;
constexpr int kHeroValueY = 60;
constexpr int kHeroBandY = 71;
constexpr int kSectionY = 75;
constexpr int kSectionH = 12;
constexpr int kRowY[2] = {100, 116};
constexpr int kPad = 4;

int text_width(const char *s) { return u8g2_GetUTF8Width(&s_u8g2, s); }

void draw_right(int right, int baseline, const char *s) {
  u8g2_DrawUTF8(&s_u8g2, right - text_width(s), baseline, s);
}

void draw_centred_in(int left, int right, int baseline, const char *s) {
  u8g2_DrawUTF8(&s_u8g2, left + (right - left - text_width(s)) / 2, baseline, s);
}

// White text on a black bar.
void draw_bar(int y, int h) {
  u8g2_SetDrawColor(&s_u8g2, 1);
  u8g2_DrawBox(&s_u8g2, 0, y, kCanvasW, h);
  u8g2_SetDrawColor(&s_u8g2, 0);
}

void draw_top_bar(const char *version) {
  draw_bar(0, kTopBarH);
  u8g2_SetFont(&s_u8g2, u8g2_font_helvB08_tf);
  u8g2_DrawUTF8(&s_u8g2, kPad, 11, "IDF");
  u8g2_SetFont(&s_u8g2, u8g2_font_helvR08_tr);
  draw_centred_in(0, kCanvasW, 11, version ? version : "");
  u8g2_SetFont(&s_u8g2, u8g2_font_helvB08_tf);
  draw_right(kCanvasW - kPad, 11, wifi_sta_connected() ? "WiFi" : "NO WIFI");
  u8g2_SetDrawColor(&s_u8g2, 1);
}

// Headline half: label and unit on top, the figure large and centred, its
// band below.
void draw_hero(int left, int right, const char *label, const char *unit, const char *value,
               const char *band) {
  u8g2_SetFont(&s_u8g2, u8g2_font_helvR08_tr);
  u8g2_DrawUTF8(&s_u8g2, left + kPad, kHeroLabelY, label);
  u8g2_SetFont(&s_u8g2, u8g2_font_helvB08_tf);
  draw_right(right - kPad, kHeroLabelY, unit);
  const char *text = value ? value : "--";
  u8g2_SetFont(&s_u8g2, u8g2_font_logisoso32_tr);
  if (text_width(text) > right - left - 2 * kPad) {
    u8g2_SetFont(&s_u8g2, u8g2_font_logisoso16_tr);
  }
  draw_centred_in(left, right, kHeroValueY, text);
  if (band != nullptr) {
    u8g2_SetFont(&s_u8g2, u8g2_font_helvB08_tf);
    draw_centred_in(left, right, kHeroBandY, band);
  }
}

// US EPA PM2.5 AQI breakpoints.
struct AqiBand {
  float c_lo, c_hi;
  int i_lo, i_hi;
  const char *name;
};
constexpr AqiBand kPm25Bands[] = {
    {0.0f, 9.0f, 0, 50, "GOOD"},
    {9.1f, 35.4f, 51, 100, "MODERATE"},
    {35.5f, 55.4f, 101, 150, "SENSITIVE GRP"},
    {55.5f, 125.4f, 151, 200, "UNHEALTHY"},
    {125.5f, 225.4f, 201, 300, "VERY UNHEALTHY"},
    {225.5f, 325.4f, 301, 500, "HAZARDOUS"},
};

// "MODERATE  AQI 57"; the band name alone when that does not fit the half.
void pm25_band(const char *pm25, char *out, size_t len) {
  const float c = std::strtof(pm25, nullptr);
  const AqiBand *band = &kPm25Bands[sizeof(kPm25Bands) / sizeof(kPm25Bands[0]) - 1];
  for (const AqiBand &b : kPm25Bands) {
    if (c <= b.c_hi) {
      band = &b;
      break;
    }
  }
  const float clamped = c > band->c_hi ? band->c_hi : (c < band->c_lo ? band->c_lo : c);
  const int aqi = static_cast<int>((band->i_hi - band->i_lo) * (clamped - band->c_lo) /
                                       (band->c_hi - band->c_lo) +
                                   band->i_lo + 0.5f);
  snprintf(out, len, "%s  AQI %d", band->name, aqi);
  u8g2_SetFont(&s_u8g2, u8g2_font_helvB08_tf);
  if (text_width(out) > kMidX - 2 * kPad) {
    snprintf(out, len, "%s", band->name);
  }
}

// CO2 ventilation bands; 1000 ppm is the usual "open a window" line.
const char *co2_band(const char *co2) {
  const long ppm = std::strtol(co2, nullptr, 10);
  if (ppm < 800) {
    return "GOOD";
  }
  if (ppm < 1000) {
    return "MODERATE";
  }
  return ppm < 1500 ? "POOR" : "BAD";
}

// Label left, value right, in one column of the lower grid; the unit, if
// any, follows the value in the small font. The value drops to the small
// font only when label, value and unit do not fit together.
void draw_row(int col, int row, const char *label, const char *value,
              const char *unit = nullptr) {
  const int left = kColX[col] + kPad;
  const int right = kColX[col + 1] - kPad;
  const char *text = value ? value : "--";
  u8g2_SetFont(&s_u8g2, u8g2_font_helvR08_tr);
  u8g2_DrawUTF8(&s_u8g2, left, kRowY[row], label);
  const int label_w = text_width(label);
  int unit_w = 0;
  if (unit != nullptr) {
    u8g2_SetFont(&s_u8g2, u8g2_font_helvB08_tf);
    unit_w = text_width(unit) + 1;
    draw_right(right, kRowY[row] + 1, unit);
  }
  u8g2_SetFont(&s_u8g2, u8g2_font_helvB12_tf);
  if (label_w + 2 + text_width(text) + unit_w > right - left) {
    u8g2_SetFont(&s_u8g2, u8g2_font_helvB08_tf);
  }
  draw_right(right - unit_w, kRowY[row] + 1, text);
}

void draw_sections() {
  draw_bar(kSectionY, kSectionH);
  u8g2_SetFont(&s_u8g2, u8g2_font_helvB08_tf);
  const char *names[3] = {"CLIMATE", "GASES", "SYSTEM"};
  for (int c = 0; c < 3; ++c) {
    draw_centred_in(kColX[c], kColX[c + 1], kSectionY + 10, names[c]);
  }
  u8g2_SetDrawColor(&s_u8g2, 1);
  u8g2_DrawVLine(&s_u8g2, kMidX, kTopBarH, kSectionY - kTopBarH);
  for (int c = 1; c < 3; ++c) {
    u8g2_DrawVLine(&s_u8g2, kColX[c], kSectionY + kSectionH, kCanvasH - kSectionY - kSectionH);
  }
}

// Splash: "IDF" large and the version, centred.
void draw_splash(const char *version) {
  u8g2_SetFont(&s_u8g2, u8g2_font_logisoso32_tr);
  draw_centred_in(0, kCanvasW, 66, "IDF");
  u8g2_SetFont(&s_u8g2, u8g2_font_helvR08_tr);
  draw_centred_in(0, kCanvasW, 88, version ? version : "");
}

const char *s_version = "";

esp_err_t refresh(bool full) {
  render_to_frame();
  const int64_t start_us = esp_timer_get_time();
  const esp_err_t err = full ? refresh_full() : refresh_fast();
  sleep_panel();
  s_last_refresh_us = esp_timer_get_time();
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "%s refresh %lld ms", full ? "full" : "fast",
             static_cast<long long>((s_last_refresh_us - start_us) / 1000));
  }
  return err;
}

} // namespace

bool poc_epaper_init(const char *version) {
  s_version = version ? version : "";
  gpio_config_t out = {};
  out.pin_bit_mask = (1ULL << poc::kEpdCs) | (1ULL << poc::kEpdDc) | (1ULL << poc::kEpdRst);
  out.mode = GPIO_MODE_OUTPUT;
  gpio_config_t in = {};
  in.pin_bit_mask = 1ULL << poc::kEpdBusy;
  in.mode = GPIO_MODE_INPUT;
  if (gpio_config(&out) != ESP_OK || gpio_config(&in) != ESP_OK) {
    return false;
  }
  gpio_set_level(pin(poc::kEpdCs), 1);
  gpio_set_level(pin(poc::kEpdDc), 1);
  gpio_set_level(pin(poc::kEpdRst), 1);

  spi_bus_config_t bus = {};
  bus.sclk_io_num = poc::kEpdSclk;
  bus.mosi_io_num = poc::kEpdMosi;
  bus.miso_io_num = -1;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = static_cast<int>(kFrameBytes);
  spi_device_interface_config_t dev = {};
  dev.mode = 0;
  dev.clock_speed_hz = poc::kEpdSpiHz;
  dev.spics_io_num = -1; // CS is driven here so a command and its data stay selected
  dev.queue_size = 1;
  dev.flags = SPI_DEVICE_NO_DUMMY;
  s_tx = static_cast<uint8_t *>(heap_caps_malloc(kFrameBytes, MALLOC_CAP_DMA));
  if (s_tx == nullptr || spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK ||
      spi_bus_add_device(SPI2_HOST, &dev, &s_spi) != ESP_OK) {
    ESP_LOGE(TAG, "SPI init failed");
    return false;
  }

  u8g2_SetupDisplay(&s_u8g2, display_cb, u8x8_dummy_cb, u8x8_dummy_cb, u8x8_dummy_cb);
  u8g2_SetupBuffer(&s_u8g2, s_render, kCanvasTileRows, u8g2_ll_hvline_horizontal_right_lsb,
                   U8G2_R0);
  u8g2_SetFontMode(&s_u8g2, 1);
  u8g2_ClearBuffer(&s_u8g2);
  draw_splash(s_version);
  const esp_err_t err = refresh(true);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "e-paper not responding: %s", esp_err_to_name(err));
    return false;
  }
  s_ok = true;
  ESP_LOGI(TAG, "e-paper ready");
  return true;
}

void poc_epaper_show(const PocDisplayValues &v) {
  if (!s_ok || esp_timer_get_time() - s_last_refresh_us <
                   static_cast<int64_t>(poc::kEpaperRefreshMs) * 1000) {
    return;
  }
  u8g2_ClearBuffer(&s_u8g2);
  draw_top_bar(s_version);
  char pm_band[32];
  if (v.pm25 != nullptr) {
    pm25_band(v.pm25, pm_band, sizeof(pm_band));
  }
  draw_hero(0, kMidX, "PM2.5", "\xc2\xb5g/m\xc2\xb3", v.pm25, v.pm25 ? pm_band : nullptr);
  draw_hero(kMidX, kCanvasW, "CO2", "ppm", v.co2_ppm, v.co2_ppm ? co2_band(v.co2_ppm) : nullptr);
  draw_sections();
  draw_row(0, 0, "TEMP", v.temp_c, "\xc2\xb0" "C");
  draw_row(0, 1, "HUMID", v.hum_pct, "%");
  draw_row(1, 0, "VOC", v.voc);
  draw_row(1, 1, "NOX", v.nox);
  char uptime[32];
  const int64_t min = esp_timer_get_time() / 60000000;
  snprintf(uptime, sizeof(uptime), "%lldh%02lldm", static_cast<long long>(min / 60),
           static_cast<long long>(min % 60));
  draw_row(2, 0, "WIFI", wifi_sta_connected() ? "ON" : "OFF");
  draw_row(2, 1, "UP", uptime);

  const bool full = s_fast_count >= poc::kEpaperMaxFastRefreshes;
  const esp_err_t err = refresh(full);
  s_fast_count = full ? 0 : s_fast_count + 1;
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "%s refresh failed: %s", full ? "full" : "fast", esp_err_to_name(err));
  }
}

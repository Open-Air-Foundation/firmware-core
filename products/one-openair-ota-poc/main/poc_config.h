/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef POC_CONFIG_H
#define POC_CONFIG_H

#include <cstdint>

#include "sdkconfig.h"

namespace poc {

// External watchdog feed: GPIO2 every 60 s on the ONE and Open Air (about
// 5 min timeout), GPIO15 every 1 s on the gen 10 (TPL5010). The pulse is
// airgradient-watchdog's.
inline constexpr int kExtWatchdogGpio = CONFIG_POC_EXT_WDG_GPIO;
inline constexpr uint32_t kExtWatchdogFeedIntervalMs = CONFIG_POC_EXT_WDG_FEED_MS;

// Sensor wiring of the ONE and Open Air (Arduino OneOpenAir.ino, BoardDef.cpp).
inline constexpr int kExpansionPowerGpio = 4;
inline constexpr int kI2cSda = 7;
inline constexpr int kI2cScl = 6;
inline constexpr uint8_t kOledAddr = 0x3C;
inline constexpr uint32_t kOledI2cHz = 400000;
inline constexpr uint32_t kSplashMs = 2000;
inline constexpr int kI2cProbeTimeoutMs = 50;
inline constexpr int kUart1Rx = 0;
inline constexpr int kUart1Tx = 1;
inline constexpr int kUart0Rx = 20;
inline constexpr int kUart0Tx = 21;
inline constexpr int kSensorBaud = 9600;
inline constexpr uint32_t kSensorPowerUpMs = 1000;
inline constexpr uint32_t kMeasureIntervalMs = 5000;
// SGP41 sampling interval for the VOC / NOx index.
inline constexpr uint32_t kSgpSampleIntervalMs = 1000;
inline constexpr uint32_t kSensorTaskStack = 6144;

#ifdef CONFIG_POC_GEN10_HW
inline constexpr bool kGen10Hw = true;
#else
inline constexpr bool kGen10Hw = false;
#endif

// Gen 10 wiring: Senseair CO2 (Modbus, 9600 8N1) on GPIO 4 / 5, PMS5003 on
// the UART0 pins (GPIO 12 / 11).
inline constexpr int kGen10Co2Rx = 4;
inline constexpr int kGen10Co2Tx = 5;
inline constexpr int kGen10PmRx = 12;
inline constexpr int kGen10PmTx = 11;
// SPS30 I2C address (airgradient-sensors SPS30::I2C_ADDRESS, private there).
inline constexpr uint8_t kSps30Addr = 0x69;

// Gen 10 e-paper (GDEY0213B74, SSD1680) on SPI2.
inline constexpr int kEpdSclk = 0;
inline constexpr int kEpdMosi = 1;
inline constexpr int kEpdCs = 2;
inline constexpr int kEpdDc = 8;
inline constexpr int kEpdBusy = 9;
inline constexpr int kEpdRst = 10;
inline constexpr int kEpdSpiHz = 4000000;
// The panel is refreshed at most once a minute; fast refreshes, with a full
// one after every 5 (the panel datasheet's limit, as in products/go).
inline constexpr uint32_t kEpaperRefreshMs = 60000;
inline constexpr int kEpaperMaxFastRefreshes = 5;

// Time allowed for association + DHCP with the stored station config.
inline constexpr uint32_t kWifiConnectTimeoutMs = 30000;

// Interval between OTA checks after the one at boot.
inline constexpr uint32_t kOtaCheckIntervalMs = 60000;

// Wait after an image was rejected (InvalidImage, FlashError) before the next
// check, since each attempt erases the other app slot.
inline constexpr uint32_t kOtaRetryAfterRejectMs = 300000;

// Log interval while waiting for WiFi after the first connect timeout.
inline constexpr uint32_t kWifiWaitLogIntervalMs = 10000;

// Interval between new auto-connect attempts while there is no IP.
inline constexpr uint32_t kWifiReconnectIntervalMs = 30000;

// Largest Arduino config file the PoC parses.
inline constexpr long kArduinoConfigMaxBytes = 4096;

// Delay before restarting after a staged update, so the log line is sent.
inline constexpr uint32_t kRestartDelayMs = 1000;

// Log interval of the idle loop when NVS or WiFi is unavailable.
inline constexpr uint32_t kIdleLogIntervalMs = 10000;

// Arduino firmware config file in the SPIFFS partition.
inline constexpr const char *kSpiffsBasePath = "/spiffs";
inline constexpr const char *kArduinoConfigPath = "/spiffs/AgConfigure_Configuration.json";

} // namespace poc

#endif // POC_CONFIG_H

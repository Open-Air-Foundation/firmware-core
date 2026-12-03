/**
 * AirGradient Go — Board Configuration
 *
 * Pin assignments and peripheral constants for the AGo board.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <cstdint>

#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <driver/spi_master.h>
#include <driver/uart.h>

// ---------------------------------------------------------------------------
// SPI bus (shared by display and NAND flash)
//
// Both the e-paper display and NAND flash sit on the same SPI2 bus with
// individual chip-select lines.  The bus is initialised once; each driver
// adds its own device via spi_bus_add_device().
// ---------------------------------------------------------------------------

inline constexpr spi_host_device_t SPI_HOST = SPI2_HOST;
inline constexpr gpio_num_t PIN_SPI_MOSI = GPIO_NUM_25;
inline constexpr gpio_num_t PIN_SPI_MISO = GPIO_NUM_24;
inline constexpr gpio_num_t PIN_SPI_SCLK = GPIO_NUM_23;

// ---------------------------------------------------------------------------
// I2C bus
// ---------------------------------------------------------------------------

inline constexpr gpio_num_t PIN_I2C_SCL = GPIO_NUM_6;
inline constexpr gpio_num_t PIN_I2C_SDA = GPIO_NUM_7;
inline constexpr gpio_num_t V3_PIN_I2C_SCL = GPIO_NUM_3;
inline constexpr gpio_num_t V3_PIN_I2C_SDA = GPIO_NUM_2;
// V3 bus pull-ups R26/R30: the 3.0 boards are reworked from 100K to 10K, 3.1 fits
// 4.7K. Both allow 100 kHz, not 400 kHz (pcb-go CHANGES-v3: R-V3-22, R-V3-51).
inline constexpr uint32_t V3_I2C_MAX_SCL_HZ = 100000;
inline constexpr i2c_port_num_t I2C_MASTER_PORT = I2C_NUM_0;
inline constexpr int I2C_GLITCH_IGNORE_CNT = 7;
inline constexpr bool I2C_INTERNAL_PULLUPS = true;
// V3 runs on R26/R30 alone, so the bus has one pull-up of known value.
inline constexpr bool V3_I2C_INTERNAL_PULLUPS = false;

// ---------------------------------------------------------------------------
// Display — SSD1680 e-paper (SPI, shared bus)
// ---------------------------------------------------------------------------

inline constexpr gpio_num_t PIN_DISPLAY_CS = GPIO_NUM_0;
inline constexpr gpio_num_t PIN_DISPLAY_DC = GPIO_NUM_15;
inline constexpr gpio_num_t PIN_DISPLAY_RST = GPIO_NUM_9;
inline constexpr gpio_num_t PIN_DISPLAY_BUSY = GPIO_NUM_10;
inline constexpr int V2_EXPANDER_DISPLAY_DC = 3;
inline constexpr gpio_num_t V3_PIN_DISPLAY_CS = GPIO_NUM_6;
inline constexpr gpio_num_t V3_PIN_DISPLAY_DC = GPIO_NUM_0;
inline constexpr int V3_EXPANDER_DISPLAY_RST = 2;
// V3 GPIO9 is the S12 EEPA output (EEPROM write in progress): never drive it.

// ---------------------------------------------------------------------------
// NAND flash (SPI, shared bus)
// ---------------------------------------------------------------------------

inline constexpr gpio_num_t PIN_NAND_CS = GPIO_NUM_4;
inline constexpr int V2_EXPANDER_NAND_CS = 2;
inline constexpr gpio_num_t V3_PIN_NAND_CS = GPIO_NUM_7;

// ---------------------------------------------------------------------------
// UART — GPS (NmeaGps)
// ---------------------------------------------------------------------------

inline constexpr uart_port_t UART_PORT_GPS = UART_NUM_1;
inline constexpr gpio_num_t PIN_GPS_TX = GPIO_NUM_11;
inline constexpr gpio_num_t PIN_GPS_RX = GPIO_NUM_12;
inline constexpr int GPS_BAUD = 115200;

// ---------------------------------------------------------------------------
// I2C device addresses
// ---------------------------------------------------------------------------

inline constexpr uint8_t I2C_ADDR_S12 = 0x68;       // SenseAir S12 CO2
inline constexpr uint8_t I2C_ADDR_SCD4X = 0x62;     // Sensirion SCD4x CO2 + T/RH
inline constexpr uint8_t I2C_ADDR_STCC4 = 0x64;     // Sensirion STCC4 CO2 + T/RH
inline constexpr uint8_t I2C_ADDR_SHT40 = 0x44;     // Dedicated temp/humidity (V1)
inline constexpr uint8_t I2C_ADDR_SGP41 = 0x59;     // TVOC & NOx
inline constexpr uint8_t I2C_ADDR_DPS368 = 0x77;    // Pressure + altitude
inline constexpr uint8_t I2C_ADDR_SPL07_003 = 0x77; // V2 pressure + altitude
inline constexpr uint8_t I2C_ADDR_BMS = 0x6A;       // BQ25629 battery charger
inline constexpr uint8_t I2C_ADDR_CAP1203 = 0x28;   // Capacitive touch
inline constexpr uint8_t I2C_ADDR_LIS2DH12 = 0x18;  // ST accelerometer (SA0 = GND)
inline constexpr uint8_t I2C_ADDR_V2_EXPANDER =
    0x20; // TCA6408A (/INT unconnected, /RESET pulled high)
// V3 expander P3 is the BQ25628 open-drain /INT (pull-up R62): input only.
inline constexpr int V3_EXPANDER_CHG_INT = 3;
// V3 expander /INT (open drain, pull-up R61) on an LP GPIO: the LP core wakes on it.
inline constexpr gpio_num_t V3_PIN_EXP_INT = GPIO_NUM_1;
// Unused on 3.0 (no microSD, CO circuit not fitted): driven high so the lines
// cannot float and raise the expander /INT.
inline constexpr int V3_EXPANDER_SD_CS = 6;
inline constexpr int V3_EXPANDER_CO_MENB = 7;
// SPS30 PM sensor uses a fixed address (0x69) defined in the driver.

// ---------------------------------------------------------------------------
// PM sensor bus enable (SPS30, I2C)
//
// Active-low EN_PM connects the SPS30 to the shared I2C bus.
// GPIO levels are defined in the host-safe go_board.h.
// ---------------------------------------------------------------------------

inline constexpr gpio_num_t PIN_PM_POWER = GPIO_NUM_26;
inline constexpr int V2_EXPANDER_PM_POWER = 1;

// ---------------------------------------------------------------------------
// Buzzer — HYG-8503A (LEDC PWM via NPN low-side switch Q3)
// ---------------------------------------------------------------------------

inline constexpr gpio_num_t PIN_BUZZER = GPIO_NUM_8; ///< EN_BUZZ net
inline constexpr uint32_t BUZZER_FREQ_HZ = 2700;     ///< HYG-8503A resonance

// ---------------------------------------------------------------------------
// Physical buttons
// ---------------------------------------------------------------------------

inline constexpr gpio_num_t PIN_BUTTON_BOOT = GPIO_NUM_28; // active-low
inline constexpr gpio_num_t PIN_BUTTON_POWER = GPIO_NUM_5; // QON, active-low

// ---------------------------------------------------------------------------
// Capacitive touch (CAP1203, I2C) — interrupt output
// ---------------------------------------------------------------------------

inline constexpr gpio_num_t PIN_CAP_INT = GPIO_NUM_1; // active-low
inline constexpr int V2_EXPANDER_CAP_INT = 4;
inline constexpr uint32_t V2_TOUCH_POLL_MS = 20;
inline constexpr uint8_t TOUCH_DELTA_SENSE = 0; // 0-7, 0 = 128x max sensitivity

// ---------------------------------------------------------------------------
// Accelerometer (LIS2DH12, I2C) — INT1 line
//
// INT1 (net ACC_INT) starts awake interrupt-burst shake capture.
// ---------------------------------------------------------------------------

inline constexpr gpio_num_t PIN_ACCEL_INT = GPIO_NUM_3;

// ---------------------------------------------------------------------------
// External watchdog (GPIO pulse)
// ---------------------------------------------------------------------------

inline constexpr gpio_num_t PIN_EXT_WDT = GPIO_NUM_2;
inline constexpr gpio_num_t V3_PIN_EXT_WDT = GPIO_NUM_4; // LP GPIO for the LP-core feed

#endif // BOARD_CONFIG_H

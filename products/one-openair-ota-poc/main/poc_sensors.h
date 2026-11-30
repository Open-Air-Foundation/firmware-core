/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef POC_SENSORS_H
#define POC_SENSORS_H

// Finds the sensors of a ONE or Open Air and logs their readings from a task:
//   I2C (SDA 7, SCL 6): OLED 0x3C (ONE only), SHT40 0x44, SGP41 0x59
//   UART1 (RX 0, TX 1) and UART0 (RX 20, TX 21): SenseAir S8 and PMS5003 /
//   PMS5003T. S8 is probed on UART1 first, then UART0; PM sensors on the
//   remaining ports. ONE (OLED present) uses PMS5003, Open Air PMS5003T.
// One line per cycle: "meas board=... co2=... pm25=... temp=... hum=...
// tvoc_raw=... nox_raw=...", invalid or missing values as "-".
void poc_sensors_start();

#endif // POC_SENSORS_H

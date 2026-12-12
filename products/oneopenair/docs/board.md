# Board

`Board` selects the hardware for a OneOpenAir model and owns its buses,
drivers, watchdog timer, and touch, LED, and display service instances.
The entry point borrows these services and passes the board’s sensor
interfaces to the sensor producer. [Board interface](../main/board/ooa_board.h)
· [Application entry point](../main/main.cpp)

## Model Selection

At startup, `Board::init()` reads byte 0 of `EFUSE_BLK_USER_DATA` before
configuring any product pins. The ESP32-C5 build accepts ONE Gen 10
(`0xA6`). ONE Gen 9 (`0xA5`) and Open Air (`0x5A`) have assigned
identities for the planned ESP32-C3 build.

On a blank (`0x00`), unsupported, or unreadable identity, the board logs the
reason and waits indefinitely. The external watchdog may reset the device
while it waits. Once a model has been selected, a missing peripheral only
affects the hardware that depends on it. [Identity selection](../main/board/ooa_board_identity.h)
· [Identity tests](../tests/ooa_board_identity.tests.cpp) · [Provisioning](../README.md#provisioning)

## ONE Gen 10

The `one_gen10` namespace holds the pin assignments and touch channel map.
After starting the watchdog, the board initializes NVS for its `oneopenair`
settings store. If NVS has no free pages or uses a newer storage format, the
board logs the error and erases the default NVS partition, clearing every
namespace in it. After a successful erase, the board retries initialization
once. If storage is still unavailable, startup continues with default settings.
The board then initializes the RGB bar, I²C and touch, the display, the CO₂ UART,
and the fitted sensors. [Persistent settings](settings.md) · [Board implementation](../main/board/ooa_board.cpp)

- **I²C and touch.** The CAP1133 shares I²C with the sensors. The board
  passes the channel map and interrupt pin to the touch service and enables
  the controller’s pad LEDs. [Touch service](touch.md)
- **Display.** The board deselects the panel before enabling SPI2, then
  supplies the SSD1680 and optional PWM frontlight to the display service.
  The panel can operate if the frontlight fails to initialize. [Display and UI](display.md)
- **Device details.** `Board::device_info()` returns the serial number,
  firmware version, model and last reset reason for the System view.
- **Sensors.** The S8/S88 uses the low-power UART. On I²C, the board
  initializes the SHT40 and SGP41 and tries the SPL07-003 at `0x76`, then
  `0x77`. Unavailable sensors leave empty slots that the producer skips.
  [Sensor producer](sensor_producer.md)
- **PM selection.** The board first tries the SPS30 on I²C. If it succeeds,
  the board returns that driver immediately. Otherwise it tries the PMS5003
  on UART0 when USB Serial/JTAG is the primary console (the product default).
  If neither driver initializes, the other sensors continue. [Product defaults](../sdkconfig.defaults)

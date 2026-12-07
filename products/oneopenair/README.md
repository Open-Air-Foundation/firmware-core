# AirGradient OneOpenAir

The first OneOpenAir firmware build targets the AirGradient ONE Generation 10
indoor monitor on ESP32-C5. A second build is planned for ESP32-C3. ONE
Generation 9 indoor and Open Air outdoor monitors will share that binary.

## Sensors

- **CO₂** — Senseair S8/S88
- **Particulate matter** — SPS30 on I²C, with PMS5003 on UART as the fallback
- **VOC / NOx** — SGP41 raw signals
- **Temperature and humidity** — SHT40
- **Pressure** — SPL07-003

## Hardware Notes

The firmware requires a ONE Gen 10 provisioned with eFuse identity `0xA6`.
See the architecture guide for [board wiring](ARCHITECTURE.md#board-bring-up) and
[bench checks](ARCHITECTURE.md#verification).

## Build and Test

From the repository root, follow the [ESP-IDF setup](../../README.md#build-firmware)
and run the product build in that shell. The product defaults select ESP32-C5.

For a new local configuration, open `idf.py -C products/oneopenair menuconfig`
and select **Component config → ESP System Settings → Channel for console
output → USB Serial/JTAG Controller** before building.

| Symbol | Required Setting | Purpose |
|---|---|---|
| `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG` | `y` | Sends application logs over native USB and frees UART0 for the PM connector. |

```sh
idf.py -C products/oneopenair build
```

In a separate native shell, complete the [host-test setup](../../tests/README.md)
and run the OneOpenAir suite from the configured test build.

```sh
cmake --build tests/build --target oneopenair_orchestrator_tests
ctest --test-dir tests/build/products_oneopenair_tests --output-on-failure
```

## Documentation

See the [OneOpenAir architecture](ARCHITECTURE.md) for startup order, service
ownership, sampling intervals, and event delivery.

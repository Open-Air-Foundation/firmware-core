# AirGradient OneOpenAir

The first OneOpenAir firmware build targets the AirGradient ONE Generation 10
indoor monitor on ESP32-C5. A second build is planned for ESP32-C3. ONE
Generation 9 indoor and Open Air outdoor monitors will share that binary.

## Hardware Notes

The ESP32-C5 build recognizes ONE Gen 10 from eFuse identity
`0xA6`. At boot it reports the identity and controller initialization results,
then logs one synthetic `Placeholder CO2 sample: 500 ppm` to exercise the
event path. See [board bring-up](ARCHITECTURE.md#board-bring-up) for the pin
assignments and bench checks.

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
ownership, event delivery, and the next hardware integration steps.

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

The ESP32-C5 firmware supports ONE Gen 10. Its pin assignments are in the
`one_gen10` namespace. [Pin definitions](main/board/ooa_board.cpp) ·
[Board initialization](docs/board.md#one-gen-10)

The build expects 4 MB of flash. The partition table holds NVS, OTA data,
PHY data, a 56 KB core dump partition and two 1,984 KB OTA app slots.
[Partition table](partitions.csv)

## Provisioning

OneOpenAir stores the model identity in eFuse. From the repository root in
the ESP-IDF Python environment, check the connected board before programming
it. Replace `/dev/ttyACM0` with its USB serial port.
[Board tool](../../tools/oneopenair_board.py)

```sh
python tools/oneopenair_board.py --port /dev/ttyACM0 check
```

The tool prints the model and identity byte. It currently supports programming
ONE Gen 10 on ESP32-C5 (`gen10`). To provision that model on a board with a
blank user-data block, run the following command.

```sh
python tools/oneopenair_board.py --port /dev/ttyACM0 set gen10
```

Confirm with `BURN` to write the identity permanently. The tool reads it back
and reports `ONE Gen 10` and `0xA6`. If the identity already matches, the tool
exits without writing. It refuses to program a different identity into a
user-data block that already contains data.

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

- [Architecture](ARCHITECTURE.md) — service ownership, startup, and runtime data flow
- [Board](docs/board.md) — model detection, hardware initialization, and peripheral selection
- [Orchestrator](docs/orchestrator.md) — event dispatch, latest readings, and watchdog timing
- [Sensor Producer](docs/sensor_producer.md) — sampling intervals and failed reads
- [Display and UI](docs/display.md) — diagnostic screen, e-paper refresh timing, and frontlight brightness
- [Touch](docs/touch.md) — pad mapping, press and release events, and pad LEDs
- [RGB Bar](docs/led.md) — status indications and the green bar during bring-up

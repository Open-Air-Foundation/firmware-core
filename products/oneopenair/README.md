# AirGradient OneOpenAir

The first OneOpenAir firmware build targets the AirGradient ONE Generation 10
indoor monitor on ESP32-C5. A second build is planned for ESP32-C3. ONE
Generation 9 indoor and Open Air outdoor monitors will share that binary.

## Hardware Notes

The [Indoor board definition](main/board/one_indoor.h) currently supplies the
model name. Pin assignments, buses, and peripheral initialization are pending.
At boot, the firmware logs one synthetic CO₂ sample to exercise the measurement
path. The `Placeholder CO2 sample: 500 ppm` message identifies that sample.

## Build and Test

From the repository root, follow the [ESP-IDF setup](../../README.md#build-firmware)
and run the product build in that shell. The product defaults select ESP32-C5.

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

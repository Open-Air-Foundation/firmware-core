# ONE / Open Air OTA PoC

Proof of concept for moving field devices from the PlatformIO / Arduino
firmware to an ESP-IDF build over the air. On a ONE or Open Air (ESP32-C3) the
build takes the Arduino layout and data as they are; it also builds for the
gen 10 (ESP32-C5). It reads the sensors and shows them on the display.

## What it does

1. Feeds the external watchdog at boot and then periodically through
   `airgradient-watchdog` (ONE / Open Air: GPIO2 every 60 s; gen 10: TPL5010 on
   GPIO15 every second).
2. Logs version, running and boot partition, OTA image state and reset reason.
3. Opens NVS without erasing it, and reads `model` and `httpDomain` from the
   Arduino config file on SPIFFS (read only).
4. Joins WiFi through `airgradient-wifi`. When its network list is empty, the
   station config the previous firmware left in esp_wifi's NVS storage is added
   to it once. While there is no IP, a new connect starts every 30 s, since
   `WifiManager` does not retry `auth_failed`.
5. Marks the running image valid once WiFi works. The field bootloader rolls an
   unconfirmed image back to the previous slot on the next reset.
6. Reads the sensors every 5 s and shows them:
   - ONE / Open Air: S8, PMS5003 (ONE) or PMS5003T (Open Air), SHT40, SGP41.
     The ONE's SH1106 shows the Arduino dashboard layout.
   - Gen 10: Senseair CO2, SPS30 or PMS5003, SHT40, SGP41 on a 2.13" SSD1680
     e-paper (PM2.5 and CO2 as the headline), refreshed once a minute.
   - VOC and NOx indices come from Sensirion's gas index algorithm, fed every
     second.
7. Pulls OTA from `http://<domain>/sensors/airgradient:<serial>/generic/os/firmware.bin`
   at boot and every 60 s (5 min after a rejected image) and restarts after a
   successful update. `<domain>` is the Arduino `httpDomain` when set,
   otherwise `CONFIG_POC_OTA_HTTP_DOMAIN`.

## Compatibility with ONE / Open Air field devices

| Setting | Value | Why |
|---|---|---|
| Partition table | copy of the Arduino `partitions.csv` | OTA cannot change the table |
| Flash | DIO, 80 MHz, 4 MB | as in the release images |
| Minimum chip revision | v0.0 | the ESP-IDF 5.5 default (v0.3) is rejected on older chips |
| App rollback | on; the image marks itself valid | the field bootloader has rollback on |
| NVS | initialised before any component, never erased | `airgradient-wifi` and NimBLE erase NVS on some init errors |

## Gen 10 partition layout

`partitions_esp32c5.csv` is the Go layout plus a 56 KB coredump partition in
the space before `ota_0`.

Both builds write an ELF core dump to the `coredump` partition on a crash
(gen 9: the Arduino layout's 64 KB partition).

## Build

From the product folder, after sourcing ESP-IDF v5.5:

```sh
idf.py -B build/c3 -DSDKCONFIG=build/c3/sdkconfig build
idf.py -B build/c5 -DIDF_TARGET=esp32c5 -DSDKCONFIG=build/c5/sdkconfig build
```

`-DPOC_VERSION=<version>` (at most 31 characters) sets the version sent as
`current_firmware`. The C5 build applies `sdkconfig.defaults.esp32c5`
(partition table, gen 10 peripherals, watchdog on GPIO15).

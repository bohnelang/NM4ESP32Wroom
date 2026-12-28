# NM4ESP32Wroom — ESP-IDF headless port

This branch is the native ESP-IDF headless target for the **classic ESP32**
(ESP32-WROOM-32). Display hardware and display-specific dependencies are
intentionally excluded: ILI9341, ST7789, TFT_eSPI, XPT2046, PNGdec and QRCode.

## Build

Use ESP-IDF 5.x with the classic ESP32 target:

```sh
idf.py set-target esp32
idf.py menuconfig
idf.py build
idf.py -p PORT flash monitor
```

Set the station SSID and password under **NM4ESP32Wroom Configuration** if
that Kconfig menu is enabled in your local sdkconfig, or store credentials
under NVS namespace `nm4cfg` using keys `wifi_ssid` and `wifi_pass`.

The first headless foundation provides:
- ESP-IDF startup, NVS initialization and Wi-Fi station connection
- SNTP time synchronization using ESP-IDF's SNTP client
- a minimal HTTP `GET /health` JSON endpoint using the IDF HTTP server/cJSON

## Port status — important

This is an initial native ESP-IDF foundation, **not yet a complete BitsyMiner
port**. The original Arduino miner, Stratum protocol/session handling,
web configuration UI, monitor counters, JWT/authentication flow and mining
tasks still need to be migrated and integrated. The Arduino-only UI path and
the ILI9341/ST7789/touch/PNG/QR display code are deliberately not included.

ArduinoJson is replaced at the platform layer by ESP-IDF cJSON; NTPClient is
replaced by ESP-IDF SNTP. CustomJWT must be replaced with a native ESP-IDF
mbedTLS-based implementation when the original authentication call sites are
ported. The display libraries are not dependencies in this headless target.

## Hardware scope

Only `CONFIG_IDF_TARGET="esp32"` is supported. No ESP32-S2/S3/C3/C6 targets
or display variants are configured.

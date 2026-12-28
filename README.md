# NM4ESP32Wroom — ESP-IDF headless port

This branch is the native ESP-IDF headless target for the **classic ESP32**
(ESP32-WROOM-32). Display hardware and display-specific dependencies are
intentionally excluded: ILI9341, ST7789, TFT_eSPI, XPT2046, PNGdec and QRCode.

## Build

Use ESP-IDF 5.3.x or compatible with the classic ESP32 target:

```sh
idf.py set-target esp32
idf.py menuconfig
idf.py build
idf.py -p PORT flash monitor
```

Set the station SSID and password under **NM4ESP32Wroom Configuration**, or
store credentials under NVS namespace `nm4cfg` using keys `wifi_ssid` and
`wifi_pass`. NVS credentials take precedence over menuconfig defaults.

Once Wi-Fi is connected, the firmware starts an HTTP endpoint:
`GET http://<device-ip>/health`.

## Port status — important

This is an initial native ESP-IDF foundation, **not yet a complete BitsyMiner
port**. It currently provides:
- ESP-IDF startup and NVS initialization
- Wi-Fi station connection and retry handling
- SNTP time synchronization
- an HTTP health endpoint returning JSON via ESP-IDF cJSON

The original Arduino miner/SHA-256 engine, Stratum protocol/session handling,
web configuration UI, monitor counters, JWT/authentication flow and mining
tasks still need to be migrated and integrated. Arduino-only display paths and
all ILI9341/ST7789/touch/PNG/QR display code are intentionally omitted.

At the platform layer, ArduinoJson is replaced by ESP-IDF cJSON and NTPClient
by ESP-IDF SNTP. A native JWT implementation can use ESP-IDF mbedTLS when the
original authentication call sites are ported. TFT_eSPI, XPT2046_Touchscreen,
PNGdec and QRCode are not dependencies in this headless target.

## Hardware scope

Only `CONFIG_IDF_TARGET="esp32"` is supported. ESP32-S2/S3/C3/C6 targets and
all display variants are outside the scope of this branch.

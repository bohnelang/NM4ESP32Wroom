# NM4ESP32Wroom — ESP-IDF headless port

Native ESP-IDF project for the classic ESP32 / ESP32-WROOM-32 only. No
Arduino-as-component and no display variants are included.

## Build

Use ESP-IDF 5.3.x (or a compatible ESP-IDF 5.x release):

```sh
idf.py set-target esp32
idf.py menuconfig
idf.py build
idf.py -p PORT flash monitor
```

Set the station SSID/password under **NM4ESP32Wroom Configuration** or store
them in NVS namespace `nm4cfg`, keys `wifi_ssid` and `wifi_pass`. NVS values
take precedence over menuconfig defaults. Once connected, `GET /health`
returns Wi-Fi, uptime and mining counters.

## Implemented in this branch

- ESP-IDF startup, NVS initialization and Wi-Fi station connection/retry
- SNTP synchronization through ESP-IDF
- Native HTTP health endpoint (ESP-IDF HTTP server + cJSON)
- Isolated native SHA256(SHA256(80-byte-header)) mining engine using mbedTLS
- Nonce search, share/block target comparison, callback and counters

The mining engine accepts a fully assembled 80-byte header and little-endian
share/block targets via `mining_engine_start()`. It is not yet connected to a
pool; no mining job is generated until the Stratum job builder is ported.

## Remaining porting work

The original Arduino SHA hardware-register implementation, Stratum TCP client
and JSON-RPC parsing, coinbase/merkle job assembly, pool failover, web
configuration/authentication, JWT, persistent miner settings, monitoring and
submission queue still need to be migrated. This branch is a staged native
port, **not yet feature-complete and not yet a functional pool miner**.

At the platform layer, ArduinoJson is replaced by ESP-IDF cJSON and NTPClient
by ESP-IDF SNTP. A native JWT implementation can use ESP-IDF mbedTLS when
authentication is ported. TFT_eSPI, XPT2046_Touchscreen, PNGdec and QRCode are
intentionally absent.

## Hardware scope

Only `CONFIG_IDF_TARGET="esp32"` / ESP32-WROOM-32 is supported. ILI9341,
ST7789 and all other display paths are removed. ESP32-S2/S3/C3/C6 are out of
scope.

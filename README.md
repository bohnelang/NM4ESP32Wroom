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

Configure Wi-Fi SSID/password and the Stratum pool hostname, port, wallet and
pool password under **NM4ESP32Wroom Configuration**. Alternatively, Wi-Fi
credentials may be stored in NVS namespace `nm4cfg`, keys `wifi_ssid` and
`wifi_pass`. Once connected, `GET /health` returns Wi-Fi, uptime and mining
counters.

## Implemented

- ESP-IDF startup, NVS initialization and Wi-Fi station connection/retry
- SNTP synchronization through ESP-IDF
- Native HTTP health endpoint (ESP-IDF HTTP server + cJSON)
- Isolated native SHA256(SHA256(80-byte-header)) engine using mbedTLS
- Nonce search, share/block target comparison, callback and counters
- Native Stratum TCP connection loop, subscribe/authorize requests, and
  handling of `mining.notify` / `mining.set_difficulty` messages

## Remaining porting work

This is **not yet a functional pool miner**. The received Stratum job is logged
but coinbase/merkle/header assembly is still missing, as is feeding completed
jobs into `mining_engine_start()`. Submission JSON-RPC, response correlation,
pool failover, the original web configuration/authentication UI, JWT, full
persistent settings and monitor migration remain to be implemented.

At the platform layer, ArduinoJson is replaced by ESP-IDF cJSON and NTPClient
by ESP-IDF SNTP. A native JWT implementation can use ESP-IDF mbedTLS when
authentication is ported. TFT_eSPI, XPT2046_Touchscreen, PNGdec and QRCode are
intentionally absent.

## Hardware scope

Only `CONFIG_IDF_TARGET="esp32"` / ESP32-WROOM-32 is supported. ILI9341,
ST7789 and all other display paths are removed. ESP32-S2/S3/C3/C6 are out of
scope.

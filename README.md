# NM4ESP32Wroom — ESP-IDF headless port

Native ESP-IDF port targeting the classic ESP32 / ESP32-WROOM-32 only.
Arduino-as-component and all display variants are excluded.

## Build

Use ESP-IDF 5.3.x (or a compatible ESP-IDF 5.x release):

```sh
idf.py set-target esp32
idf.py menuconfig
idf.py build
idf.py -p PORT flash monitor
```

Configure Wi-Fi SSID/password and the Stratum pool hostname, port, wallet and
pool password under **NM4ESP32Wroom Configuration**. Wi-Fi credentials can
also be stored in NVS namespace `nm4cfg`, keys `wifi_ssid` and `wifi_pass`.
After connection, `GET /health` returns the device health/status response.

## Implemented

- ESP-IDF startup, NVS initialization and Wi-Fi station connection/retry
- SNTP synchronization through ESP-IDF
- Native HTTP health endpoint (ESP-IDF HTTP server + cJSON)
- mbedTLS double-SHA256 engine for 80-byte Bitcoin block headers
- Nonce search, pool-share and block-target comparison, and mining counters
- Native Stratum TCP client with subscribe/authorize and reconnect loop
- Handling of `mining.notify` and `mining.set_difficulty`
- Coinbase assembly with ExtraNonce1/ExtraNonce2 and double-SHA256
- Merkle-branch folding and Bitcoin header construction
- Compact `nBits` decoding and difficulty-derived share targets
- Queued `mining.submit` messages, plus accepted/rejected response logging

The GitHub Actions workflow compiles the classic ESP32 target using ESP-IDF
5.3.2. A successful CI compile verifies source/build integration; it does not
replace a hardware test or prove that a particular pool accepts submitted
shares.

## Not yet verified / remaining

- A real ESP32-WROOM-32 flash-and-run test against a live Stratum pool
- End-to-end verification of byte order and accepted shares against pool
  test vectors / a live pool
- TLS Stratum connections (current client uses plain TCP)
- Pool failover, robust connection health/timeout policy and full share
  response accounting
- Original web configuration/authentication UI, JWT, full persistent
  settings and monitor migration

At the platform layer, ArduinoJson is replaced by ESP-IDF cJSON and NTPClient
by ESP-IDF SNTP. TFT_eSPI, XPT2046_Touchscreen, PNGdec and QRCode are
intentionally absent.

## Hardware scope

Only `CONFIG_IDF_TARGET="esp32"` / ESP32-WROOM-32 is supported. ILI9341,
ST7789 and all other display paths are removed. ESP32-S2/S3/C3/C6 are out
of scope.

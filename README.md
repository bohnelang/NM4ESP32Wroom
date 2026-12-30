# NM4ESP32Wroom — ESP-IDF headless port

Native ESP-IDF port targeting the classic ESP32 / ESP32-WROOM-32 only.
Arduino-as-component and all display variants are excluded.

## Build

Use ESP-IDF 5.3.x or a compatible ESP-IDF release with the ESP-IDF
Component Manager installed. The cJSON library is resolved from the component
registry through `main/idf_component.yml`.

```sh
idf.py set-target esp32
idf.py reconfigure
idf.py menuconfig
idf.py build
idf.py -p PORT flash monitor
```

### Dependencies

**External Component Manager dependency** (the only package you need to add
with `idf.py add-dependency`):

```sh
idf.py add-dependency "espressif/cjson^1.7.19"
```

The command above writes the dependency to the main component manifest. This
repository already contains `main/idf_component.yml` with that dependency,
so when using this checkout you normally do not need to run the command
again; `idf.py reconfigure` resolves it automatically.

**ESP-IDF built-in components** used by `main/CMakeLists.txt`:

- `nvs_flash` — NVS configuration storage
- `esp_wifi` — Wi-Fi station
- `esp_event` — event loop
- `esp_netif` — network interfaces
- `esp_http_server` — HTTP health endpoint
- `esp_timer` — ESP timer services
- `lwip` — TCP/IP and Stratum TCP connection
- `mbedtls` — cryptographic support provided by ESP-IDF
- `esp_hw_support` — classic ESP32 SoC/DPORT hardware support

These are supplied by ESP-IDF itself and must **not** be added with
`idf.py add-dependency`.

The old component name `json` is intentionally not listed in
`REQUIRES`: cJSON is supplied by the external `espressif/cjson` package.
The C source continues to include `cJSON.h`.

Configure Wi-Fi SSID/password and the Stratum pool hostname, port, wallet and
pool password under **NM4ESP32Wroom Configuration**. Wi-Fi credentials can
also be stored in NVS namespace `nm4cfg`, keys `wifi_ssid` and `wifi_pass`.
After connection, `GET /health` returns the device health/status response.

## Implemented

- ESP-IDF startup, NVS initialization and Wi-Fi station connection/retry
- SNTP synchronization through ESP-IDF
- Native HTTP health endpoint (ESP-IDF HTTP server + cJSON)
- Classic ESP32 hardware SHA-256 accelerator for Bitcoin header, coinbase and merkle hashing
- Nonce search, pool-share and block-target comparison, and mining counters
- Native Stratum TCP client with subscribe/authorize and reconnect loop
- Handling of `mining.notify` and `mining.set_difficulty`
- Coinbase assembly with ExtraNonce1/ExtraNonce2 and hardware double-SHA256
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


### Classic ESP32 mining implementation

The mining hot path and Stratum job/merkle hashing use the classic ESP32 SHA accelerator through its memory-mapped registers (SHA_TEXT_BASE 0x3FF03000 and START/CONTINUE/LOAD/BUSY control registers). A startup SHA-256 test vector checks the peripheral output byte order before workers start.

Two FreeRTOS mining workers are pinned to CPU 0 and CPU 1 and scan disjoint nonce streams. The ESP32-WROOM-32 has one shared SHA accelerator, not one accelerator per core, so register transactions are serialized with a mutex; both cores run worker tasks, but SHA compression itself is shared hardware. This avoids register-state corruption and makes the dual-worker scheduling explicit.


### SHA-256 Worker-Zuordnung

- **Task 0 auf CPU 0:** verwendet ausschließlich den SHA-256-Beschleuniger des klassischen ESP32 über die SHA-MMIO-Register.
- **Task 1 auf CPU 1:** verwendet die Xtensa-LX6-Assembler-Implementierung aus [Assembly-Implementation-of-SHA-256-for-ESP32-LX6-Xtensa](https://github.com/bohnelang/Assembly-Implementation-of-SHA-256-for-ESP32-LX6-Xtensa), Datei `Version1 - C inline/sha256.c`. Die Funktion `sha256_compress_ring` wird als C-Code mit GCC-Extended-Assemblerliteral kompiliert; die enthaltenen Xtensa-Assemblerinstruktionen bleiben unverändert.
- Der CPU-1-Worker greift nicht auf die SHA-Hardware-Register zu. Beide Worker prüfen disjunkte Nonce-Folgen.
- Die allgemeine `mining_engine_sha256()`-Funktion für Stratum-Coinbase- und Merkle-Hashes nutzt ebenfalls die Xtensa-Assembler-Implementierung. Damit ist der Hardware-SHA-Pfad auf Task 0 begrenzt; der Hardware-Selbsttest wird beim Start von Task 0 ausgeführt.

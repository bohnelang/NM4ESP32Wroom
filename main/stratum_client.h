#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "cJSON.h"
typedef void (*stratum_notify_cb_t)(const cJSON *params);
typedef void (*stratum_difficulty_cb_t)(double difficulty);\ntypedef void (*stratum_subscribe_cb_t)(const char *extra_nonce1, size_t extra_nonce2_size);
esp_err_t stratum_client_start(const char *host, uint16_t port,
                               const char *wallet, const char *password,
                               stratum_notify_cb_t notify_cb,
                               stratum_difficulty_cb_t difficulty_cb,\n                               stratum_subscribe_cb_t subscribe_cb);

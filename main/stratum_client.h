#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "cJSON.h"
typedef void (*stratum_notify_cb_t)(const cJSON *params);
esp_err_t stratum_client_start(const char *host, uint16_t port,
                               const char *wallet, const char *password,
                               stratum_notify_cb_t notify_cb);

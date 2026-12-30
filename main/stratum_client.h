#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "cJSON.h"

typedef void (*stratum_notify_cb_t)(const cJSON *params);
typedef void (*stratum_difficulty_cb_t)(double difficulty);
typedef void (*stratum_subscribe_cb_t)(const char *extra_nonce1, size_t extra_nonce2_size);

esp_err_t stratum_client_start(const char *host, uint16_t port,
                               const char *wallet, const char *password,
                               stratum_notify_cb_t notify_cb,
                               stratum_difficulty_cb_t difficulty_cb,
                               stratum_subscribe_cb_t subscribe_cb);
esp_err_t stratum_client_submit_share(const char *job_id,
                                      const char *extra_nonce2_hex,
                                      const char *ntime_hex,
                                      uint32_t nonce,
                                      const char *version_bits_hex);

/* Discard queued shares when a new job replaces the active one. */
void stratum_client_clear_pending_shares(void);

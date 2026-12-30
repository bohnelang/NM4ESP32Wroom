#pragma once
#include <stddef.h>
#include "cJSON.h"
#include "mining_engine.h"
esp_err_t stratum_job_build(const cJSON *params, const char *extra_nonce1,
 size_t extra_nonce2_size, double difficulty, mining_job_t *job,
 char *job_id, size_t job_id_cap, char *extra_nonce2_hex,
 size_t extra_nonce2_cap, char ntime_hex[9]);

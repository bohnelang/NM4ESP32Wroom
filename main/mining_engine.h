#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    uint8_t header[80];       /* Bitcoin block header; nonce bytes are overwritten */
    uint8_t share_target[32]; /* little-endian target */
    uint8_t block_target[32]; /* little-endian target */
    uint32_t first_nonce;
    uint32_t nonce_stride;
    char pool_job_id[128];
    char extra_nonce2_hex[17];
    char ntime_hex[9];
    char version_bits_hex[9];
} mining_job_t;

typedef struct {
    uint64_t hashes;
    uint64_t shares;
    uint64_t blocks;
    uint32_t last_nonce;
    bool running;
} mining_stats_t;

typedef void (*mining_result_cb_t)(uint32_t nonce, const uint8_t hash[32],
                                   bool block_candidate, const mining_job_t *job, void *ctx);

esp_err_t mining_engine_sha256(const uint8_t *data, size_t length, uint8_t digest[32]);
esp_err_t mining_engine_init(mining_result_cb_t callback, void *ctx);
esp_err_t mining_engine_start(const mining_job_t *job);
esp_err_t mining_engine_set_share_target(const uint8_t target[32]);
void mining_engine_stop(void);
void mining_engine_get_stats(mining_stats_t *out);

/*
 * Convert Bitcoin pool difficulty to the 256-bit share target.
 * The target is returned little-endian, matching mining_engine_t.
 * Difficulty 1 uses the Bitcoin diff-1 target 00000000ffff0000...
 */
esp_err_t mining_target_from_difficulty(double difficulty, uint8_t target[32]);

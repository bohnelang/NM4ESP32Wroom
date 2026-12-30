#include "stratum_job.h"

#include "esp_random.h"
#include "mining_engine.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_COINBASE_BYTES 512

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool decode_hex(const char *src, uint8_t *dst, size_t bytes)
{
    if (!src || strlen(src) != bytes * 2) return false;
    for (size_t i = 0; i < bytes; ++i) {
        int hi = hex_value(src[i * 2]);
        int lo = hex_value(src[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        dst[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static bool append_hex(uint8_t *dst, size_t *used, const char *src)
{
    size_t chars = strlen(src);
    if ((chars & 1u) || (*used + chars / 2) > MAX_COINBASE_BYTES) return false;
    for (size_t i = 0; i < chars; i += 2) {
        int hi = hex_value(src[i]);
        int lo = hex_value(src[i + 1]);
        if (hi < 0 || lo < 0) return false;
        dst[(*used)++] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static void write_le32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
    dst[2] = (uint8_t)(value >> 16);
    dst[3] = (uint8_t)(value >> 24);
}

static bool parse_hex32(const cJSON *item, uint32_t *value)
{
    if (!cJSON_IsString(item) || strlen(item->valuestring) != 8) return false;
    char *end = NULL;
    unsigned long parsed = strtoul(item->valuestring, &end, 16);
    if (!end || *end != '\0') return false;
    *value = (uint32_t)parsed;
    return true;
}

static bool double_sha256(const uint8_t *data, size_t length, uint8_t out[32])
{
    uint8_t first[32];
    return mining_engine_sha256(data, length, first) == ESP_OK &&
           mining_engine_sha256(first, sizeof(first), out) == ESP_OK;
}

/* Compact nBits -> little-endian 256-bit target. Reject negative/overflow values. */
static bool compact_target(uint32_t compact, uint8_t out[32])
{
    uint8_t big_endian[32] = {0};
    unsigned exponent = compact >> 24;
    uint32_t mantissa = compact & 0x007fffff;

    if ((compact & 0x00800000u) || mantissa == 0 || exponent == 0 || exponent > 34)
        return false;

    if (exponent <= 3) {
        mantissa >>= 8u * (3u - exponent);
        big_endian[29] = (uint8_t)(mantissa >> 16);
        big_endian[30] = (uint8_t)(mantissa >> 8);
        big_endian[31] = (uint8_t)mantissa;
    } else {
        unsigned shift = exponent - 3;
        uint8_t bytes[3] = {
            (uint8_t)(mantissa >> 16),
            (uint8_t)(mantissa >> 8),
            (uint8_t)mantissa
        };
        for (unsigned i = 0; i < 3; ++i) {
            if (bytes[i] == 0) continue;
            int index = 31 - (int)(shift + 2u - i);
            if (index < 0) return false;
            big_endian[index] = bytes[i];
        }
    }

    for (size_t i = 0; i < 32; ++i) out[i] = big_endian[31 - i];
    return true;
}

esp_err_t stratum_job_build(const cJSON *params, const char *extra_nonce1,
                            size_t extra_nonce2_size, double difficulty,
                            mining_job_t *job, char *job_id, size_t job_id_cap,
                            char *extra_nonce2_hex, size_t extra_nonce2_cap,
                            char ntime_hex[9])
{
    if (!cJSON_IsArray(params) || !extra_nonce1 || !job || !job_id ||
        job_id_cap == 0 || !extra_nonce2_hex || !ntime_hex ||
        !isfinite(difficulty) || difficulty <= 0.0 ||
        extra_nonce2_size == 0 || extra_nonce2_size > 8 ||
        extra_nonce2_cap < (2 * extra_nonce2_size + 1)) {
        return ESP_ERR_INVALID_ARG;
    }

    const cJSON *id = cJSON_GetArrayItem(params, 0);
    const cJSON *prev_hash = cJSON_GetArrayItem(params, 1);
    const cJSON *coinbase1 = cJSON_GetArrayItem(params, 2);
    const cJSON *coinbase2 = cJSON_GetArrayItem(params, 3);
    const cJSON *branches = cJSON_GetArrayItem(params, 4);
    const cJSON *version_item = cJSON_GetArrayItem(params, 5);
    const cJSON *bits_item = cJSON_GetArrayItem(params, 6);
    const cJSON *ntime_item = cJSON_GetArrayItem(params, 7);

    uint32_t version, bits, ntime;
    if (!cJSON_IsString(id) || !cJSON_IsString(prev_hash) ||
        strlen(prev_hash->valuestring) != 64 ||
        !cJSON_IsString(coinbase1) || !cJSON_IsString(coinbase2) ||
        !cJSON_IsArray(branches) ||
        !parse_hex32(version_item, &version) ||
        !parse_hex32(bits_item, &bits) ||
        !parse_hex32(ntime_item, &ntime)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strlen(id->valuestring) + 1 > job_id_cap) return ESP_ERR_INVALID_SIZE;
    if ((strlen(extra_nonce1) & 1u) || strlen(extra_nonce1) > 64)
        return ESP_ERR_INVALID_ARG;

    uint8_t coinbase[MAX_COINBASE_BYTES];
    uint8_t coinbase_hash[32];
    uint8_t pair[64];
    uint8_t prev_hash_bytes[32];
    size_t coinbase_used = 0;

    if (!append_hex(coinbase, &coinbase_used, coinbase1->valuestring) ||
        !append_hex(coinbase, &coinbase_used, extra_nonce1)) {
        return ESP_ERR_INVALID_SIZE;
    }

    uint32_t random_words[2] = {esp_random(), esp_random()};
    static const char hex[] = "0123456789abcdef";
    uint8_t extra_nonce2[8];
    for (size_t i = 0; i < extra_nonce2_size; ++i) {
        extra_nonce2[i] = (uint8_t)(random_words[i / 4] >> (8u * (i % 4)));
        extra_nonce2_hex[i * 2] = hex[extra_nonce2[i] >> 4];
        extra_nonce2_hex[i * 2 + 1] = hex[extra_nonce2[i] & 0x0f];
    }
    extra_nonce2_hex[extra_nonce2_size * 2] = '\0';

    if (coinbase_used + extra_nonce2_size > sizeof(coinbase))
        return ESP_ERR_INVALID_SIZE;
    memcpy(coinbase + coinbase_used, extra_nonce2, extra_nonce2_size);
    coinbase_used += extra_nonce2_size;

    if (!append_hex(coinbase, &coinbase_used, coinbase2->valuestring))
        return ESP_ERR_INVALID_SIZE;
    if (!double_sha256(coinbase, coinbase_used, coinbase_hash))
        return ESP_FAIL;

    memcpy(pair, coinbase_hash, 32);
    const cJSON *branch = NULL;
    cJSON_ArrayForEach(branch, branches) {
        if (!cJSON_IsString(branch) ||
            !decode_hex(branch->valuestring, pair + 32, 32)) {
            return ESP_ERR_INVALID_ARG;
        }
        if (!double_sha256(pair, sizeof(pair), coinbase_hash)) return ESP_FAIL;
        memcpy(pair, coinbase_hash, 32);
    }

    if (!decode_hex(prev_hash->valuestring, prev_hash_bytes, 32))
        return ESP_ERR_INVALID_ARG;

    memset(job, 0, sizeof(*job));
    write_le32(job->header, version);

    /* Stratum encodes prevhash in 32-bit-word-swapped order. */
    for (size_t i = 0; i < 32; i += 4) {
        job->header[4 + i] = prev_hash_bytes[i + 3];
        job->header[5 + i] = prev_hash_bytes[i + 2];
        job->header[6 + i] = prev_hash_bytes[i + 1];
        job->header[7 + i] = prev_hash_bytes[i];
    }

    /* The serialized Bitcoin header stores the merkle root little-endian. */
    for (size_t i = 0; i < 32; ++i)
        job->header[36 + i] = pair[31 - i];

    write_le32(job->header + 68, ntime);
    write_le32(job->header + 72, bits);

    if (!compact_target(bits, job->block_target)) return ESP_ERR_INVALID_ARG;
    esp_err_t err = mining_target_from_difficulty(difficulty, job->share_target);
    if (err != ESP_OK) return err;

    job->first_nonce = esp_random();
    job->nonce_stride = 1;
    strlcpy(job_id, id->valuestring, job_id_cap);
    snprintf(ntime_hex, 9, "%08" PRIx32, ntime);
    strlcpy(job->pool_job_id, job_id, sizeof(job->pool_job_id));
    strlcpy(job->extra_nonce2_hex, extra_nonce2_hex, sizeof(job->extra_nonce2_hex));
    strlcpy(job->ntime_hex, ntime_hex, sizeof(job->ntime_hex));
    strlcpy(job->version_bits_hex, "00000000", sizeof(job->version_bits_hex));
    return ESP_OK;
}

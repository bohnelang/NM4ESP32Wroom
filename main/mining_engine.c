#include "mining_engine.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include <string.h>

static const char *TAG = "miner";
static TaskHandle_t s_task;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static mining_job_t s_job;
static mining_stats_t s_stats;
static mining_result_cb_t s_callback;
static void *s_callback_ctx;
static bool s_has_job;
static uint32_t s_job_generation;

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static bool hash_meets_target(const uint8_t hash[32], const uint8_t target[32])
{
    /* SHA-256 emits the conventional big-endian digest; pool targets are
       stored little-endian. Compare the most-significant bytes first. */
    for (int i = 0; i < 32; ++i) {
        uint8_t target_byte = target[31 - i];
        if (hash[i] < target_byte) return true;
        if (hash[i] > target_byte) return false;
    }
    return true;
}

static esp_err_t double_sha256(const uint8_t header[80], uint8_t digest[32])
{
    uint8_t first[32];
    int rc = mbedtls_sha256(header, 80, first, 0);
    if (rc != 0) return ESP_FAIL;
    rc = mbedtls_sha256(first, sizeof(first), digest, 0);
    return rc == 0 ? ESP_OK : ESP_FAIL;
}

static bool load_job(mining_job_t *job, uint32_t *generation)
{
    bool available;
    portENTER_CRITICAL(&s_lock);
    available = s_has_job;
    if (available) {
        *job = s_job;
        *generation = s_job_generation;
        s_stats.running = true;
    } else {
        s_stats.running = false;
    }
    portEXIT_CRITICAL(&s_lock);
    return available;
}

static bool job_is_current(uint32_t generation)
{
    bool current;
    portENTER_CRITICAL(&s_lock);
    current = s_has_job && s_job_generation == generation;
    portEXIT_CRITICAL(&s_lock);
    return current;
}

static void miner_task(void *arg)
{
    (void)arg;
    uint8_t header[80], hash[32];
    for (;;) {
        mining_job_t job;
        uint32_t generation;
        if (!load_job(&job, &generation)) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        memcpy(header, job.header, sizeof(header));
        uint32_t nonce = job.first_nonce;

        /* A new notify must interrupt the previous job immediately. */
        while (job_is_current(generation)) {
            put_le32(&header[76], nonce);
            if (double_sha256(header, hash) == ESP_OK &&
                hash_meets_target(hash, job.share_target)) {
                bool block = hash_meets_target(hash, job.block_target);
                portENTER_CRITICAL(&s_lock);
                if (s_job_generation == generation) {
                    s_stats.shares++;
                    if (block) s_stats.blocks++;
                }
                portEXIT_CRITICAL(&s_lock);
                /*
                 * A notify may arrive between the hash check and callback.
                 * Re-check the generation so an obsolete job is not reported
                 * as a valid share after the pool has replaced it.
                 */
                if (s_callback && job_is_current(generation))
                    s_callback(nonce, hash, block, &job, s_callback_ctx);
            }
            portENTER_CRITICAL(&s_lock);
            s_stats.hashes++;
            s_stats.last_nonce = nonce;
            portEXIT_CRITICAL(&s_lock);
            nonce += job.nonce_stride ? job.nonce_stride : 1;
            if ((nonce & 0x3ffu) == 0) taskYIELD();
        }
    }
}

esp_err_t mining_engine_init(mining_result_cb_t callback, void *ctx)
{
    s_callback = callback;
    s_callback_ctx = ctx;
    if (!s_task && xTaskCreatePinnedToCore(miner_task, "miner", 4096, NULL,
                                            5, &s_task, 1) != pdPASS) {
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "Native software SHA-256 miner ready");
    return ESP_OK;
}

esp_err_t mining_engine_start(const mining_job_t *job)
{
    if (!job) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s_lock);
    memcpy(&s_job, job, sizeof(s_job));
    ++s_job_generation;
    s_has_job = true;
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

esp_err_t mining_engine_set_share_target(const uint8_t target[32])
{
    if (!target) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s_lock);
    if (!s_has_job) {
        portEXIT_CRITICAL(&s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    memcpy(s_job.share_target, target, 32);
    ++s_job_generation;
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

void mining_engine_stop(void)
{
    portENTER_CRITICAL(&s_lock);
    s_has_job = false;
    ++s_job_generation;
    portEXIT_CRITICAL(&s_lock);
}

void mining_engine_get_stats(mining_stats_t *out)
{
    if (!out) return;
    portENTER_CRITICAL(&s_lock);
    *out = s_stats;
    portEXIT_CRITICAL(&s_lock);
}

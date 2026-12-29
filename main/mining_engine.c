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
static volatile bool s_has_job;

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* SHA256(SHA256(header)); mbedTLS digest bytes are compared as a little-endian
 * Bitcoin uint256, i.e. from byte 31 down to byte 0 against the LE target. */
static bool hash_meets_target(const uint8_t hash[32], const uint8_t target[32])
{
    for (int i = 31; i >= 0; --i) {
        if (hash[i] < target[i]) return true;
        if (hash[i] > target[i]) return false;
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

static void miner_task(void *arg)
{
    (void)arg;
    uint8_t header[80], hash[32];
    uint32_t nonce = 0;
    for (;;) {
        if (!s_has_job) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        mining_job_t job;
        portENTER_CRITICAL(&s_lock);
        job = s_job;
        portEXIT_CRITICAL(&s_lock);
        memcpy(header, job.header, sizeof(header));
        nonce = job.first_nonce;
        s_stats.running = true;

        while (s_has_job) {
            put_le32(&header[76], nonce);
            if (double_sha256(header, hash) == ESP_OK &&
                hash_meets_target(hash, job.share_target)) {
                bool block = hash_meets_target(hash, job.block_target);
                portENTER_CRITICAL(&s_lock);
                s_stats.shares++;
                if (block) s_stats.blocks++;
                portEXIT_CRITICAL(&s_lock);
                if (s_callback) s_callback(nonce, hash, block, s_callback_ctx);
            }
            portENTER_CRITICAL(&s_lock);
            s_stats.hashes++;
            s_stats.last_nonce = nonce;
            portEXIT_CRITICAL(&s_lock);
            nonce += job.nonce_stride ? job.nonce_stride : 1;
            if ((nonce & 0x3ffu) == 0) taskYIELD();
        }
        s_stats.running = false;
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
    s_has_job = true;
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

void mining_engine_stop(void)
{
    s_has_job = false;
}

void mining_engine_get_stats(mining_stats_t *out)
{
    if (!out) return;
    portENTER_CRITICAL(&s_lock);
    *out = s_stats;
    portEXIT_CRITICAL(&s_lock);
}

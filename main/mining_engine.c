#include "mining_engine.h"
#include "sha256.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "soc/dport_reg.h"
#include "soc/dport_access.h"
#include "soc/soc.h"

#include <string.h>
#include <stdint.h>

#define SHA_TEXT_BASE       0x3FF03000u
#define SHA_START_REG       0x3FF03090u
#define SHA_CONTINUE_REG    0x3FF03094u
#define SHA_LOAD_REG        0x3FF03098u
#define SHA_BUSY_REG        0x3FF0309Cu

static const char *TAG = "miner";
static TaskHandle_t s_tasks[2];
static SemaphoreHandle_t s_sha_mutex;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static mining_job_t s_job;
static mining_stats_t s_stats;
static mining_result_cb_t s_callback;
static void *s_callback_ctx;
static bool s_has_job;
static bool s_worker_active[2];
static uint32_t s_job_generation;
static bool s_digest_words_little_endian;

static volatile uint32_t *const s_sha_text =
    (volatile uint32_t *)(uintptr_t)SHA_TEXT_BASE;
static volatile uint32_t *const s_sha_start =
    (volatile uint32_t *)(uintptr_t)SHA_START_REG;
static volatile uint32_t *const s_sha_continue =
    (volatile uint32_t *)(uintptr_t)SHA_CONTINUE_REG;
static volatile uint32_t *const s_sha_load =
    (volatile uint32_t *)(uintptr_t)SHA_LOAD_REG;
static volatile uint32_t *const s_sha_busy =
    (volatile uint32_t *)(uintptr_t)SHA_BUSY_REG;

static inline void sha_memw(void)
{
    __asm__ __volatile__("memw" ::: "memory");
}

static inline void sha_wait_idle(void)
{
    while (*s_sha_busy != 0) {
        /* The SHA peripheral completes each operation in hardware. */
    }
    sha_memw();
}

static inline void sha_start(void)
{
    *s_sha_start = 1;
    sha_memw();
    sha_wait_idle();
}

static inline void sha_continue(void)
{
    *s_sha_continue = 1;
    sha_memw();
    sha_wait_idle();
}

static inline void sha_load(void)
{
    *s_sha_load = 1;
    sha_memw();
    sha_wait_idle();
}

static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

static void write_be32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

static void write_le32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

/* Check the raw SHA register byte order against the published SHA-256("") vector. */
static esp_err_t sha_hardware_self_test(void)
{
    static const uint8_t expected[32] = {
        0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,
        0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24,
        0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,
        0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55
    };
    uint8_t candidate[32];
    bool little_match = true;
    bool big_match = true;

    xSemaphoreTake(s_sha_mutex, portMAX_DELAY);
    for (unsigned i = 0; i < 16; ++i) s_sha_text[i] = 0;
    s_sha_text[0] = 0x80000000u;
    s_sha_text[15] = 0;
    sha_start();
    sha_load();

    for (unsigned i = 0; i < 8; ++i)
        write_le32(candidate + i * 4, s_sha_text[i]);
    if (memcmp(candidate, expected, sizeof(expected)) != 0) little_match = false;

    for (unsigned i = 0; i < 8; ++i)
        write_be32(candidate + i * 4, s_sha_text[i]);
    if (memcmp(candidate, expected, sizeof(expected)) != 0) big_match = false;

    if (!little_match && !big_match) {
        xSemaphoreGive(s_sha_mutex);
        return ESP_FAIL;
    }
    s_digest_words_little_endian = little_match;
    xSemaphoreGive(s_sha_mutex);
    return ESP_OK;
}


esp_err_t mining_engine_sha256(const uint8_t *data, size_t length, uint8_t digest[32])
{
    if ((!data && length != 0) || !digest)
        return ESP_ERR_INVALID_ARG;
    if (!s_sha_mutex) return ESP_ERR_INVALID_STATE;

    xSemaphoreTake(s_sha_mutex, portMAX_DELAY);

    const uint8_t *cursor = data;
    size_t remaining = length;
    bool first_block = true;

    while (remaining >= 64) {
        for (unsigned i = 0; i < 16; ++i)
            s_sha_text[i] = read_be32(cursor + i * 4);
        if (first_block) sha_start();
        else sha_continue();
        sha_load();
        first_block = false;
        cursor += 64;
        remaining -= 64;
    }

    uint8_t final_block[64] = {0};
    if (remaining) memcpy(final_block, cursor, remaining);
    final_block[remaining] = 0x80;

    if (remaining >= 56) {
        for (unsigned i = 0; i < 16; ++i)
            s_sha_text[i] = read_be32(final_block + i * 4);
        if (first_block) sha_start();
        else sha_continue();
        sha_load();
        first_block = false;
        memset(final_block, 0, sizeof(final_block));
    }

    const uint64_t bit_length = (uint64_t)length * 8u;
    for (unsigned i = 0; i < 14; ++i)
        s_sha_text[i] = read_be32(final_block + i * 4);
    s_sha_text[14] = (uint32_t)(bit_length >> 32);
    s_sha_text[15] = (uint32_t)bit_length;
    if (first_block) sha_start();
    else sha_continue();
    sha_load();

    for (unsigned i = 0; i < 8; ++i) {
        if (s_digest_words_little_endian)
            write_le32(digest + i * 4, s_sha_text[i]);
        else
            write_be32(digest + i * 4, s_sha_text[i]);
    }

    xSemaphoreGive(s_sha_mutex);
    return ESP_OK;
}

static bool hash_meets_target(const uint8_t hash[32], const uint8_t target[32])
{
    /* Digest is big-endian; pool targets are stored little-endian. */
    for (int i = 0; i < 32; ++i) {
        uint8_t target_byte = target[31 - i];
        if (hash[i] < target_byte) return true;
        if (hash[i] > target_byte) return false;
    }
    return true;
}

/*
 * Prepare the SHA-256 state after the first 64 bytes of the Bitcoin header.
 * Each worker owns its own copy of this midstate. The peripheral is shared,
 * therefore every register sequence is protected by s_sha_mutex.
 */
static void sha256_header_midstate(const uint8_t header[80], uint32_t midstate[8])
{
    xSemaphoreTake(s_sha_mutex, portMAX_DELAY);

    for (unsigned i = 0; i < 16; ++i)
        s_sha_text[i] = read_be32(header + (i * 4));

    sha_start();
    sha_load();

    for (unsigned i = 0; i < 8; ++i)
        midstate[i] = s_digest_words_little_endian
            ? __builtin_bswap32(s_sha_text[i]) : s_sha_text[i];

    xSemaphoreGive(s_sha_mutex);
}

/*
 * Hardware equivalent of BitsyMiner's miner_sha256_loop1:
 * import the precomputed first-block state, continue with the nonce block,
 * then hash the 32-byte first digest once more.
 */
static void sha256d_header_hw(const uint8_t header[80], uint32_t nonce,
                              const uint32_t midstate[8], uint8_t digest[32])
{
    xSemaphoreTake(s_sha_mutex, portMAX_DELAY);

    for (unsigned i = 0; i < 16; ++i)
        s_sha_text[i] = 0;
    sha_start();

    for (unsigned i = 0; i < 8; ++i)
        s_sha_text[i] = midstate[i];
    sha_load();

    s_sha_text[0] = read_be32(header + 64);
    s_sha_text[1] = read_be32(header + 68);
    s_sha_text[2] = read_be32(header + 72);
    /* Bitcoin serializes the nonce little-endian; SHA consumes big-endian words. */
    s_sha_text[3] = __builtin_bswap32(nonce);
    s_sha_text[4] = 0x80000000u;
    for (unsigned i = 5; i < 15; ++i)
        s_sha_text[i] = 0;
    s_sha_text[15] = 0x00000280u;

    sha_continue();
    sha_load();

    /* Normalize the first digest words before using them as the second input block. */
    if (s_digest_words_little_endian) {
        for (unsigned i = 0; i < 8; ++i)
            s_sha_text[i] = __builtin_bswap32(s_sha_text[i]);
    }
    s_sha_text[8] = 0x80000000u;
    s_sha_text[15] = 0x00000100u;
    sha_start();
    sha_load();

    for (unsigned i = 0; i < 8; ++i) {
        if (s_digest_words_little_endian)
            write_le32(digest + (i * 4), s_sha_text[i]);
        else
            write_be32(digest + (i * 4), s_sha_text[i]);
    }

    xSemaphoreGive(s_sha_mutex);
}


/*
 * CPU1-only software SHA-256 path. sha2563() uses the upstream Xtensa LX6
 * sha256_compress_ring assembler unchanged; it does not touch SHA MMIO.
 */
static void sha256d_header_asm(const uint8_t header[80], uint8_t digest[32])
{
    miner_sha256_hash context;
    uint8_t first_digest[32];
    uint8_t header_copy[80];

    memcpy(header_copy, header, sizeof(header_copy));
    sha2563(&context, header_copy, sizeof(header_copy));
    memcpy(first_digest, context.bytes, sizeof(first_digest));
    sha2563(&context, first_digest, sizeof(first_digest));
    memcpy(digest, context.bytes, 32);
}

static bool load_job(mining_job_t *job, uint32_t *generation)
{
    bool available;
    portENTER_CRITICAL(&s_lock);
    available = s_has_job;
    if (available) {
        *job = s_job;
        *generation = s_job_generation;
    }
    s_stats.running = s_worker_active[0] || s_worker_active[1];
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

static void set_worker_active(unsigned core, bool active)
{
    portENTER_CRITICAL(&s_lock);
    s_worker_active[core] = active;
    s_stats.running = s_worker_active[0] || s_worker_active[1];
    portEXIT_CRITICAL(&s_lock);
}

static void miner_task(void *arg)
{
    const unsigned core = (unsigned)(uintptr_t)arg;
    uint8_t header[80];
    uint8_t hash[32];
    uint32_t midstate[8];
    uint32_t cached_generation = UINT32_MAX;

    for (;;) {
        mining_job_t job;
        uint32_t generation;

        if (!load_job(&job, &generation)) {
            set_worker_active(core, false);
            cached_generation = UINT32_MAX;
            vTaskDelay(pdMS_TO_TICKS(40));
            continue;
        }

        if (generation != cached_generation) {
            memcpy(header, job.header, sizeof(header));
            if (core == 0) {
                sha256_header_midstate(header, midstate);
            }
            cached_generation = generation;
            set_worker_active(core, true);
        }

        /*
         * The two workers scan disjoint nonce streams:
         * core 0: first_nonce, first_nonce + 2*stride, ...
         * core 1: first_nonce + stride, first_nonce + 3*stride, ...
         */
        const uint32_t stride = job.nonce_stride ? job.nonce_stride : 1u;
        uint32_t nonce = job.first_nonce + (core * stride);
        const uint32_t nonce_step = stride * 2u;

        while (job_is_current(generation)) {
            if (core == 0) {
                sha256d_header_hw(header, nonce, midstate, hash);
            } else {
                sha256d_header_asm(header, hash);
            }

            if (hash_meets_target(hash, job.share_target)) {
                bool block = hash_meets_target(hash, job.block_target);

                portENTER_CRITICAL(&s_lock);
                if (s_job_generation == generation) {
                    s_stats.shares++;
                    if (block) s_stats.blocks++;
                }
                portEXIT_CRITICAL(&s_lock);

                if (s_callback && job_is_current(generation))
                    s_callback(nonce, hash, block, &job, s_callback_ctx);
            }

            portENTER_CRITICAL(&s_lock);
            s_stats.hashes++;
            s_stats.last_nonce = nonce;
            portEXIT_CRITICAL(&s_lock);

            nonce += nonce_step;
            if ((nonce & 0x3ffu) == 0) taskYIELD();
        }

        set_worker_active(core, false);
        cached_generation = UINT32_MAX;
    }
}

esp_err_t mining_engine_init(mining_result_cb_t callback, void *ctx)
{
    s_callback = callback;
    s_callback_ctx = ctx;

    if (!s_sha_mutex) {
        s_sha_mutex = xSemaphoreCreateMutex();
        if (!s_sha_mutex) return ESP_ERR_NO_MEM;
    }

    /* Enable and release reset for the classic ESP32 SHA accelerator. */
    DPORT_REG_SET_BIT(DPORT_PERI_CLK_EN_REG, DPORT_PERI_EN_SHA);
    DPORT_REG_CLR_BIT(DPORT_PERI_RST_EN_REG,
                DPORT_PERI_EN_SHA | DPORT_PERI_EN_SECUREBOOT);

    if (sha_hardware_self_test() != ESP_OK) {
        ESP_LOGE(TAG, "SHA accelerator self-test failed; refusing to mine");
        return ESP_FAIL;
    }

    if (!s_tasks[0]) {
        if (xTaskCreatePinnedToCore(miner_task, "miner0", 4096,
                                    (void *)(uintptr_t)0, 1,
                                    &s_tasks[0], 0) != pdPASS) {
            s_tasks[0] = NULL;
            return ESP_ERR_NO_MEM;
        }
    }

    if (!s_tasks[1]) {
        if (xTaskCreatePinnedToCore(miner_task, "miner1", 4096,
                                    (void *)(uintptr_t)1, 5,
                                    &s_tasks[1], 1) != pdPASS) {
            vTaskDelete(s_tasks[0]);
            s_tasks[0] = NULL;
            return ESP_ERR_NO_MEM;
        }
    }

    ESP_LOGI(TAG, "Miner ready: CPU0 uses ESP32 SHA hardware; CPU1 uses Xtensa assembly SHA-256");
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

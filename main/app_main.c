#include "app_config.h"
#include "http_service.h"
#include "mining_engine.h"
#include "storage.h"
#include "stratum_client.h"\n#include "stratum_job.h"
#include "wifi_service.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <string.h>

static const char *TAG = APP_NAME;\nstatic char s_extra_nonce1[65];\nstatic size_t s_extra_nonce2_size;\nstatic double s_pool_difficulty = 1.0;\nstatic char s_job_id[128], s_extra_nonce2[17], s_ntime[9];

static void time_service_start(void)
{
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, APP_DEFAULT_NTP_SERVER);
    esp_sntp_init();
}

static void mining_result(uint32_t nonce, const uint8_t hash[32],
                          bool block_candidate, void *ctx)
{
    (void)hash; (void)ctx;
    ESP_LOGI("miner", "%s candidate nonce=%08" PRIx32,
             block_candidate ? "Block" : "Share", nonce);
}

static void stratum_difficulty(double difficulty)
{
    uint8_t target[32];
    esp_err_t err = mining_target_from_difficulty(difficulty, target);
    if (err == ESP_OK) err = mining_engine_set_share_target(target);
    if (err != ESP_OK)
        ESP_LOGI("stratum", "Difficulty %.8g cached; target applies when next job arrives", difficulty);
}

static void stratum_notify(const cJSON *params)
{
    char *json = cJSON_PrintUnformatted(params);
    if (json) {
        ESP_LOGI("stratum", "Job notification received (%u bytes); job assembly pending",
                 (unsigned)strlen(json));
        cJSON_free(json);
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "%s %s starting (headless / ESP32-WROOM-32)", APP_NAME, APP_VERSION);
    ESP_ERROR_CHECK(storage_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(mining_engine_init(mining_result, NULL));

    esp_err_t wifi_err = wifi_service_start();
    if (wifi_err == ESP_OK) {
        time_service_start();
        ESP_ERROR_CHECK(http_service_start());
        ESP_LOGI(TAG, "HTTP health endpoint available at http://<device-ip>/health");
        if (CONFIG_APP_POOL_HOST[0] && CONFIG_APP_WALLET[0]) {
            ESP_ERROR_CHECK(stratum_client_start(CONFIG_APP_POOL_HOST,
                CONFIG_APP_POOL_PORT, CONFIG_APP_WALLET,
                CONFIG_APP_POOL_PASSWORD, stratum_notify, stratum_difficulty, stratum_subscribed));
        } else {
            ESP_LOGW(TAG, "Pool host/wallet not configured; Stratum remains disabled");
        }
    } else {
        ESP_LOGW(TAG, "Wi-Fi not started (%s); configure credentials before enabling network services",
                 esp_err_to_name(wifi_err));
    }

    for (;;) vTaskDelay(pdMS_TO_TICKS(10000));
}

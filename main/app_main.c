#include "app_config.h"
#include "http_service.h"
#include "mining_engine.h"
#include "storage.h"
#include "wifi_service.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>

static const char *TAG = APP_NAME;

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
    } else {
        ESP_LOGW(TAG, "Wi-Fi not started (%s); configure credentials before enabling network services",
                 esp_err_to_name(wifi_err));
    }

    for (;;) vTaskDelay(pdMS_TO_TICKS(10000));
}

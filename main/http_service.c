#include "http_service.h"
#include "app_config.h"
#include "wifi_service.h"
#include "mining_engine.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "cJSON.h"
#include <stdio.h>

static esp_err_t status_get(httpd_req_t *req)
{
    mining_stats_t stats = {0};
    mining_engine_get_stats(&stats);
    cJSON *root = cJSON_CreateObject();
    if (!root) return ESP_ERR_NO_MEM;
    cJSON_AddStringToObject(root, "name", APP_NAME);
    cJSON_AddStringToObject(root, "version", APP_VERSION);
    cJSON_AddStringToObject(root, "target", "esp32");
    cJSON_AddBoolToObject(root, "wifi_connected", wifi_service_is_connected());
    cJSON_AddNumberToObject(root, "uptime_ms", (double)(esp_timer_get_time() / 1000));
    cJSON_AddNumberToObject(root, "hashes", (double)stats.hashes);
    cJSON_AddNumberToObject(root, "shares", (double)stats.shares);
    cJSON_AddNumberToObject(root, "blocks", (double)stats.blocks);
    cJSON_AddNumberToObject(root, "last_nonce", (double)stats.last_nonce);
    cJSON_AddBoolToObject(root, "mining", stats.running);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!body) return ESP_ERR_NO_MEM;
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_sendstr(req, body);
    cJSON_free(body);
    return err;
}

esp_err_t http_service_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = APP_HTTP_PORT;
    httpd_handle_t server = NULL;
    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) return err;

    const httpd_uri_t health = {
        .uri = "/health", .method = HTTP_GET, .handler = status_get, .user_ctx = NULL
    };
    const httpd_uri_t stats = {
        .uri = "/stats", .method = HTTP_GET, .handler = status_get, .user_ctx = NULL
    };
    err = httpd_register_uri_handler(server, &health);
    if (err != ESP_OK) return err;
    return httpd_register_uri_handler(server, &stats);
}

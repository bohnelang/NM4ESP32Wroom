#include "storage.h"
#include "app_config.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <string.h>

esp_err_t storage_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

esp_err_t storage_get_wifi(char *ssid, size_t ssid_len,
                           char *password, size_t password_len)
{
    if (!ssid || !password || ssid_len == 0 || password_len == 0) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(APP_NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) return err;
    size_t s = ssid_len, p = password_len;
    err = nvs_get_str(h, APP_NVS_KEY_WIFI_SSID, ssid, &s);
    if (err == ESP_OK) err = nvs_get_str(h, APP_NVS_KEY_WIFI_PASS, password, &p);
    nvs_close(h);
    return err;
}

esp_err_t storage_set_wifi(const char *ssid, const char *password)
{
    if (!ssid || !password || strlen(ssid) > 32 || strlen(password) > 63) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(APP_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, APP_NVS_KEY_WIFI_SSID, ssid);
    if (err == ESP_OK) err = nvs_set_str(h, APP_NVS_KEY_WIFI_PASS, password);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

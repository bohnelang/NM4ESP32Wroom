#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

esp_err_t storage_init(void);
esp_err_t storage_get_wifi(char *ssid, size_t ssid_len,
                           char *password, size_t password_len);
esp_err_t storage_set_wifi(const char *ssid, const char *password);

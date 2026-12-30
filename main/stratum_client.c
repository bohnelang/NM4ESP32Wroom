#include "stratum_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *TAG = "stratum";
static char s_host[128], s_wallet[160], s_password[96];
static uint16_t s_port;
static stratum_notify_cb_t s_notify;
static stratum_difficulty_cb_t s_difficulty;\nstatic stratum_subscribe_cb_t s_subscribe;
static TaskHandle_t s_task;
static uint32_t s_rpc_id;

static int send_all(int fd, const char *data, size_t length)
{
    size_t sent = 0;
    while (sent < length) {
        int n = send(fd, data + sent, length - sent, 0);
        if (n <= 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

static int send_rpc(int fd, const char *method, cJSON *params)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) { cJSON_Delete(params); return -1; }
    cJSON_AddNumberToObject(root, "id", ++s_rpc_id);
    cJSON_AddStringToObject(root, "method", method);
    cJSON_AddItemToObject(root, "params", params);
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) return -1;
    size_t len = strlen(json);
    char *line = malloc(len + 2);
    if (!line) { cJSON_free(json); return -1; }
    memcpy(line, json, len);
    line[len] = '\n';
    line[len + 1] = 0;
    int rc = send_all(fd, line, len + 1);
    free(line);
    cJSON_free(json);
    return rc;
}

static bool line_is_response_id(const char *line, uint32_t wanted)
{
    cJSON *root = cJSON_Parse(line);
    if (!root) return false;
    cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
    bool match = cJSON_IsNumber(id) && id->valueint == (int)wanted;
    cJSON_Delete(root);
    return match;
}

static void handle_line(char *line)
{
    cJSON *root = cJSON_Parse(line);
    if (!root) return;
    cJSON *method = cJSON_GetObjectItemCaseSensitive(root, "method");
    cJSON *params = cJSON_GetObjectItemCaseSensitive(root, "params");
    if (cJSON_IsString(method) && params) {
        if (strcmp(method->valuestring, "mining.notify") == 0) {
            ESP_LOGI(TAG, "Received mining.notify job");
            if (s_notify) s_notify(params);
        } else if (strcmp(method->valuestring, "mining.set_difficulty") == 0) {
            cJSON *difficulty = cJSON_GetArrayItem(params, 0);
            if (cJSON_IsNumber(difficulty) && difficulty->valuedouble > 0.0) {
                ESP_LOGI(TAG, "Pool difficulty: %.8g", difficulty->valuedouble);
                if (s_difficulty) s_difficulty(difficulty->valuedouble);
            }
        }
    }
    cJSON_Delete(root);
}

static int connect_pool(void)
{
    char port[8];
    snprintf(port, sizeof(port), "%u", (unsigned)s_port);
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(s_host, port, &hints, &res) != 0 || !res) return -1;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0 && connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static bool receive_line(int fd, char *buffer, size_t capacity, size_t *used,
                         char *line, size_t line_capacity)
{
    for (;;) {
        char *newline = memchr(buffer, '\n', *used);
        if (newline) {
            size_t len = (size_t)(newline - buffer);
            if (len >= line_capacity) return false;
            memcpy(line, buffer, len);
            line[len] = 0;
            size_t remaining = *used - len - 1;
            memmove(buffer, newline + 1, remaining);
            *used = remaining;
            return true;
        }
        if (*used >= capacity - 1) return false;
        int n = recv(fd, buffer + *used, capacity - *used - 1, 0);
        if (n <= 0) return false;
        *used += (size_t)n;
        buffer[*used] = 0;
    }
}

static void stratum_task(void *arg)
{
    (void)arg;
    char rx[2048], line[2048];
    for (;;) {
        int fd = connect_pool();
        if (fd < 0) {
            ESP_LOGW(TAG, "Pool connection failed; retrying in 10 seconds");
            vTaskDelay(pdMS_TO_TICKS(10000));
            continue;
        }
        ESP_LOGI(TAG, "Connected to %s:%u", s_host, (unsigned)s_port);
        s_rpc_id = 0;
        size_t used = 0;
        cJSON *subscribe_params = cJSON_CreateArray();
        if (!subscribe_params) {
            close(fd); vTaskDelay(pdMS_TO_TICKS(5000)); continue;
        }
        cJSON_AddItemToArray(subscribe_params, cJSON_CreateString("NM4ESP32Wroom/0.1.0"));
        if (send_rpc(fd, "mining.subscribe", subscribe_params) != 0) {
            close(fd); vTaskDelay(pdMS_TO_TICKS(5000)); continue;
        }

        bool subscribed = false;
        while (receive_line(fd, rx, sizeof(rx), &used, line, sizeof(line))) {
            if (line_is_response_id(line, 1)) {
                subscribed = true;
                break;
            }
            handle_line(line);
        }

        bool authorized = false;
        if (subscribed) {
            cJSON *auth_params = cJSON_CreateArray();
            if (auth_params) {
                cJSON_AddItemToArray(auth_params, cJSON_CreateString(s_wallet));
                cJSON_AddItemToArray(auth_params, cJSON_CreateString(s_password));
                if (send_rpc(fd, "mining.authorize", auth_params) == 0) {
                    while (receive_line(fd, rx, sizeof(rx), &used, line, sizeof(line))) {
                        if (line_is_response_id(line, 2)) {
                            cJSON *response = cJSON_Parse(line);
                            cJSON *result = response ? cJSON_GetObjectItem(response, "result") : NULL;
                            authorized = cJSON_IsTrue(result);
                            if (response) cJSON_Delete(response);
                            break;
                        }
                        handle_line(line);
                    }
                }
            }
        }

        if (authorized) {
            ESP_LOGI(TAG, "Pool authorization accepted");
            while (receive_line(fd, rx, sizeof(rx), &used, line, sizeof(line)))
                handle_line(line);
        } else {
            ESP_LOGW(TAG, "Pool subscription/authorization failed or connection closed");
        }
        shutdown(fd, SHUT_RDWR);
        close(fd);
        ESP_LOGW(TAG, "Pool disconnected; reconnecting");
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

esp_err_t stratum_client_start(const char *host, uint16_t port,
                               const char *wallet, const char *password,
                               stratum_notify_cb_t notify_cb,
                               stratum_difficulty_cb_t difficulty_cb,\n                               stratum_subscribe_cb_t subscribe_cb)
{
    if (!host || !*host || !wallet || !*wallet || !password || !port)
        return ESP_ERR_INVALID_ARG;
    if (strlen(host) >= sizeof(s_host) || strlen(wallet) >= sizeof(s_wallet) ||
        strlen(password) >= sizeof(s_password)) return ESP_ERR_INVALID_SIZE;
    strlcpy(s_host, host, sizeof(s_host));
    strlcpy(s_wallet, wallet, sizeof(s_wallet));
    strlcpy(s_password, password, sizeof(s_password));
    s_port = port;
    s_notify = notify_cb;
    s_difficulty = difficulty_cb;\n    s_subscribe = subscribe_cb;
    if (xTaskCreate(stratum_task, "stratum", 6144, NULL, 4, &s_task) != pdPASS)
        return ESP_ERR_NO_MEM;
    return ESP_OK;
}

#include "stratum_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "stratum";
static char s_host[128], s_wallet[160], s_password[96];
static uint16_t s_port;
static stratum_notify_cb_t s_notify;
static TaskHandle_t s_task;
static uint32_t s_rpc_id;

static int send_rpc(int fd, const char *method, const char *params_json)
{
    char line[512];
    int n = snprintf(line, sizeof(line),
        "{\"id\":%lu,\"method\":\"%s\",\"params\":%s}\n",
        (unsigned long)++s_rpc_id, method, params_json);
    if (n <= 0 || n >= (int)sizeof(line)) return -1;
    return send(fd, line, (size_t)n, 0) == n ? 0 : -1;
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
            if (cJSON_IsNumber(difficulty))
                ESP_LOGI(TAG, "Pool difficulty: %.8g", difficulty->valuedouble);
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
        close(fd); fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static void stratum_task(void *arg)
{
    (void)arg;
    char rx[2048];
    for (;;) {
        int fd = connect_pool();
        if (fd < 0) {
            ESP_LOGW(TAG, "Pool connection failed; retrying in 10 seconds");
            vTaskDelay(pdMS_TO_TICKS(10000));
            continue;
        }
        ESP_LOGI(TAG, "Connected to %s:%u", s_host, (unsigned)s_port);
        s_rpc_id = 0;
        if (send_rpc(fd, "mining.subscribe", "[\"NM4ESP32Wroom/0.1.0\"]") != 0) {
            close(fd); vTaskDelay(pdMS_TO_TICKS(5000)); continue;
        }

        /* Wait for subscribe response before authorize. */
        int used = 0;
        bool authorized = false;
        while (!authorized) {
            int n = recv(fd, rx + used, sizeof(rx) - used - 1, 0);
            if (n <= 0) break;
            used += n; rx[used] = 0;
            char *line;
            while ((line = strchr(rx, '\n')) != NULL) {
                *line = 0;
                cJSON *msg = cJSON_Parse(rx);
                if (msg) {
                    cJSON *id = cJSON_GetObjectItem(msg, "id");
                    if (cJSON_IsNumber(id) && id->valueint == 1) {
                        char params[320];
                        snprintf(params, sizeof(params), "[\"%s\",\"%s\"]", s_wallet, s_password);
                        cJSON_Delete(msg);
                        if (send_rpc(fd, "mining.authorize", params) != 0) break;
                        authorized = true;
                        memmove(rx, line + 1, strlen(line + 1) + 1);
                        used = (int)strlen(rx);
                        break;
                    }
                    cJSON_Delete(msg);
                }
                memmove(rx, line + 1, strlen(line + 1) + 1);
                used = (int)strlen(rx);
            }
            if (used >= (int)sizeof(rx) - 2) used = 0;
        }

        if (authorized) {
            ESP_LOGI(TAG, "Subscribe response received; authorization request sent");
            while (1) {
                int n = recv(fd, rx, sizeof(rx) - 1, 0);
                if (n <= 0) break;
                rx[n] = 0;
                char *save = NULL;
                for (char *line = strtok_r(rx, "\n", &save); line;
                     line = strtok_r(NULL, "\n", &save)) handle_line(line);
            }
        }
        shutdown(fd, SHUT_RDWR);
        close(fd);
        ESP_LOGW(TAG, "Pool disconnected; reconnecting");
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

esp_err_t stratum_client_start(const char *host, uint16_t port,
                               const char *wallet, const char *password,
                               stratum_notify_cb_t notify_cb)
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
    if (xTaskCreate(stratum_task, "stratum", 6144, NULL, 4, &s_task) != pdPASS)
        return ESP_ERR_NO_MEM;
    return ESP_OK;
}

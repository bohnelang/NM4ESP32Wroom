#include "stratum_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *TAG = "stratum";
static char s_host[128], s_wallet[160], s_password[96];
static uint16_t s_port;
static stratum_notify_cb_t s_notify;
static stratum_difficulty_cb_t s_difficulty;
static stratum_subscribe_cb_t s_subscribe;
static TaskHandle_t s_task;
static QueueHandle_t s_shares;
static uint32_t s_rpc_id;

typedef struct {
    char job_id[128], en2[17], ntime[9], version_bits[9];
    uint32_t nonce;
} share_t;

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
    size_t n = strlen(json);
    char *line = malloc(n + 2);
    if (!line) { cJSON_free(json); return -1; }
    memcpy(line, json, n); line[n] = '\n'; line[n + 1] = 0;
    int rc = send_all(fd, line, n + 1);
    free(line); cJSON_free(json);
    return rc;
}

static bool parse_response(const char *line, int wanted, cJSON **out)
{
    cJSON *root = cJSON_Parse(line);
    if (!root) return false;
    cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
    if (!cJSON_IsNumber(id) || id->valueint != wanted) {
        cJSON_Delete(root); return false;
    }
    *out = root;
    return true;
}

static void handle_line(char *line)
{
    cJSON *root = cJSON_Parse(line);
    if (!root) return;
    cJSON *method = cJSON_GetObjectItemCaseSensitive(root, "method");
    cJSON *params = cJSON_GetObjectItemCaseSensitive(root, "params");
    if (cJSON_IsString(method) && params) {
        if (!strcmp(method->valuestring, "mining.notify")) {
            if (s_notify) s_notify(params);
        } else if (!strcmp(method->valuestring, "mining.set_difficulty")) {
            cJSON *d = cJSON_GetArrayItem(params, 0);
            if (cJSON_IsNumber(d) && d->valuedouble > 0 && s_difficulty)
                s_difficulty(d->valuedouble);
        } else if (!strcmp(method->valuestring, "mining.set_extranonce")) {
            cJSON *en1 = cJSON_GetArrayItem(params, 0);
            cJSON *en2_size = cJSON_GetArrayItem(params, 1);
            if (cJSON_IsString(en1) && cJSON_IsNumber(en2_size) &&
                en2_size->valueint > 0 && en2_size->valueint <= 8 && s_subscribe) {
                s_subscribe(en1->valuestring, (size_t)en2_size->valueint);
                ESP_LOGI(TAG, "Pool updated extranonce parameters");
            }
        }
    }
    cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
    if (cJSON_IsNumber(id) && !method) {
        cJSON *result = cJSON_GetObjectItemCaseSensitive(root, "result");
        cJSON *error = cJSON_GetObjectItemCaseSensitive(root, "error");
        if (cJSON_IsTrue(result)) ESP_LOGI(TAG, "Pool accepted share (rpc id=%d)", id->valueint);
        else if (result || error) {
            char *detail = error ? cJSON_PrintUnformatted(error) : NULL;
            ESP_LOGW(TAG, "Pool rejected share (rpc id=%d): %s", id->valueint, detail ? detail : "no error detail");
            if (detail) cJSON_free(detail);
        }
    }
    cJSON_Delete(root);
}

static int connect_pool(void)
{
    char port[8]; snprintf(port, sizeof(port), "%u", (unsigned)s_port);
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(s_host, port, &hints, &res) != 0 || !res) return -1;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0 && connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        close(fd); fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static bool receive_line(int fd, char *buf, size_t cap, size_t *used,
                         char *line, size_t linecap)
{
    for (;;) {
        char *nl = memchr(buf, '\n', *used);
        if (nl) {
            size_t n = (size_t)(nl - buf);
            if (n >= linecap) return false;
            memcpy(line, buf, n); line[n] = 0;
            size_t remain = *used - n - 1;
            memmove(buf, nl + 1, remain); *used = remain;
            return true;
        }
        if (*used >= cap - 1) return false;
        int n = recv(fd, buf + *used, cap - *used - 1, 0);
        if (n <= 0) return false;
        *used += (size_t)n; buf[*used] = 0;
    }
}

static int send_share(int fd, const share_t *s)
{
    char nonce[9]; snprintf(nonce, sizeof(nonce), "%08" PRIx32, s->nonce);
    cJSON *p = cJSON_CreateArray();
    if (!p) return -1;
    cJSON_AddItemToArray(p, cJSON_CreateString(s_wallet));
    cJSON_AddItemToArray(p, cJSON_CreateString(s->job_id));
    cJSON_AddItemToArray(p, cJSON_CreateString(s->en2));
    cJSON_AddItemToArray(p, cJSON_CreateString(s->ntime));
    cJSON_AddItemToArray(p, cJSON_CreateString(nonce));
    cJSON_AddItemToArray(p, cJSON_CreateString(s->version_bits));
    ESP_LOGI(TAG, "Submitting share job=%s nonce=%s", s->job_id, nonce);
    return send_rpc(fd, "mining.submit", p);
}

static void stratum_task(void *arg)
{
    (void)arg;
    char rx[2048], line[2048];
    for (;;) {
        int fd = connect_pool();
        if (fd < 0) { vTaskDelay(pdMS_TO_TICKS(10000)); continue; }
        ESP_LOGI(TAG, "Connected to %s:%u", s_host, (unsigned)s_port);
        struct timeval rcv_timeout = {.tv_sec = 15, .tv_usec = 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rcv_timeout, sizeof(rcv_timeout));
        s_rpc_id = 0; size_t used = 0;
        cJSON *p = cJSON_CreateArray();
        if (!p) { close(fd); continue; }
        cJSON_AddItemToArray(p, cJSON_CreateString("NM4ESP32Wroom/0.2.0"));
        if (send_rpc(fd, "mining.subscribe", p) != 0) { close(fd); continue; }

        bool subscribed = false, authorized = false;
        while (receive_line(fd, rx, sizeof(rx), &used, line, sizeof(line))) {
            cJSON *r = NULL;
            if (parse_response(line, 1, &r)) {
                cJSON *result = cJSON_GetObjectItem(r, "result");
                cJSON *en1 = cJSON_GetArrayItem(result, 1);
                cJSON *en2n = cJSON_GetArrayItem(result, 2);
                if (cJSON_IsString(en1) && cJSON_IsNumber(en2n) &&
                    en2n->valueint > 0 && en2n->valueint <= 8) {
                    subscribed = true;
                    if (s_subscribe) s_subscribe(en1->valuestring, (size_t)en2n->valueint);
                }
                cJSON_Delete(r); break;
            }
            handle_line(line);
        }
        if (subscribed) {
            p = cJSON_CreateArray();
            if (p) {
                cJSON_AddItemToArray(p, cJSON_CreateString(s_wallet));
                cJSON_AddItemToArray(p, cJSON_CreateString(s_password));
                if (send_rpc(fd, "mining.authorize", p) == 0) {
                    while (receive_line(fd, rx, sizeof(rx), &used, line, sizeof(line))) {
                        cJSON *r = NULL;
                        if (parse_response(line, 2, &r)) {
                            authorized = cJSON_IsTrue(cJSON_GetObjectItem(r, "result"));
                            cJSON_Delete(r); break;
                        }
                        handle_line(line);
                    }
                }
            }
        }
        if (authorized) {
            ESP_LOGI(TAG, "Pool authorization accepted");
            bool connected = true;
            while (connected) {
                share_t s;
                while (xQueueReceive(s_shares, &s, 0) == pdTRUE)
                    if (send_share(fd, &s) != 0) { connected = false; break; }
                if (!connected) break;
                fd_set set; FD_ZERO(&set); FD_SET(fd, &set);
                struct timeval tv = {.tv_sec = 0, .tv_usec = 100000};
                int ready = select(fd + 1, &set, NULL, NULL, &tv);
                if (ready < 0) { connected = false; break; }
                if (ready > 0) {
                    int n = recv(fd, rx + used, sizeof(rx) - used - 1, 0);
                    if (n <= 0) { connected = false; break; }
                    used += (size_t)n; rx[used] = 0;
                    char *nl;
                    while ((nl = memchr(rx, '\n', used)) != NULL) {
                        size_t len = (size_t)(nl - rx);
                        if (len >= sizeof(line)) { connected = false; break; }
                        memcpy(line, rx, len); line[len] = 0;
                        size_t remain = used - len - 1;
                        memmove(rx, nl + 1, remain); used = remain;
                        handle_line(line);
                    }
                }
            }
        } else {
            ESP_LOGW(TAG, "Pool subscription or authorization failed");
        }
        shutdown(fd, SHUT_RDWR); close(fd);
        xQueueReset(s_shares);
        ESP_LOGW(TAG, "Pool disconnected; reconnecting");
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

esp_err_t stratum_client_start(const char *host, uint16_t port,
                               const char *wallet, const char *password,
                               stratum_notify_cb_t notify_cb,
                               stratum_difficulty_cb_t difficulty_cb,
                               stratum_subscribe_cb_t subscribe_cb)
{
    if (!host || !*host || !wallet || !*wallet || !password || !port)
        return ESP_ERR_INVALID_ARG;
    if (strlen(host) >= sizeof(s_host) || strlen(wallet) >= sizeof(s_wallet) ||
        strlen(password) >= sizeof(s_password)) return ESP_ERR_INVALID_SIZE;
    strlcpy(s_host, host, sizeof(s_host)); strlcpy(s_wallet, wallet, sizeof(s_wallet));
    strlcpy(s_password, password, sizeof(s_password)); s_port = port;
    s_notify = notify_cb; s_difficulty = difficulty_cb; s_subscribe = subscribe_cb;
    s_shares = xQueueCreate(8, sizeof(share_t));
    if (!s_shares) return ESP_ERR_NO_MEM;
    if (xTaskCreate(stratum_task, "stratum", 6144, NULL, 4, &s_task) != pdPASS)
        return ESP_ERR_NO_MEM;
    return ESP_OK;
}

esp_err_t stratum_client_submit_share(const char *job_id, const char *en2,
                                      const char *ntime, uint32_t nonce,
                                      const char *version_bits)
{
    if (!s_shares || !job_id || !en2 || !ntime || !version_bits)
        return ESP_ERR_INVALID_STATE;
    share_t s = {0};
    if (strlen(job_id) >= sizeof(s.job_id) || strlen(en2) >= sizeof(s.en2) ||
        strlen(ntime) != 8 || strlen(version_bits) != 8) return ESP_ERR_INVALID_SIZE;
    strlcpy(s.job_id, job_id, sizeof(s.job_id));
    strlcpy(s.en2, en2, sizeof(s.en2)); strlcpy(s.ntime, ntime, sizeof(s.ntime));
    strlcpy(s.version_bits, version_bits, sizeof(s.version_bits)); s.nonce = nonce;
    return xQueueSend(s_shares, &s, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

void stratum_client_clear_pending_shares(void)
{
    if (s_shares) xQueueReset(s_shares);
}

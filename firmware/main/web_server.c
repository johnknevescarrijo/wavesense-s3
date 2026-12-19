#include "web_server.h"
#include "config.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <ctype.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "web_server";

static httpd_handle_t s_server = NULL;
static SemaphoreHandle_t s_ws_mutex = NULL;
static char s_ws_pending_json[768];
static int s_ws_pending_len = 0;
static atomic_bool s_ws_work_pending = false;

#ifdef WAVESENSE_HAS_WEB_INDEX
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");
#else
extern const uint8_t fallback_html_start[] asm("_binary_fallback_html_start");
extern const uint8_t fallback_html_end[] asm("_binary_fallback_html_end");
#endif

static void set_cors_headers(httpd_req_t *req) {
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
}

static esp_err_t root_get_handler(httpd_req_t *req) {
#ifdef WAVESENSE_HAS_WEB_INDEX
    const char *html = (const char *)index_html_start;
    size_t len = (size_t)(index_html_end - index_html_start);
#else
    const char *html = (const char *)fallback_html_start;
    size_t len = (size_t)(fallback_html_end - fallback_html_start);
#endif
    if (len > 0 && html[len - 1] == '\0') {
        len--;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    ESP_LOGI(TAG, "Serving GET / (%u bytes)", (unsigned)len);

    const size_t chunk_size = 4096;
    size_t offset = 0;
    while (offset < len) {
        size_t to_send = len - offset;
        if (to_send > chunk_size) {
            to_send = chunk_size;
        }
        esp_err_t err = httpd_resp_send_chunk(req, html + offset, (ssize_t)to_send);
        if (err != ESP_OK) {
            return err;
        }
        offset += to_send;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t favicon_get_handler(httpd_req_t *req) {
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t api_options_handler(httpd_req_t *req) {
    set_cors_headers(req);
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t api_status_get_handler(httpd_req_t *req) {
    telemetry_snapshot_t snap;
    telemetry_get_snapshot(&snap);

    char json_buf[768];
    int len = telemetry_to_json(&snap, json_buf, sizeof(json_buf));
    if (len < 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "JSON format error");
        return ESP_FAIL;
    }

    set_cors_headers(req);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json_buf, len);
}

static bool parse_threshold_json(const char *body, float *out_val) {
    const char *key = strstr(body, "\"threshold\"");
    if (key == NULL) {
        return false;
    }
    const char *p = strchr(key + 11, ':');
    if (p == NULL) {
        return false;
    }
    p++;
    while (*p != '\0' && isspace((unsigned char)*p)) {
        p++;
    }
    if (*p == '\0') {
        return false;
    }
    char *endptr = NULL;
    float val = strtof(p, &endptr);
    if (endptr == p || !isfinite(val)) {
        return false;
    }
    *out_val = val;
    return true;
}

static esp_err_t api_config_post_handler(httpd_req_t *req) {
    set_cors_headers(req);
    httpd_resp_set_type(req, "application/json");

    if (req->content_len <= 0 || req->content_len >= 256) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"Invalid body length\"}");
    }

    char body[256];
    int received = httpd_req_recv(req, body, (size_t)req->content_len);
    if (received <= 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"Failed to read body\"}");
    }
    body[received] = '\0';

    float new_threshold = 0.0f;
    if (!parse_threshold_json(body, &new_threshold)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"Missing numeric threshold\"}");
    }

    telemetry_set_threshold(new_threshold);
    float applied = telemetry_get_threshold();

    char resp[96];
    int resp_len = snprintf(resp, sizeof(resp), "{\"ok\":true,\"threshold\":%.2f}", (double)applied);
    ESP_LOGI(TAG, "Updated motion threshold via API: %.2f", (double)applied);
    return httpd_resp_send(req, resp, resp_len);
}

static esp_err_t api_recalibrate_post_handler(httpd_req_t *req) {
    set_cors_headers(req);
    httpd_resp_set_type(req, "application/json");
    telemetry_request_recalibrate();
    ESP_LOGI(TAG, "Recalibration requested via API");
    return httpd_resp_sendstr(req, "{\"ok\":true,\"state\":\"CALIBRATING\"}");
}

static esp_err_t ws_handler(httpd_req_t *req) {
    if (req->method == HTTP_GET) {
        ESP_LOGI(TAG, "WebSocket client connected (fd=%d)", httpd_req_to_sockfd(req));
        return ESP_OK;
    }

    httpd_ws_frame_t ws_pkt;
    memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
    ws_pkt.type = HTTPD_WS_TYPE_TEXT;

    esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 0);
    if (ret != ESP_OK) {
        return ret;
    }

    if (ws_pkt.len > 0 && ws_pkt.len <= 256) {
        uint8_t buf[257];
        ws_pkt.payload = buf;
        ret = httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
        if (ret != ESP_OK) {
            return ret;
        }
        buf[ws_pkt.len] = '\0';

        if (ws_pkt.type == HTTPD_WS_TYPE_PING) {
            httpd_ws_frame_t pong = {
                .final   = true,
                .type    = HTTPD_WS_TYPE_PONG,
                .payload = ws_pkt.payload,
                .len     = ws_pkt.len,
            };
            return httpd_ws_send_frame(req, &pong);
        }
    }

    return ESP_OK;
}

esp_err_t web_server_start(void) {
    if (s_server != NULL) {
        return ESP_OK;
    }

    if (s_ws_mutex == NULL) {
        s_ws_mutex = xSemaphoreCreateMutex();
        if (s_ws_mutex == NULL) {
            ESP_LOGE(TAG, "Failed to create WS broadcast mutex");
            return ESP_ERR_NO_MEM;
        }
    }
    atomic_store(&s_ws_work_pending, false);

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.max_uri_handlers = 12;
    config.lru_purge_enable = true;

    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP server: %s", esp_err_to_name(err));
        return err;
    }

    const httpd_uri_t uri_root = {
        .uri     = "/",
        .method  = HTTP_GET,
        .handler = root_get_handler,
    };
    const httpd_uri_t uri_favicon = {
        .uri     = "/favicon.ico",
        .method  = HTTP_GET,
        .handler = favicon_get_handler,
    };
    const httpd_uri_t uri_status = {
        .uri     = "/api/status",
        .method  = HTTP_GET,
        .handler = api_status_get_handler,
    };
    const httpd_uri_t uri_status_opt = {
        .uri     = "/api/status",
        .method  = HTTP_OPTIONS,
        .handler = api_options_handler,
    };
    const httpd_uri_t uri_config = {
        .uri     = "/api/config",
        .method  = HTTP_POST,
        .handler = api_config_post_handler,
    };
    const httpd_uri_t uri_config_opt = {
        .uri     = "/api/config",
        .method  = HTTP_OPTIONS,
        .handler = api_options_handler,
    };
    const httpd_uri_t uri_recalibrate = {
        .uri     = "/api/recalibrate",
        .method  = HTTP_POST,
        .handler = api_recalibrate_post_handler,
    };
    const httpd_uri_t uri_recalibrate_opt = {
        .uri     = "/api/recalibrate",
        .method  = HTTP_OPTIONS,
        .handler = api_options_handler,
    };
    const httpd_uri_t uri_ws = {
        .uri          = "/ws",
        .method       = HTTP_GET,
        .handler      = ws_handler,
        .is_websocket = true,
    };

    httpd_register_uri_handler(s_server, &uri_root);
    httpd_register_uri_handler(s_server, &uri_favicon);
    httpd_register_uri_handler(s_server, &uri_status);
    httpd_register_uri_handler(s_server, &uri_status_opt);
    httpd_register_uri_handler(s_server, &uri_config);
    httpd_register_uri_handler(s_server, &uri_config_opt);
    httpd_register_uri_handler(s_server, &uri_recalibrate);
    httpd_register_uri_handler(s_server, &uri_recalibrate_opt);
    httpd_register_uri_handler(s_server, &uri_ws);

    ESP_LOGI(TAG, "HTTP & WebSocket server started on port %d", config.server_port);
    return ESP_OK;
}

void web_server_stop(void) {
    if (s_server != NULL) {
        httpd_stop(s_server);
        s_server = NULL;
    }
    atomic_store(&s_ws_work_pending, false);
}

static void ws_broadcast_work(void *arg) {
    (void)arg;
    atomic_store(&s_ws_work_pending, false);

    if (s_server == NULL || s_ws_mutex == NULL) {
        return;
    }

    char json_buf[768];
    int len = 0;
    if (xSemaphoreTake(s_ws_mutex, portMAX_DELAY) == pdTRUE) {
        len = s_ws_pending_len;
        if (len > 0 && (size_t)len < sizeof(json_buf)) {
            memcpy(json_buf, s_ws_pending_json, (size_t)len);
            json_buf[len] = '\0';
        } else {
            len = 0;
        }
        xSemaphoreGive(s_ws_mutex);
    }

    if (len <= 0) {
        return;
    }

    int client_fds[16];
    size_t fds_len = sizeof(client_fds) / sizeof(client_fds[0]);
    if (httpd_get_client_list(s_server, &fds_len, client_fds) != ESP_OK) {
        return;
    }

    httpd_ws_frame_t ws_pkt = {
        .final   = true,
        .type    = HTTPD_WS_TYPE_TEXT,
        .payload = (uint8_t *)json_buf,
        .len     = (size_t)len,
    };

    for (size_t i = 0; i < fds_len; i++) {
        if (httpd_ws_get_fd_info(s_server, client_fds[i]) == HTTPD_WS_CLIENT_WEBSOCKET) {
            httpd_ws_send_frame_async(s_server, client_fds[i], &ws_pkt);
        }
    }
}

void web_server_broadcast_telemetry(const telemetry_snapshot_t *snap) {
    if (s_server == NULL || snap == NULL || s_ws_mutex == NULL) {
        return;
    }

    char json_buf[768];
    int len = telemetry_to_json(snap, json_buf, sizeof(json_buf));
    if (len <= 0 || (size_t)len >= sizeof(s_ws_pending_json)) {
        return;
    }

    if (xSemaphoreTake(s_ws_mutex, portMAX_DELAY) == pdTRUE) {
        memcpy(s_ws_pending_json, json_buf, (size_t)len);
        s_ws_pending_json[len] = '\0';
        s_ws_pending_len = len;
        xSemaphoreGive(s_ws_mutex);
    }

    if (!atomic_exchange(&s_ws_work_pending, true)) {
        if (httpd_queue_work(s_server, ws_broadcast_work, NULL) != ESP_OK) {
            atomic_store(&s_ws_work_pending, false);
        }
    }
}

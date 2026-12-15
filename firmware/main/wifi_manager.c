#include "wifi_manager.h"
#include "config.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "lwip/ip_addr.h"
#include "nvs_flash.h"
#include "ping/ping_sock.h"
#include <string.h>

static const char *TAG = "wifi_manager";

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

static EventGroupHandle_t s_wifi_event_group = NULL;
static int s_retry_count = 0;
static bool s_connected = false;
static bool s_softap_active = false;
static esp_ping_handle_t s_ping_handle = NULL;

static bool sta_credentials_configured(void) {
    if (strlen(WIFI_SSID) == 0) {
        return false;
    }
    if (strcmp(WIFI_SSID, "YOUR_WIFI_SSID") == 0) {
        return false;
    }
    return true;
}

static void stop_ping_gateway(void) {
    if (s_ping_handle != NULL) {
        esp_ping_stop(s_ping_handle);
        esp_ping_delete_session(s_ping_handle);
        s_ping_handle = NULL;
        ESP_LOGI(TAG, "Gateway ping session stopped");
    }
}

static void start_ping_gateway(const esp_ip4_addr_t *gw_ip) {
    stop_ping_gateway();

    esp_ping_config_t ping_config = ESP_PING_DEFAULT_CONFIG();
    ping_config.count       = ESP_PING_COUNT_INFINITE;
    ping_config.interval_ms = CSI_PING_INTERVAL_MS;
    ping_config.data_size   = 1;
    ping_config.timeout_ms  = 1000;

    ip_addr_set_ip4_u32_val(ping_config.target_addr, gw_ip->addr);

    esp_ping_callbacks_t cbs = {0};
    esp_err_t err = esp_ping_new_session(&ping_config, &cbs, &s_ping_handle);
    if (err == ESP_OK) {
        esp_ping_start(s_ping_handle);
        ESP_LOGI(TAG, "Continuous gateway ping started (" IPSTR ") every %d ms",
                 IP2STR(gw_ip), CSI_PING_INTERVAL_MS);
    } else {
        ESP_LOGE(TAG, "Failed to start ping session: %s", esp_err_to_name(err));
    }
}

static void configure_softap(void) {
    wifi_config_t ap_config = {
        .ap = {
            .ssid           = SOFTAP_SSID,
            .ssid_len       = (uint8_t)strlen(SOFTAP_SSID),
            .channel        = SOFTAP_CHANNEL,
            .password       = SOFTAP_PASSWORD,
            .max_connection = SOFTAP_MAX_CONN,
            .authmode       = (strlen(SOFTAP_PASSWORD) >= 8) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    s_softap_active = true;
    ESP_LOGI(TAG, "SoftAP configured: SSID=%s (192.168.4.1)", SOFTAP_SSID);
}

static void event_handler(void *arg, esp_event_base_t event_base,
                          int32_t event_id, void *event_data) {
    (void)arg;
    if (event_base == WIFI_EVENT) {
        switch (event_id) {
            case WIFI_EVENT_STA_START:
                esp_wifi_connect();
                break;
            case WIFI_EVENT_STA_DISCONNECTED:
                s_connected = false;
                stop_ping_gateway();
                if (s_retry_count < WIFI_MAX_RETRY) {
                    s_retry_count++;
                    ESP_LOGW(TAG, "STA disconnected, retrying (%d/%d)...", s_retry_count, WIFI_MAX_RETRY);
                    vTaskDelay(pdMS_TO_TICKS(WIFI_RETRY_DELAY_MS));
                    esp_wifi_connect();
                } else {
                    ESP_LOGW(TAG, "STA retries exhausted");
                    if (s_wifi_event_group != NULL) {
                        xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
                    }
                }
                break;
            case WIFI_EVENT_AP_STACONNECTED: {
                wifi_event_ap_staconnected_t *ev = (wifi_event_ap_staconnected_t *)event_data;
                ESP_LOGI(TAG, "SoftAP client connected: " MACSTR, MAC2STR(ev->mac));
                break;
            }
            case WIFI_EVENT_AP_STADISCONNECTED: {
                wifi_event_ap_stadisconnected_t *ev = (wifi_event_ap_stadisconnected_t *)event_data;
                ESP_LOGI(TAG, "SoftAP client disconnected: " MACSTR, MAC2STR(ev->mac));
                break;
            }
            default:
                break;
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "STA IP acquired: " IPSTR, IP2STR(&event->ip_info.ip));
        s_retry_count = 0;
        s_connected = true;
        start_ping_gateway(&event->ip_info.gw);
        if (s_wifi_event_group != NULL) {
            xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        }
    }
}

void wifi_manager_init(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    s_wifi_event_group = xEventGroupCreate();

    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL, NULL));

    if (sta_credentials_configured()) {
        wifi_config_t wifi_config = {
            .sta = {
                .ssid               = WIFI_SSID,
                .password           = WIFI_PASSWORD,
                .threshold.authmode = WIFI_AUTH_WPA_WPA2_PSK,
                .pmf_cfg            = {.capable = true, .required = false},
            },
        };
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    } else {
        ESP_LOGW(TAG, "Wi-Fi STA credentials not configured; starting SoftAP fallback");
        configure_softap();
    }
}

void wifi_manager_start(void) {
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    if (!sta_credentials_configured()) {
        ESP_LOGI(TAG, "Running in SoftAP mode (%s @ 192.168.4.1)", SOFTAP_SSID);
        return;
    }

    EventBits_t bits = xEventGroupWaitBits(
        s_wifi_event_group,
        WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
        pdFALSE,
        pdFALSE,
        portMAX_DELAY
    );

    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "Connected to AP: %s", WIFI_SSID);
    } else {
        ESP_LOGW(TAG, "Failed to connect to %s; switching to SoftAP fallback (%s)",
                 WIFI_SSID, SOFTAP_SSID);
        ESP_ERROR_CHECK(esp_wifi_stop());
        configure_softap();
        ESP_ERROR_CHECK(esp_wifi_start());
        ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    }
}

bool wifi_manager_is_connected(void) {
    return s_connected;
}

bool wifi_manager_is_softap_active(void) {
    return s_softap_active;
}

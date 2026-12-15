#include "csi_receiver.h"
#include "config.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include <stdatomic.h>
#include <string.h>

static const char *TAG = "csi_receiver";

static QueueHandle_t s_queue = NULL;
static atomic_uint_fast32_t s_dropped_packets = 0;

static void IRAM_ATTR csi_rx_callback(void *ctx, wifi_csi_info_t *info) {
    (void)ctx;
    if (info == NULL || info->buf == NULL || info->len <= 0 || s_queue == NULL) {
        return;
    }

    const int8_t *buf_ptr = info->buf;
    size_t valid_len = (size_t)info->len;

    if (info->first_word_invalid && valid_len > 4) {
        buf_ptr += 4;
        valid_len -= 4;
    }

    if (valid_len > CSI_SUBCARRIER_MAX) {
        valid_len = CSI_SUBCARRIER_MAX;
    }

    csi_packet_t packet;
    memcpy(packet.csi, buf_ptr, valid_len);
    packet.length       = valid_len;
    packet.rssi         = info->rx_ctrl.rssi;
    packet.channel      = info->rx_ctrl.channel;
    packet.rate         = info->rx_ctrl.rate;
    packet.timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000ULL);

    if (xPortInIsrContext()) {
        BaseType_t higher_priority_task_woken = pdFALSE;
        if (xQueueSendFromISR(s_queue, &packet, &higher_priority_task_woken) != pdTRUE) {
            atomic_fetch_add_explicit(&s_dropped_packets, 1, memory_order_relaxed);
        }
        if (higher_priority_task_woken == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    } else {
        if (xQueueSend(s_queue, &packet, 0) != pdTRUE) {
            atomic_fetch_add_explicit(&s_dropped_packets, 1, memory_order_relaxed);
        }
    }
}

void csi_receiver_init(QueueHandle_t queue) {
    s_queue = queue;
    atomic_store(&s_dropped_packets, 0);
}

void csi_receiver_start(void) {
    wifi_csi_config_t csi_config = {
        .lltf_en           = true,
        .htltf_en          = true,
        .stbc_htltf2_en    = true,
        .ltf_merge_en      = true,
        .channel_filter_en = false,
        .manu_scale        = false,
        .shift             = 0,
    };
    ESP_ERROR_CHECK(esp_wifi_set_csi_config(&csi_config));
    ESP_ERROR_CHECK(esp_wifi_set_csi_rx_cb(csi_rx_callback, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_csi(true));
    ESP_LOGI(TAG, "CSI receiver started");
}

uint32_t csi_receiver_get_dropped_count(void) {
    return (uint32_t)atomic_load(&s_dropped_packets);
}

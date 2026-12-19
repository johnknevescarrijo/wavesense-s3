#include "config.h"
#include "csi_receiver.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "motion_detector.h"
#include "telemetry.h"
#include "web_server.h"
#include "wifi_manager.h"
#include <string.h>

static const char *TAG = "wavesense_main";

static QueueHandle_t s_csi_queue = NULL;

static void csi_processing_task(void *arg) {
    (void)arg;

    motion_detector_t detector;
    motion_detector_init(&detector, MOTION_WINDOW, telemetry_get_threshold(), MOTION_MIN_EVENTS);

    csi_packet_t pkt;
    motion_state_t prev_state = detector.state;
    uint32_t pkt_count_sec = 0;
    uint32_t current_csi_rate = 0;
    uint32_t rate_window_start_ms = (uint32_t)(esp_timer_get_time() / 1000ULL);

    while (1) {
        if (xQueueReceive(s_csi_queue, &pkt, pdMS_TO_TICKS(CSI_QUEUE_TIMEOUT_MS)) == pdTRUE) {
            pkt_count_sec++;

            uint32_t now_ms = pkt.timestamp_ms;
            if (now_ms - rate_window_start_ms >= 1000U) {
                current_csi_rate = pkt_count_sec;
                pkt_count_sec = 0;
                rate_window_start_ms = now_ms;
            }

            if (telemetry_consume_recalibrate()) {
                ESP_LOGI(TAG, "Starting CSI recalibration");
                motion_detector_recalibrate(&detector);
            }

            motion_detector_set_threshold(&detector, telemetry_get_threshold());
            motion_detector_set_csi(&detector, pkt.csi, pkt.length, pkt.rssi);
            motion_detector_update(&detector);

            telemetry_snapshot_t snap = {0};
            snap.ts         = now_ms;
            snap.motion     = detector.motion;
            snap.state      = detector.state;
            snap.energy     = detector.energy_mean;
            snap.baseline   = detector.baseline;
            snap.threshold  = detector.threshold;
            snap.rssi       = pkt.rssi;
            snap.csi_rate   = current_csi_rate;
            snap.confidence = detector.confidence;
            memcpy(snap.subcarriers, detector.subcarriers, sizeof(snap.subcarriers));

            telemetry_update(&snap);

            if (detector.state != prev_state) {
                prev_state = detector.state;
                web_server_broadcast_telemetry(&snap);
            }
        } else {
            uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000ULL);
            bool recalib = false;
            if (telemetry_consume_recalibrate()) {
                ESP_LOGI(TAG, "Starting CSI recalibration");
                motion_detector_recalibrate(&detector);
                prev_state = detector.state;
                recalib = true;
            }
            if (recalib || (now_ms - rate_window_start_ms >= 1000U)) {
                if (now_ms - rate_window_start_ms >= 1000U) {
                    current_csi_rate = pkt_count_sec;
                    pkt_count_sec = 0;
                    rate_window_start_ms = now_ms;
                }

                telemetry_snapshot_t snap;
                telemetry_get_snapshot(&snap);
                snap.ts       = now_ms;
                snap.csi_rate = current_csi_rate;
                if (recalib) {
                    snap.motion     = false;
                    snap.state      = detector.state;
                    snap.energy     = 0.0f;
                    snap.baseline   = 0.0f;
                    snap.confidence = 0.0f;
                }
                telemetry_update(&snap);
                if (recalib) {
                    web_server_broadcast_telemetry(&snap);
                }
            }
        }
    }
}

static void ws_broadcast_task(void *arg) {
    (void)arg;
    TickType_t last_wake = xTaskGetTickCount();
    telemetry_snapshot_t snap;

    while (1) {
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(WS_BROADCAST_INTERVAL_MS));
        telemetry_get_snapshot(&snap);
        web_server_broadcast_telemetry(&snap);
    }
}

void app_main(void) {
    ESP_LOGI(TAG, "Starting WaveSense S3 firmware");

    telemetry_init(MOTION_DEFAULT_THRESHOLD);

    s_csi_queue = xQueueCreate(CSI_QUEUE_LEN, sizeof(csi_packet_t));
    if (s_csi_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create CSI queue");
        return;
    }

    wifi_manager_init();
    wifi_manager_start();

    csi_receiver_init(s_csi_queue);
    csi_receiver_start();

    ESP_ERROR_CHECK(web_server_start());

    xTaskCreate(csi_processing_task, "csi_proc", CSI_TASK_STACK, NULL, CSI_TASK_PRIO, NULL);
    xTaskCreate(ws_broadcast_task, "ws_bcast", WS_TASK_STACK, NULL, WS_TASK_PRIO, NULL);

    ESP_LOGI(TAG, "WaveSense S3 initialization complete");
}

#include "telemetry.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static SemaphoreHandle_t s_mutex = NULL;
static telemetry_snapshot_t s_snapshot;
static atomic_bool s_recalibrate_requested = false;

static float clamp_threshold(float val) {
    if (val < MOTION_THRESHOLD_MIN) return MOTION_THRESHOLD_MIN;
    if (val > MOTION_THRESHOLD_MAX) return MOTION_THRESHOLD_MAX;
    return val;
}

void telemetry_init(float initial_threshold) {
    if (s_mutex == NULL) {
        s_mutex = xSemaphoreCreateMutex();
    }
    memset(&s_snapshot, 0, sizeof(s_snapshot));
    s_snapshot.ts        = (uint32_t)(esp_timer_get_time() / 1000ULL);
    s_snapshot.state     = MOTION_STATE_CALIBRATING;
    s_snapshot.threshold = clamp_threshold(initial_threshold);
    atomic_store(&s_recalibrate_requested, false);
}

void telemetry_update(const telemetry_snapshot_t *in) {
    if (in == NULL || s_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(s_mutex, portMAX_DELAY) == pdTRUE) {
        float current_threshold = s_snapshot.threshold;
        s_snapshot = *in;
        s_snapshot.threshold = current_threshold;
        xSemaphoreGive(s_mutex);
    }
}

void telemetry_get_snapshot(telemetry_snapshot_t *out) {
    if (out == NULL || s_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(s_mutex, portMAX_DELAY) == pdTRUE) {
        *out = s_snapshot;
        if (out->ts == 0) {
            out->ts = (uint32_t)(esp_timer_get_time() / 1000ULL);
        }
        xSemaphoreGive(s_mutex);
    }
}

void telemetry_set_threshold(float threshold) {
    if (s_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(s_mutex, portMAX_DELAY) == pdTRUE) {
        s_snapshot.threshold = clamp_threshold(threshold);
        xSemaphoreGive(s_mutex);
    }
}

float telemetry_get_threshold(void) {
    float val = MOTION_DEFAULT_THRESHOLD;
    if (s_mutex != NULL && xSemaphoreTake(s_mutex, portMAX_DELAY) == pdTRUE) {
        val = s_snapshot.threshold;
        xSemaphoreGive(s_mutex);
    }
    return val;
}

void telemetry_request_recalibrate(void) {
    atomic_store(&s_recalibrate_requested, true);
}

bool telemetry_consume_recalibrate(void) {
    return atomic_exchange(&s_recalibrate_requested, false);
}

int telemetry_to_json(const telemetry_snapshot_t *snap, char *buf, size_t buf_len) {
    if (snap == NULL || buf == NULL || buf_len == 0) {
        return -1;
    }

    int pos = snprintf(
        buf, buf_len,
        "{\"ts\":%lu,\"motion\":%s,\"state\":\"%s\",\"energy\":%.2f,"
        "\"baseline\":%.2f,\"threshold\":%.2f,\"rssi\":%d,\"csi_rate\":%lu,"
        "\"confidence\":%.2f,\"subcarriers\":[",
        (unsigned long)snap->ts,
        snap->motion ? "true" : "false",
        motion_state_to_str(snap->state),
        (double)snap->energy,
        (double)snap->baseline,
        (double)snap->threshold,
        (int)snap->rssi,
        (unsigned long)snap->csi_rate,
        (double)snap->confidence
    );

    if (pos < 0 || (size_t)pos >= buf_len) {
        return -1;
    }

    for (size_t i = 0; i < TELEMETRY_SUBCARRIERS; i++) {
        int n = snprintf(
            buf + pos, buf_len - (size_t)pos,
            "%s%.2f",
            (i == 0) ? "" : ",",
            (double)snap->subcarriers[i]
        );
        if (n < 0 || (size_t)(pos + n) >= buf_len) {
            return -1;
        }
        pos += n;
    }

    int tail = snprintf(buf + pos, buf_len - (size_t)pos, "]}");
    if (tail < 0 || (size_t)(pos + tail) >= buf_len) {
        return -1;
    }
    return pos + tail;
}

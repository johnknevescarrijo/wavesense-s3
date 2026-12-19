#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "config.h"
#include "motion_detector.h"

typedef struct {
    uint32_t       ts;
    bool           motion;
    motion_state_t state;
    float          energy;
    float          baseline;
    float          threshold;
    int8_t         rssi;
    uint32_t       csi_rate;
    float          confidence;
    float          subcarriers[TELEMETRY_SUBCARRIERS];
} telemetry_snapshot_t;

void  telemetry_init(float initial_threshold);
void  telemetry_update(const telemetry_snapshot_t *in);
void  telemetry_get_snapshot(telemetry_snapshot_t *out);
void  telemetry_set_threshold(float threshold);
float telemetry_get_threshold(void);
void  telemetry_request_recalibrate(void);
bool  telemetry_consume_recalibrate(void);
int   telemetry_to_json(const telemetry_snapshot_t *snap, char *buf, size_t buf_len);

#endif /* TELEMETRY_H */

#ifndef CSI_RECEIVER_H
#define CSI_RECEIVER_H

#include <stddef.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "config.h"

typedef struct {
    int8_t   csi[CSI_SUBCARRIER_MAX];
    size_t   length;
    int8_t   rssi;
    uint8_t  channel;
    uint8_t  rate;
    uint32_t timestamp_ms;
} csi_packet_t;

void     csi_receiver_init(QueueHandle_t queue);
void     csi_receiver_start(void);
uint32_t csi_receiver_get_dropped_count(void);

#endif /* CSI_RECEIVER_H */

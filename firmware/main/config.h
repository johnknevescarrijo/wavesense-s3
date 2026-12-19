#ifndef CONFIG_H
#define CONFIG_H

#include "sdkconfig.h"

#ifdef CONFIG_WAVESENSE_WIFI_SSID
#define WIFI_SSID               CONFIG_WAVESENSE_WIFI_SSID
#else
#define WIFI_SSID               "YOUR_WIFI_SSID"
#endif

#ifdef CONFIG_WAVESENSE_WIFI_PASSWORD
#define WIFI_PASSWORD           CONFIG_WAVESENSE_WIFI_PASSWORD
#else
#define WIFI_PASSWORD           "YOUR_WIFI_PASSWORD"
#endif

#ifdef CONFIG_WAVESENSE_SOFTAP_SSID
#define SOFTAP_SSID             CONFIG_WAVESENSE_SOFTAP_SSID
#else
#define SOFTAP_SSID             "WaveSense-S3"
#endif

#ifdef CONFIG_WAVESENSE_SOFTAP_PASSWORD
#define SOFTAP_PASSWORD         CONFIG_WAVESENSE_SOFTAP_PASSWORD
#else
#define SOFTAP_PASSWORD         ""
#endif

#define SOFTAP_CHANNEL          1
#define SOFTAP_MAX_CONN         4

#define WIFI_MAX_RETRY          5
#define WIFI_RETRY_DELAY_MS     1000

#ifdef CONFIG_WAVESENSE_CSI_PING_INTERVAL_MS
#define CSI_PING_INTERVAL_MS    CONFIG_WAVESENSE_CSI_PING_INTERVAL_MS
#else
#define CSI_PING_INTERVAL_MS    25
#endif

#define CSI_QUEUE_LEN           64
#define CSI_QUEUE_TIMEOUT_MS    50
#define CSI_BUFFER_SIZE         256
#define CSI_SUBCARRIER_MAX      CSI_BUFFER_SIZE
#define TELEMETRY_SUBCARRIERS   32

#define MOTION_WINDOW           12
#define MOTION_DEFAULT_THRESHOLD 0.80f
#define MOTION_THRESHOLD_MIN    0.15f
#define MOTION_THRESHOLD_MAX    4.00f
#define MOTION_MIN_EVENTS       4
#define MOTION_CALIB_PACKETS    120

#define WS_BROADCAST_INTERVAL_MS 100

#define CSI_TASK_STACK          8192
#define WS_TASK_STACK           6144
#define CSI_TASK_PRIO           5
#define WS_TASK_PRIO            4

#endif /* CONFIG_H */

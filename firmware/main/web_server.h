#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include "esp_err.h"
#include "telemetry.h"

esp_err_t web_server_start(void);
void      web_server_stop(void);
void      web_server_broadcast_telemetry(const telemetry_snapshot_t *snap);

#endif /* WEB_SERVER_H */

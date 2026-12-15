#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include <stdbool.h>

void wifi_manager_init(void);
void wifi_manager_start(void);
bool wifi_manager_is_connected(void);
bool wifi_manager_is_softap_active(void);

#endif /* WIFI_MANAGER_H */

#ifndef SYNC_WIFI_H
#define SYNC_WIFI_H

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t sync_wifi_init(void);

void sync_wifi_poll(void);

bool sync_wifi_is_connected(void);

#ifdef __cplusplus
}
#endif

#endif
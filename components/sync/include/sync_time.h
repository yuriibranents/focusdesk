#ifndef SYNC_TIME_H
#define SYNC_TIME_H

#include <stdbool.h>
#include "esp_err.h"
#include "focusdesk_common.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t sync_time_init(void);

void sync_time_poll(void);

bool sync_time_is_valid(void);

fd_unix_t sync_time_now(void);

#ifdef __cplusplus
}
#endif

#endif
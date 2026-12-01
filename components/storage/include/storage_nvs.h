/*
 * storage_nvs — реалізація fd_kv_t поверх ESP-IDF NVS (B8).
 */
#ifndef STORAGE_NVS_H
#define STORAGE_NVS_H

#include "fd_kv.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Ініціалізує NVS (стирає й ініціалізує знову, якщо розділ пошкоджений або
 * іншої версії) і заповнює kv. FD_ERR_STORAGE при невдачі. */
fd_err_t storage_nvs_open(fd_kv_t *kv);

#ifdef __cplusplus
}
#endif
#endif /* STORAGE_NVS_H */

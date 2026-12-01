/*
 * fd_kv — мінімальний інтерфейс сховища «ключ -> блоб» (B8).
 * Реалізації: storage_nvs (ESP-IDF NVS) і тестова в пам'яті (host-тести).
 */
#ifndef FD_KV_H
#define FD_KV_H

#include <stddef.h>
#include <stdint.h>
#include "focusdesk_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void *ctx;
    /* Записати блоб (атомарно: після збою лишається або старий, або новий). */
    fd_err_t (*write)(void *ctx, const char *key, const void *data, size_t len);
    /* Прочитати блоб у buf (cap байт). *out_len = фактична довжина.
     * FD_ERR_NOT_FOUND, якщо ключа нема; FD_ERR_STORAGE при збої. */
    fd_err_t (*read)(void *ctx, const char *key, void *buf, size_t cap,
                     size_t *out_len);
} fd_kv_t;

#define FD_KEY_RUNTIME   "rt"
#define FD_KEY_SCHEDULE  "sched"

#ifdef __cplusplus
}
#endif
#endif /* FD_KV_H */

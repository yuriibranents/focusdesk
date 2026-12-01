/*
 * state_codec — серіалізація стану для збереження (B8).
 * ЧИСТИЙ C: без ESP-IDF, тестується на ПК.
 *
 * Формат (little-endian, поля записуються по одному, без залежності від
 * вирівнювання структур): магічне слово, версія формату, довжина корисного
 * вмісту, вміст, CRC32 усього, що перед ним. Будь-яка невідповідність
 * (магія, версія, довжина, CRC, межі, незавершений рядок) = FD_ERR_STORAGE:
 * пошкоджений блок вважається відсутнім, пристрій стартує з чистого стану.
 *
 *   «runtime» (RT, ~70 байт): лічильник сидіння, сесія фокусу.
 *   «розклад» (SC, до ~1 КБ): цілі й задачі зі статусами та schedule_version.
 */
#ifndef STATE_CODEC_H
#define STATE_CODEC_H

#include "focusdesk_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FD_RT_MAX_BYTES  96
#define FD_SC_MAX_BYTES  1100

/* Знімок стану сидіння й сесії (незалежний від структур автоматів). */
typedef struct {
    uint8_t  sm_state;           /* sm_state_t */
    bool     break_was_due;
    bool     tracking_absence;
    bool     alert_sent;
    uint32_t sit_s;
    uint32_t away_s;
    uint8_t  fs_state;           /* fs_state_t */
    goal_t   goal;
    uint32_t total_s;
    uint32_t remaining_s;
    uint32_t paused_s;
} fd_rt_t;

uint32_t fd_crc32(const void *data, size_t len);

/* Повертає кількість байт або 0, якщо не вмістилось у cap. */
size_t   fd_rt_encode(const fd_rt_t *rt, uint8_t *buf, size_t cap);
fd_err_t fd_rt_decode(const uint8_t *buf, size_t len, fd_rt_t *out);

size_t   fd_sched_encode(const schedule_t *s, uint8_t *buf, size_t cap);
fd_err_t fd_sched_decode(const uint8_t *buf, size_t len, schedule_t *out);

#ifdef __cplusplus
}
#endif
#endif /* STATE_CODEC_H */

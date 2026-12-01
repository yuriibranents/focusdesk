/*
 * state_saver — коли й що зберігати, і відновлення після перезапуску (B8).
 * ЧИСТИЙ C: без ESP-IDF, тестується на ПК (сховище через fd_kv_t).
 *
 * Політика запису (захист NVS від зношення):
 *   - РОЗКЛАД (цілі, задачі, статуси): лише при зміні (порівнюється закодований
 *     вигляд), тобто новий розклад, DUE, «бачу», «виконано». На практиці рідко.
 *   - RUNTIME (сидіння, сесія): негайно при зміні стану автомата (але не частіше
 *     ніж раз на min_gap_s), інакше раз на nvs_save_period_s (30 с) і лише
 *     якщо вміст змінився. У спокої (ABSENT + IDLE) записів нема.
 *   - Збій запису: повтор не раніше ніж через retry_s (без «довбання» flash).
 *   - Після відновлення збережені блоки запам'ятовуються, тож перезапуск сам
 *     по собі не викликає записів.
 *
 * Відновлення (після перезапуску невідомо, скільки пристрій був вимкнений
 * і де людина, тому беремо найбезпечніше):
 *   - сидіння: SITTING / BREAK_DUE / AWAY -> AWAY зі збереженим лічильником.
 *     Повернення людини продовжує лічильник (BREAK_DUE повторно не видається);
 *     відсутність >= break_reset_min (10 хв) зараховує перерву. ABSENT лишається ABSENT.
 *   - сесія: RUNNING / PAUSED -> PAUSED (повернення людини продовжить відлік),
 *     SUSPENDED лишається SUSPENDED, READY лишається READY, DONE / IDLE -> IDLE.
 *   - задачі: статуси з розкладу (DUE нагадає на першому тіку, SEEN / DONE
 *     зберігаються).
 *   Збережені значення можуть відставати від реальних до nvs_save_period_s.
 */
#ifndef STATE_SAVER_H
#define STATE_SAVER_H

#include "fd_kv.h"
#include "state_codec.h"
#include "sitting_monitor.h"
#include "focus_session.h"
#include "task_scheduler.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FD_SAVE_RT     0x01u    /* записано runtime */
#define FD_SAVE_SCHED  0x02u    /* записано розклад */
#define FD_SAVE_ERR    0x04u    /* спроба запису не вдалась */

#define FD_REST_SCHED  0x01u    /* розклад відновлено */
#define FD_REST_RT     0x02u    /* runtime відновлено */
#define FD_REST_BAD    0x04u    /* блок був, але пошкоджений: проігноровано */

typedef struct {
    fd_kv_t  kv;
    uint32_t period_s;          /* зазвичай cfg.nvs_save_period_s */
    uint32_t min_gap_s;         /* мінімум між записами runtime (за замовч. 5) */
    uint32_t retry_s;           /* пауза після збою запису (за замовч. 10) */

    uint32_t since_rt_s;
    uint32_t sched_wait_s;
    uint32_t rt_wait_s;
    bool     have_rt, have_sc;
    uint8_t  last_rt[FD_RT_MAX_BYTES];
    size_t   last_rt_len;
    uint8_t  last_sc[FD_SC_MAX_BYTES];
    size_t   last_sc_len;
    uint8_t  last_sm_state, last_fs_state;
    uint16_t last_goal_id;

    uint32_t writes_rt, writes_sched, write_errors;

    /* робочі буфери (щоб не навантажувати стек Logic Task) */
    uint8_t  tmp_rt[FD_RT_MAX_BYTES];
    uint8_t  tmp_sc[FD_SC_MAX_BYTES];
} fd_saver_t;

/* cfg == NULL -> значення за замовчуванням. Структура ~2,5 КБ: тільки static. */
void fd_saver_init(fd_saver_t *ss, const fd_kv_t *kv, const config_t *cfg);

/* Прочитати збережене й застосувати до автоматів (викликати ПІСЛЯ sm_init,
 * fs_init, ts_init). Пошкоджений або відсутній блок = чистий старт цієї частини.
 * Повертає біти FD_REST_*. */
uint32_t fd_saver_restore(fd_saver_t *ss, sitting_monitor_t *sm,
                          focus_session_t *fs, task_scheduler_t *ts);

/* Раз на тік (dt_s секунд). Повертає біти FD_SAVE_* (0 = нічого не писали). */
uint32_t fd_saver_tick(fd_saver_t *ss, uint32_t dt_s,
                       const sitting_monitor_t *sm, const focus_session_t *fs,
                       const task_scheduler_t *ts);

/* Окремо для тестів: зняти знімок і застосувати знімок. */
void fd_rt_capture(fd_rt_t *rt, const sitting_monitor_t *sm,
                   const focus_session_t *fs);
void fd_rt_apply(const fd_rt_t *rt, sitting_monitor_t *sm, focus_session_t *fs);

#ifdef __cplusplus
}
#endif
#endif /* STATE_SAVER_H */

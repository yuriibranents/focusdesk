/*
 * event_generator — відтворення сценарію подій без датчика й кнопок (B9).
 * ЧИСТИЙ C: без ESP-IDF, тестується на ПК.
 *
 * Сценарій — масив кроків «у секунду t виконати дію». Генератор лише
 * віддає кроки, що настали; що з ними робити, вирішує той, хто викликає:
 *   - replay (ПК) прогоняє їх через справжні автомати;
 *   - прошивка без датчика (FD_SIM_PRESENCE) перетворює їх на події в q_events.
 *
 * Сценарій може повторюватись по колу (loop_s > 0): крок з t_s виконується
 * на t_s, t_s + loop_s, t_s + 2*loop_s ...
 */
#ifndef EVENT_GENERATOR_H
#define EVENT_GENERATOR_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "focusdesk_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    EVG_BACK = 0,     /* PRESENCE_BACK */
    EVG_LOST,         /* PRESENCE_LOST */
    EVG_SELECT,       /* вибір цілі енкодером, arg = id цілі */
    EVG_START,        /* кнопка «старт» (EVT_FOCUS_START) */
    EVG_CANCEL,       /* скасування сесії */
    EVG_SEEN,         /* «бачу», arg = id задачі або 0 */
    EVG_DONE,         /* «виконано», arg = id задачі або 0 */
    EVG_SCHEDULE,     /* прийом розкладу, arg = schedule_version */
    EVG__COUNT
} evg_action_t;

typedef struct {
    uint32_t     t_s;      /* секунда від початку сценарію */
    evg_action_t action;
    uint32_t     arg;
} evg_step_t;

typedef struct {
    const evg_step_t *steps;   /* у порядку неспадання t_s */
    size_t   count;
    size_t   next;
    uint32_t loop_s;           /* 0 = без повторів */
    uint32_t cycle;
} evg_t;

/* steps мають жити, поки існує генератор. false: порожні аргументи або
 * кроки не впорядковані за часом (або крок за межею loop_s). */
bool evg_init(evg_t *g, const evg_step_t *steps, size_t count, uint32_t loop_s);

/* Повернути наступний крок, що настав на момент now_s (секунди від старту).
 * Викликати в циклі, доки не поверне false. */
bool evg_poll(evg_t *g, uint32_t now_s, evg_step_t *out);

/* Скинути на початок. */
void evg_reset(evg_t *g);

/* Чи скінчився сценарій (завжди false для сценарію з повтором). */
bool evg_finished(const evg_t *g);

const char *evg_action_name(evg_action_t a);

/* Перетворення простих дій на подію для q_events. true, якщо дія є подією
 * (BACK, LOST, START, SEEN, DONE); SELECT, CANCEL, SCHEDULE подіями не є. */
bool evg_to_event(const evg_step_t *step, fd_time_us_t ts_us, event_t *out);

#ifdef __cplusplus
}
#endif
#endif /* EVENT_GENERATOR_H */

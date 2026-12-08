/*
 * ui_core — логіка інтерфейсу: що показати і що робити на кнопки (C5).
 * Без FreeRTOS і заліза: усе, що треба, дає ui_hw_t. Тому перевіряється на хості
 * (test_ui_core, ui_demo), а UI Task лише гоняє чергу q_ui і кнопки через неї.
 *
 * Потік:   q_ui --ui_ctrl_command--> кільце + звук (один раз) + екран
 *          кнопки --ui_ctrl_input--> подія для Logic Task (event_bus_post)
 *          щосекунди --ui_ctrl_tick--> таймаут списку цілей, годинник
 *
 * Керування (на платі: енкодер + окрема кнопка, components/input):
 *   UI_IN_NEXT    обертання енкодера
 *   UI_IN_SELECT  коротке натискання енкодера
 *   UI_IN_LONG    утримання (~1.4 с) енкодера або окремої кнопки
 *   UI_IN_ACTION  коротке натискання окремої кнопки
 *
 *   екран        NEXT              SELECT                ACTION                LONG
 *   IDLE (таймер до старту; ціль і тривалість)
 *                —                 відкрити список       EVT_FOCUS_START(id)   —
 *   GOAL_LIST    наступна ціль     підтвердити ціль,     —                     —
 *                (по колу)         назад на таймер
 *                                  (без автозапуску)
 *   FOCUS,       —                 —                     EVT_FOCUS_START       —
 *   FOCUS_PAUSED                                         (id 0: пауза/далі)
 *   TASK         —                 EVT_TASK_SEEN         EVT_TASK_SEEN         EVT_TASK_DONE
 *   інші         —                 —                     —                     —
 * Список цілей — локальний вигляд над IDLE: будь-яка команда арбітра, крім IDLE,
 * закриває його; через UI_LIST_TIMEOUT_S без кнопок він закривається сам
 * (вибір при цьому не змінюється).
 */
#ifndef UI_CORE_H
#define UI_CORE_H

#include "focusdesk_common.h"
#include "ui_hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_LIST_TIMEOUT_S 15

typedef enum {
    UI_IN_NONE = 0,
    UI_IN_NEXT,
    UI_IN_SELECT,
    UI_IN_LONG,
    UI_IN_ACTION
} ui_input_t;

typedef struct {
    const ui_hw_t *hw;
    ui_cmd_t       cmd;          /* остання команда арбітра */
    bool           have_cmd;
    goal_t         goals[FD_MAX_GOALS];
    uint8_t        goal_count;
    uint8_t        selected;     /* курсор у списку цілей */
    uint8_t        chosen;       /* підтверджена ціль (екран таймера) */
    bool           list_open;
    uint32_t       list_idle_s;
    int16_t        clock_min;    /* -1 = невідомо */
    bool           dirty;
    uint32_t       renders;
} ui_ctrl_t;

void ui_ctrl_init(ui_ctrl_t *u, const ui_hw_t *hw);

/* Копія списку цілей (з розкладу). Підтверджена ціль зберігається за id, інакше перша. */
void ui_ctrl_set_goals(ui_ctrl_t *u, const goal_t *goals, uint8_t count);

/* Нова команда арбітра: кільце, звук (один раз), перемальовування. */
void ui_ctrl_command(ui_ctrl_t *u, const ui_cmd_t *cmd);

/* Кнопка. true -> *out заповнено подією для Logic Task. */
bool ui_ctrl_input(ui_ctrl_t *u, ui_input_t in, event_t *out);

/* Раз на секунду (dt_s — скільки минуло). clock_min: хвилин від півночі або -1. */
void ui_ctrl_tick(ui_ctrl_t *u, uint32_t dt_s, int16_t clock_min);

/* Намалювати, якщо щось змінилось. true -> кадр виведено. */
bool ui_ctrl_render(ui_ctrl_t *u);

/* Що показується зараз (з урахуванням списку цілей). */
ui_screen_t ui_ctrl_screen(const ui_ctrl_t *u);

#ifdef __cplusplus
}
#endif
#endif

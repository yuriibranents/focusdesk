/*
 * app_tasks — п'ять задач FreeRTOS і watchdog.
 *
 * Presence Task (ядро 1, пріоритет 5) — радар LD2410C,
 *                                      фільтрація присутності.
 * Logic Task    (ядро 1, пріоритет 4) — локальні автомати,
 *                                      розклад та збереження NVS.
 * UI Task       (ядро 1, пріоритет 3) — екран, кільце, звук через
 *                                      ui_core (C5); поки в лозі.
 * Sync Task     (ядро 0, пріоритет 3) — Wi-Fi та SNTP (C6),
 *                                      MQTT заплановано в C7.
 * Monitor Task  (без прив'язки до ядра, пріоритет 6) —
 *                                      контроль heartbeat.
 *
 * Контракт heartbeat: кожна робоча задача повинна викликати
 * app_heartbeat(FD_HB_xxx) приблизно раз на секунду.
 *
 * Якщо задача мовчить FD_HB_TIMEOUT_MS (10 с), Monitor
 * реєструє помилку та надсилає EVT_SYSTEM_ERROR.
 * Якщо мовчання триває ще FD_WD_GRACE_MS (5 с),
 * виконується esp_restart().
 *
 * FD_SIM_PRESENCE=0 — використання фізичного радара.
 * FD_SIM_PRESENCE=1 — симуляція присутності.
 *
 * FD_SIM_DEMO=0 — використання реального часу SNTP.
 * FD_SIM_DEMO=1 — демонстраційний час, розклад і кнопки.
 *
 * За замовчуванням обидва режими симуляції вимкнено.
 */
#ifndef APP_TASKS_H
#define APP_TASKS_H

#include "focusdesk_common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Створює черги й усі задачі. Викликається один раз з app_main. */
fd_err_t app_tasks_start(void);

/* Кнопка для UI Task (C4): input = 1 NEXT, 2 SELECT, 3 LONG, 4 ACTION (ui_input_t).
 * Безпечно викликати з будь-якої задачі. */
fd_err_t app_ui_input(uint8_t input);

/* Відзвітуватися, що задача жива. */
void app_heartbeat(uint32_t bits);

#ifdef __cplusplus
}
#endif

#endif /* APP_TASKS_H */

/*
 * screens — інтерфейс екрана й рендер екранів FocusDesk (C2).
 *
 * Рендер (screens.c) не знає, яке залізо під ним: він збирає до DISP_ROWS
 * рядків тексту (UTF-8, кирилиця) і віддає їх драйверові через display_ops_t.
 * Драйвер OLED/LCD (A, C1) реалізує три функції: begin / line / end.
 * Поки драйвера немає, працює текстовий бекенд (display_text.h): екран
 * малюється рамкою в лозі або в терміналі.
 *
 * Розкладка: DISP_COLS символів (не байтів!) на DISP_ROWS рядків.
 * disp_style_t підказує драйверові: BIG — великий шрифт (час), INVERT — світле
 * на темному (увага).
 */
#ifndef SCREENS_H
#define SCREENS_H

#include "focusdesk_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DISP_COLS 20
#define DISP_ROWS 4
#define DISP_LINE_BYTES (DISP_COLS * 4 + 1)     /* UTF-8: до 4 байт на символ */

typedef enum {
    DISP_STYLE_NORMAL = 0,
    DISP_STYLE_BIG,
    DISP_STYLE_INVERT
} disp_style_t;

typedef struct {
    void *ctx;
    void (*begin)(void *ctx);                   /* почати кадр (очистити буфер) */
    void (*line)(void *ctx, uint8_t row, const char *utf8, disp_style_t style);
    void (*end)(void *ctx);                     /* показати кадр */
} display_ops_t;

/* Що рендерер знає крім команди арбітра. */
typedef struct {
    const goal_t *goals;        /* список цілей для SCREEN_GOAL_LIST */
    uint8_t       goal_count;
    uint8_t       selected;     /* вибрана ціль у списку */
    uint8_t       chosen;       /* підтверджена ціль: її показує екран таймера */
    int16_t       clock_min;    /* хвилин від півночі, -1 = час невідомий */
} screen_view_t;

/* Малює один кадр. Не блокує; NULL-перевірки всередині. */
void screen_render(const display_ops_t *d, const ui_cmd_t *cmd,
                   const screen_view_t *view);

/* Допоміжне: обрізати UTF-8 до max_cp символів (не ріже багатобайтний символ). */
size_t disp_utf8_fit(char *dst, size_t dst_size, const char *src, size_t max_cp);
size_t disp_utf8_len(const char *s);            /* кількість символів */

#ifdef __cplusplus
}
#endif
#endif /* SCREENS_H */

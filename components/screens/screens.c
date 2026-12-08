#include "screens.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---------- UTF-8 ---------- */

static size_t cp_bytes(unsigned char c)
{
    if (c < 0x80) return 1;
    if ((c >> 5) == 0x6) return 2;
    if ((c >> 4) == 0xE) return 3;
    if ((c >> 3) == 0x1E) return 4;
    return 1;                                   /* випадковий байт: рахуємо за символ */
}

size_t disp_utf8_len(const char *s)
{
    size_t n = 0;
    if (!s) return 0;
    while (*s) {
        size_t b = cp_bytes((unsigned char)*s);
        for (size_t i = 0; i < b && *s; i++) s++;
        n++;
    }
    return n;
}

size_t disp_utf8_fit(char *dst, size_t dst_size, const char *src, size_t max_cp)
{
    size_t out = 0, cp = 0;
    if (!dst || dst_size == 0) return 0;
    dst[0] = '\0';
    if (!src) return 0;
    while (*src && cp < max_cp) {
        size_t b = cp_bytes((unsigned char)*src);
        size_t have = 0;
        while (have < b && src[have]) have++;
        if (out + have + 1 > dst_size) break;   /* не вміщається: не ріжемо символ */
        memcpy(dst + out, src, have);
        out += have;
        src += have;
        cp++;
    }
    dst[out] = '\0';
    return cp;
}

/* ---------- рядки ---------- */

static void put(const display_ops_t *d, uint8_t row, disp_style_t st,
                bool center, const char *fmt, ...)
{
    char raw[96], fit[DISP_LINE_BYTES], out[DISP_LINE_BYTES + DISP_COLS];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(raw, sizeof raw, fmt, ap);
    va_end(ap);

    size_t cp = disp_utf8_fit(fit, sizeof fit, raw, DISP_COLS);
    if (center && cp < DISP_COLS) {
        size_t lead = (DISP_COLS - cp) / 2;
        memset(out, ' ', lead);
        strcpy(out + lead, fit);
    } else {
        strcpy(out, fit);
    }
    if (d->line) d->line(d->ctx, row, out, st);
}

static void put_time(const display_ops_t *d, uint8_t row, int32_t sec)
{
    if (sec < 0) sec = 0;
    put(d, row, DISP_STYLE_BIG, true, "%02d:%02d", (int)(sec / 60), (int)(sec % 60));
}

static void put_bar(const display_ops_t *d, uint8_t row, uint8_t pct)
{
    char bar[17];
    int fill = (pct > 100 ? 100 : pct) * 16 / 100;
    for (int i = 0; i < 16; i++) bar[i] = i < fill ? '#' : '.';
    bar[16] = '\0';
    put(d, row, DISP_STYLE_NORMAL, true, "[%s]", bar);
}

/* ---------- екрани ---------- */

static void r_idle(const display_ops_t *d, const screen_view_t *v)
{
    /* Екран таймера до старту: назва підтвердженої цілі й тривалість у хвилинах. */
    if (v && v->goal_count > 0) {
        const goal_t *g = &v->goals[v->chosen < v->goal_count ? v->chosen : 0];
        put(d, 0, DISP_STYLE_NORMAL, true, "%s", g->title);
        put(d, 1, DISP_STYLE_BIG, true, "%02u:00", (unsigned)g->minutes);
        put(d, 2, DISP_STYLE_NORMAL, true, "%u хв", (unsigned)g->minutes);
        put(d, 3, DISP_STYLE_NORMAL, true, "OK: цілі  КН: старт");
    } else {
        put(d, 0, DISP_STYLE_NORMAL, true, "FocusDesk");
        put(d, 1, DISP_STYLE_BIG, true, "--:--");
        put(d, 3, DISP_STYLE_NORMAL, true, "Цілей немає");
    }
}

static void r_goals(const display_ops_t *d, const screen_view_t *v)
{
    put(d, 0, DISP_STYLE_NORMAL, false, "Цілі на сьогодні");
    if (!v || v->goal_count == 0) {
        put(d, 2, DISP_STYLE_NORMAL, true, "Цілей немає");
        return;
    }
    uint8_t sel   = v->selected < v->goal_count ? v->selected : 0;
    uint8_t first = sel >= 3 ? (uint8_t)(sel - 2) : 0;     /* вікно з 3 рядків */
    for (uint8_t i = 0; i < 3 && first + i < v->goal_count; i++) {
        const goal_t *g = &v->goals[first + i];
        char title[DISP_LINE_BYTES];
        disp_utf8_fit(title, sizeof title, g->title, 13);
        put(d, (uint8_t)(1 + i), DISP_STYLE_NORMAL, false, "%c%s %uхв",
            (first + i == sel) ? '>' : ' ', title, (unsigned)g->minutes);
    }
}

static void r_focus(const display_ops_t *d, const ui_cmd_t *c)
{
    if (c->value <= 0 && c->ring_value >= 100) {            /* банер «сесію завершено» */
        put(d, 0, DISP_STYLE_NORMAL, true, "%s", c->text);
        put(d, 1, DISP_STYLE_BIG, true, "Готово!");
        put_bar(d, 2, 100);
        put(d, 3, DISP_STYLE_NORMAL, true, "Сесію завершено");
        return;
    }
    put(d, 0, DISP_STYLE_NORMAL, true, "%s", c->text);
    put_time(d, 1, c->value);
    put_bar(d, 2, c->ring_value);
    put(d, 3, DISP_STYLE_NORMAL, true, "Фокус");
}

static void r_paused(const display_ops_t *d, const ui_cmd_t *c)
{
    put(d, 0, DISP_STYLE_NORMAL, true, "%s", c->text);
    put_time(d, 1, c->value);
    put(d, 2, DISP_STYLE_INVERT, true, "Пауза");
    put(d, 3, DISP_STYLE_NORMAL, true, "КН: далі");
}

static void r_break(const display_ops_t *d, const ui_cmd_t *c)
{
    put(d, 0, DISP_STYLE_INVERT, true, "%s", c->text);
    put(d, 2, DISP_STYLE_NORMAL, true, "Встань, розімнись");
}

static void r_task(const display_ops_t *d, const ui_cmd_t *c)
{
    if (c->value > 1)
        put(d, 0, DISP_STYLE_INVERT, false, "Задача (ще %d)", (int)(c->value - 1));
    else
        put(d, 0, DISP_STYLE_INVERT, false, "Задача");
    put(d, 1, DISP_STYLE_BIG, false, "%s", c->text);
    put(d, 3, DISP_STYLE_NORMAL, false, "OK-бачу довго-готово");
}

static void r_error(const display_ops_t *d, const ui_cmd_t *c)
{
    put(d, 0, DISP_STYLE_INVERT, true, "Помилка");
    put(d, 2, DISP_STYLE_NORMAL, true, "%s", c->text);
}

static void r_absence(const display_ops_t *d, const ui_cmd_t *c)
{
    put(d, 0, DISP_STYLE_INVERT, true, "%s", c->text[0] ? c->text : "Повернись!");
    put(d, 2, DISP_STYLE_NORMAL, true, "до роботи");
}

void screen_render(const display_ops_t *d, const ui_cmd_t *cmd,
                   const screen_view_t *view)
{
    if (!d || !cmd) return;
    if (d->begin) d->begin(d->ctx);
    switch (cmd->screen) {
    case SCREEN_IDLE:          r_idle(d, view);          break;
    case SCREEN_GOAL_LIST:     r_goals(d, view);         break;
    case SCREEN_FOCUS:         r_focus(d, cmd);          break;
    case SCREEN_FOCUS_PAUSED:  r_paused(d, cmd);         break;
    case SCREEN_BREAK:         r_break(d, cmd);          break;
    case SCREEN_TASK:          r_task(d, cmd);           break;
    case SCREEN_ERROR:         r_error(d, cmd);          break;
    case SCREEN_ABSENCE_ALERT: r_absence(d, cmd);        break;
    default:                   r_idle(d, view);          break;
    }
    if (d->end) d->end(d->ctx);
}

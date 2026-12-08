#include "ui_hw_lcd.h"

#include <string.h>
#include "display.h"            /* драйвер ST7789 (A) */
#include "esp_log.h"

static const char *TAG = "ui_lcd";

#define ROW_H        60
#define SMALL_GLYPH  8           /* ширина символу шрифту 8x16 */
#define SMALL_H      16
#define BIG_H        32

/* Кеш останнього виведеного кадру: перемальовуємо лише змінені рядки. */
static struct {
    char         text[DISP_ROWS][DISP_LINE_BYTES];
    disp_style_t style[DISP_ROWS];
    bool         valid[DISP_ROWS];
} s_cache;

static bool s_written[DISP_ROWS];   /* які рядки екран виводив у поточному кадрі */

static void lcd_begin(void *ctx)
{
    (void)ctx;
    memset(s_written, 0, sizeof s_written);
}

static const char *skip_spaces(const char *s)
{
    while (*s == ' ') s++;
    return s;
}

static void lcd_line(void *ctx, uint8_t row, const char *utf8, disp_style_t style)
{
    (void)ctx;
    if (row >= DISP_ROWS || !utf8) return;
    s_written[row] = true;
    if (s_cache.valid[row] && s_cache.style[row] == style &&
        strcmp(s_cache.text[row], utf8) == 0)
        return;

    strncpy(s_cache.text[row], utf8, sizeof s_cache.text[row] - 1);
    s_cache.text[row][sizeof s_cache.text[row] - 1] = '\0';
    s_cache.style[row] = style;
    s_cache.valid[row] = true;

    const int y0 = row * ROW_H;
    const uint16_t bg = (style == DISP_STYLE_INVERT) ? COLOR_ORANGE : COLOR_BLACK;
    const uint16_t fg = (style == DISP_STYLE_INVERT) ? COLOR_BLACK  : COLOR_WHITE;

    display_fill_rect(0, y0, DISPLAY_W, ROW_H, bg);
    if (skip_spaces(utf8)[0] == '\0') return;           /* порожній рядок */

    if (style == DISP_STYLE_BIG) {
        /* великий шрифт: центруємо видиму частину тексту (до 15 символів) */
        display_draw_text_centered(y0 + (ROW_H - BIG_H) / 2, skip_spaces(utf8),
                                   DISPLAY_FONT_BIG, COLOR_YELLOW, bg);
    } else {
        /* звичайний: 20-символьне поле по центру екрана, пробіли зберігаються */
        const int x = (DISPLAY_W - DISP_COLS * SMALL_GLYPH) / 2;
        display_draw_text(x, y0 + (ROW_H - SMALL_H) / 2, utf8, DISPLAY_FONT_SMALL, fg, bg);
    }
}

static void lcd_end(void *ctx)
{
    (void)ctx;
    /* Рядки, яких екран цього разу не виводив, мають бути порожніми
     * (інакше лишається текст попереднього екрана). */
    for (uint8_t row = 0; row < DISP_ROWS; row++) {
        if (s_written[row]) continue;
        lcd_line(NULL, row, "", DISP_STYLE_NORMAL);
    }
}

bool ui_hw_lcd_init(ui_hw_t *hw)
{
    if (!hw) return false;
    esp_err_t err = display_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "display init failed (%d): staying with the log backend", (int)err);
        return false;
    }
    display_set_backlight(true);
    display_fill(COLOR_BLACK);
    memset(&s_cache, 0, sizeof s_cache);

    hw->display.ctx   = NULL;
    hw->display.begin = lcd_begin;
    hw->display.line  = lcd_line;
    hw->display.end   = lcd_end;
    ESP_LOGI(TAG, "LCD ready: %dx%d", DISPLAY_W, DISPLAY_H);
    return true;
}

// display: драйвер ST7789 (SPI, без CS) + текст українською (UTF-8). Завдання C1.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#define DISPLAY_W 240
#define DISPLAY_H 240

// Колір RGB565 з трьох байтів 0..255
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define COLOR_BLACK   0x0000
#define COLOR_WHITE   0xFFFF
#define COLOR_RED     RGB565(255, 0, 0)
#define COLOR_GREEN   RGB565(0, 255, 0)
#define COLOR_BLUE    RGB565(0, 0, 255)
#define COLOR_YELLOW  RGB565(255, 220, 0)
#define COLOR_ORANGE  RGB565(255, 128, 0)
#define COLOR_GRAY    RGB565(128, 128, 128)

typedef enum {
    DISPLAY_FONT_SMALL = 0,   // 8x16, 30 символів у рядку
    DISPLAY_FONT_BIG   = 1,   // 16x32, 15 символів у рядку
} display_font_t;

esp_err_t display_init(void);
void display_set_backlight(bool on);
void display_fill(uint16_t color);
void display_fill_rect(int x, int y, int w, int h, uint16_t color);

// Текст у UTF-8 (кирилиця, є, і, ї, ґ, °). Усе, що не поміщається по ширині, обрізається.
void display_draw_text(int x, int y, const char *utf8, display_font_t font, uint16_t fg, uint16_t bg);
void display_draw_text_centered(int y, const char *utf8, display_font_t font, uint16_t fg, uint16_t bg);
int  display_text_width(const char *utf8, display_font_t font);   // у пікселях

// Смуга прогресу з рамкою, percent 0..100
void display_draw_progress(int x, int y, int w, int h, int percent, uint16_t fg, uint16_t bg);

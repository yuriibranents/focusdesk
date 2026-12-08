#include "display.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "pinmap.h"
#include "font_data.h"

#define LCD_HOST     SPI2_HOST
#define LCD_PCLK_HZ  (20 * 1000 * 1000)
#ifndef LCD_SPI_MODE
#define LCD_SPI_MODE 3            // для 7-пінових модулів без CS; якщо спотворено, спробуйте 0
#endif
#define BUF_LINES    32           // найвищий шрифт = 32 рядки
#define BUF_BYTES    (DISPLAY_W * BUF_LINES * 2)

static const char *TAG = "display";
static esp_lcd_panel_io_handle_t s_io;
static uint16_t *s_buf;
static SemaphoreHandle_t s_mutex;
static SemaphoreHandle_t s_done;
static bool s_ready;

typedef struct { uint8_t w, h; const uint8_t *data; } font_t;
static const font_t FONTS[] = {
    { 8, 16,  font8x16_data },
    { 16, 32, font16x32_data },
};

// ---------- низький рівень ----------
static bool on_trans_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *ev, void *ctx)
{
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(s_done, &hp);
    return hp == pdTRUE;
}

static void lcd_cmd(uint8_t cmd, const uint8_t *data, size_t len)
{
    esp_lcd_panel_io_tx_param(s_io, cmd, data, len);
}

// Передати прямокутник з буфера s_buf (чекаємо завершення DMA, щоб можна було перевикористати буфер)
static void send_window(int x, int y, int w, int h)
{
    uint8_t ca[4] = { x >> 8, x & 0xFF, (x + w - 1) >> 8, (x + w - 1) & 0xFF };
    uint8_t ra[4] = { y >> 8, y & 0xFF, (y + h - 1) >> 8, (y + h - 1) & 0xFF };
    lcd_cmd(0x2A, ca, 4);
    lcd_cmd(0x2B, ra, 4);
    xSemaphoreTake(s_done, 0);   // скинути старий сигнал
    esp_lcd_panel_io_tx_color(s_io, 0x2C, s_buf, w * h * 2);
    xSemaphoreTake(s_done, pdMS_TO_TICKS(1000));
}

esp_err_t display_init(void)
{
    if (s_ready) return ESP_OK;
    s_mutex = xSemaphoreCreateMutex();
    s_done = xSemaphoreCreateBinary();
    s_buf = heap_caps_malloc(BUF_BYTES, MALLOC_CAP_DMA);
    if (!s_mutex || !s_done || !s_buf) return ESP_ERR_NO_MEM;

    gpio_config_t o = { .pin_bit_mask = (1ULL << PIN_LCD_RST) | (1ULL << PIN_LCD_BL), .mode = GPIO_MODE_OUTPUT };
    gpio_config(&o);
    gpio_set_level(PIN_LCD_BL, 1);

    spi_bus_config_t bus = {
        .sclk_io_num = PIN_LCD_SCLK, .mosi_io_num = PIN_LCD_MOSI, .miso_io_num = -1,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = BUF_BYTES,
    };
    esp_err_t err = spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) return err;

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_LCD_DC, .cs_gpio_num = -1, .pclk_hz = LCD_PCLK_HZ,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8, .spi_mode = LCD_SPI_MODE, .trans_queue_depth = 4,
        .on_color_trans_done = on_trans_done, .user_ctx = NULL,
    };
    err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &s_io);
    if (err != ESP_OK) return err;

    gpio_set_level(PIN_LCD_RST, 0); vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_LCD_RST, 1); vTaskDelay(pdMS_TO_TICKS(120));
    lcd_cmd(0x01, NULL, 0); vTaskDelay(pdMS_TO_TICKS(150));   // SWRESET
    lcd_cmd(0x11, NULL, 0); vTaskDelay(pdMS_TO_TICKS(120));   // SLPOUT
    uint8_t colmod = 0x55; lcd_cmd(0x3A, &colmod, 1);         // RGB565
    uint8_t madctl = 0x00; lcd_cmd(0x36, &madctl, 1);
    lcd_cmd(0x21, NULL, 0);                                   // INVON
    lcd_cmd(0x13, NULL, 0);                                   // NORON
    lcd_cmd(0x29, NULL, 0); vTaskDelay(pdMS_TO_TICKS(50));    // DISPON
    s_ready = true;
    display_fill(COLOR_BLACK);
    ESP_LOGI(TAG, "ST7789 готовий (SPI mode %d)", LCD_SPI_MODE);
    return ESP_OK;
}

void display_set_backlight(bool on) { gpio_set_level(PIN_LCD_BL, on ? 1 : 0); }

// ---------- заливка ----------
void display_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    if (!s_ready) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > DISPLAY_W) w = DISPLAY_W - x;
    if (y + h > DISPLAY_H) h = DISPLAY_H - y;
    if (w <= 0 || h <= 0) return;

    uint16_t c = __builtin_bswap16(color);   // ST7789 чекає big-endian
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int max_lines = BUF_BYTES / (w * 2);
    if (max_lines > BUF_LINES) max_lines = BUF_LINES;
    for (int i = 0; i < w * max_lines; i++) s_buf[i] = c;
    for (int yy = y; yy < y + h; yy += max_lines) {
        int n = (y + h - yy < max_lines) ? (y + h - yy) : max_lines;
        send_window(x, yy, w, n);
    }
    xSemaphoreGive(s_mutex);
}

void display_fill(uint16_t color) { display_fill_rect(0, 0, DISPLAY_W, DISPLAY_H, color); }

// ---------- текст ----------
static uint32_t next_cp(const char **ps)
{
    const uint8_t *s = (const uint8_t *)*ps;
    uint32_t cp;
    if (s[0] < 0x80) { cp = s[0]; *ps += 1; }
    else if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) { cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F); *ps += 2; }
    else if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        cp = ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F); *ps += 3;
    } else { cp = '?'; *ps += 1; }
    return cp;
}

static int glyph_index(uint32_t cp)
{
    if (cp >= 0x20 && cp <= 0x7E) return cp - 0x20;
    if (cp >= 0x410 && cp <= 0x44F) return 95 + (cp - 0x410);
    for (int i = 0; i < FONT_NUM_EXTRAS; i++)
        if (font_extras[i] == cp) return FONT_EXTRA_BASE + i;
    return '?' - 0x20;
}

int display_text_width(const char *utf8, display_font_t font)
{
    int n = 0;
    const char *p = utf8;
    while (p && *p) { next_cp(&p); n++; }
    return n * FONTS[font].w;
}

void display_draw_text(int x, int y, const char *utf8, display_font_t font, uint16_t fg, uint16_t bg)
{
    if (!s_ready || !utf8) return;
    const font_t *f = &FONTS[font];
    int bpr = (f->w + 7) / 8;
    int gsz = bpr * f->h;
    int maxch = (DISPLAY_W - x) / f->w;
    if (x < 0 || y < 0 || y + f->h > DISPLAY_H || maxch <= 0) return;

    int idx[DISPLAY_W / 8];
    int n = 0;
    const char *p = utf8;
    while (*p && n < maxch) idx[n++] = glyph_index(next_cp(&p));
    if (n == 0) return;
    int tw = n * f->w;

    uint16_t F = __builtin_bswap16(fg), B = __builtin_bswap16(bg);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int gy = 0; gy < f->h; gy++) {
        for (int ci = 0; ci < n; ci++) {
            const uint8_t *row = f->data + idx[ci] * gsz + gy * bpr;
            uint16_t *dst = s_buf + gy * tw + ci * f->w;
            for (int gx = 0; gx < f->w; gx++)
                dst[gx] = (row[gx >> 3] & (0x80 >> (gx & 7))) ? F : B;
        }
    }
    send_window(x, y, tw, f->h);
    xSemaphoreGive(s_mutex);
}

void display_draw_text_centered(int y, const char *utf8, display_font_t font, uint16_t fg, uint16_t bg)
{
    int w = display_text_width(utf8, font);
    int x = (DISPLAY_W - w) / 2;
    display_draw_text(x < 0 ? 0 : x, y, utf8, font, fg, bg);
}

void display_draw_progress(int x, int y, int w, int h, int percent, uint16_t fg, uint16_t bg)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    display_fill_rect(x, y, w, h, fg);
    display_fill_rect(x + 2, y + 2, w - 4, h - 4, bg);
    int fw = (w - 4) * percent / 100;
    if (fw > 0) display_fill_rect(x + 2, y + 2, fw, h - 4, fg);
}

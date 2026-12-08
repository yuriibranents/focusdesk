#include "ring.h"
#include "led_strip.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "pinmap.h"

#define TICK_MS 50

static const char *TAG = "ring";
static led_strip_handle_t s_strip;
static esp_timer_handle_t s_timer;
static SemaphoreHandle_t s_mutex;
static ring_mode_t s_mode = RING_MODE_OFF;
static ring_color_t s_color = { 0, 0, 0 };
static uint8_t s_progress;
static uint8_t s_max = RING_DEFAULT_BRIGHTNESS;
static uint32_t s_tick;

// level 0..255 (відносна яскравість) * s_max (обмеження)
static void set_px(int i, ring_color_t c, uint32_t level)
{
    uint32_t k = level * s_max / 255;
    led_strip_set_pixel(s_strip, i, c.r * k / 255, c.g * k / 255, c.b * k / 255);
}

static void render(void)
{
    const int N = RING_LEDS;
    switch (s_mode) {
    case RING_MODE_OFF:
        led_strip_clear(s_strip);
        return;
    case RING_MODE_SOLID:
        for (int i = 0; i < N; i++) set_px(i, s_color, 255);
        break;
    case RING_MODE_BLINK: {
        uint32_t lvl = ((s_tick / 5) & 1) == 0 ? 255 : 0;   // 250 мс увімк., 250 мс вимк.
        for (int i = 0; i < N; i++) set_px(i, s_color, lvl);
        break;
    }
    case RING_MODE_PULSE: {
        uint32_t ph = s_tick % 40;                           // період 2 с
        uint32_t lvl = (ph < 20 ? ph : 39 - ph) * 255 / 19;
        for (int i = 0; i < N; i++) set_px(i, s_color, 20 + lvl * 235 / 255);
        break;
    }
    case RING_MODE_SPINNER: {
        int head = (s_tick / 2) % N;
        for (int i = 0; i < N; i++) {
            int d = (head - i + N) % N;
            set_px(i, s_color, d < 5 ? 255 - d * 50 : 0);
        }
        break;
    }
    case RING_MODE_PROGRESS: {
        uint32_t total = (uint32_t)s_progress * N * 255 / 100;   // у «частках» діода
        for (int i = 0; i < N; i++) {
            uint32_t lo = i * 255;
            uint32_t lvl = total >= lo + 255 ? 255 : (total > lo ? total - lo : 0);
            set_px(i, s_color, lvl > 0 ? lvl : 6);               // слабка «доріжка» для невиконаної частини
        }
        break;
    }
    }
    led_strip_refresh(s_strip);
}

static void timer_cb(void *arg)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    render();
    s_tick++;
    xSemaphoreGive(s_mutex);
}

esp_err_t ring_init(void)
{
    if (s_strip) return ESP_OK;
    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return ESP_ERR_NO_MEM;

    led_strip_config_t sc = {
        .strip_gpio_num = PIN_RING_DATA, .max_leds = RING_LEDS,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
    };
    led_strip_rmt_config_t rc = { .clk_src = RMT_CLK_SRC_DEFAULT, .resolution_hz = 10 * 1000 * 1000 };
    esp_err_t err = led_strip_new_rmt_device(&sc, &rc, &s_strip);
    if (err != ESP_OK) { ESP_LOGE(TAG, "led_strip: %s", esp_err_to_name(err)); return err; }
    led_strip_clear(s_strip);

    const esp_timer_create_args_t ta = { .callback = timer_cb, .name = "ring" };
    err = esp_timer_create(&ta, &s_timer);
    if (err != ESP_OK) return err;
    return esp_timer_start_periodic(s_timer, TICK_MS * 1000);
}

void ring_set_mode(ring_mode_t mode, ring_color_t color)
{
    if (!s_mutex) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (mode != s_mode) s_tick = 0;
    s_mode = mode;
    s_color = color;
    xSemaphoreGive(s_mutex);
}

void ring_set_progress(uint8_t percent, ring_color_t color)
{
    if (!s_mutex) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_mode = RING_MODE_PROGRESS;
    s_progress = percent > 100 ? 100 : percent;
    s_color = color;
    xSemaphoreGive(s_mutex);
}

void ring_set_max_brightness(uint8_t brightness) { s_max = brightness; }
void ring_off(void) { ring_set_mode(RING_MODE_OFF, RING_WHITE); }

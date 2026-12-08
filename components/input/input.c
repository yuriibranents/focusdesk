#include "input.h"
#include "input_decode.h"

#include "pinmap.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "input";

static input_cb_t s_cb;
static enc_dec_t  s_enc;
static btn_dec_t  s_sw, s_aux;

/* Діагностика: пише в лог зміну рівня на пінах (перші 60 змін), щоб перевірити підключення. */
static void diag_levels(void)
{
    static int prev[4] = { -1, -1, -1, -1 };
    static int budget = 60;
    const int pins[4] = { PIN_ENC_A, PIN_ENC_B, PIN_ENC_BTN, PIN_BTN_AUX };
    const char *names[4] = { "ENC_A(CLK)", "ENC_B(DT)", "ENC_BTN(SW)", "BTN_AUX" };
    for (int i = 0; i < 4; i++) {
        int v = gpio_get_level(pins[i]);
        if (prev[i] != v) {
            if (prev[i] != -1 && budget > 0) {
                budget--;
                ESP_LOGI(TAG, "pin %s (GPIO%d): %d -> %d", names[i], pins[i], prev[i], v);
            }
            prev[i] = v;
        }
    }
}

static void poll_cb(void *arg)
{
    (void)arg;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    diag_levels();

    if (enc_dec_step(&s_enc, gpio_get_level(PIN_ENC_A), gpio_get_level(PIN_ENC_B)) != 0)
        s_cb(INPUT_CODE_NEXT);

    uint8_t c = btn_dec_step(&s_sw, gpio_get_level(PIN_ENC_BTN) == 0, now);
    if (c != INPUT_CODE_NONE) s_cb(c);
    c = btn_dec_step(&s_aux, gpio_get_level(PIN_BTN_AUX) == 0, now);
    if (c != INPUT_CODE_NONE) s_cb(c);
}

esp_err_t input_init(input_cb_t cb)
{
    if (!cb) return ESP_ERR_INVALID_ARG;
    s_cb = cb;

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << PIN_ENC_A) | (1ULL << PIN_ENC_B) |
                        (1ULL << PIN_ENC_BTN) | (1ULL << PIN_BTN_AUX),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) return err;

    enc_dec_init(&s_enc, gpio_get_level(PIN_ENC_A), gpio_get_level(PIN_ENC_B));
    btn_dec_init(&s_sw, INPUT_CODE_SELECT);
    btn_dec_init(&s_aux, INPUT_CODE_ACTION);

    const esp_timer_create_args_t args = { .callback = poll_cb, .name = "input" };
    esp_timer_handle_t t;
    err = esp_timer_create(&args, &t);
    if (err != ESP_OK) return err;
    err = esp_timer_start_periodic(t, 1000);
    if (err == ESP_OK) ESP_LOGI(TAG, "encoder + buttons ready");
    return err;
}

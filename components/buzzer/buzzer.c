#include "buzzer.h"

#include "pinmap.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "buzzer";

#define BZ_TIMER   LEDC_TIMER_0
#define BZ_CHANNEL LEDC_CHANNEL_0
#define BZ_MODE    LEDC_LOW_SPEED_MODE

static esp_timer_handle_t s_timer;
static const buzzer_step_t *s_steps;
static int s_n, s_i;
static bool s_ready;

static void tone(uint16_t hz)
{
    if (hz == 0) {
        ledc_set_duty(BZ_MODE, BZ_CHANNEL, 0);
    } else {
        ledc_set_freq(BZ_MODE, BZ_TIMER, hz);
        ledc_set_duty(BZ_MODE, BZ_CHANNEL, 512);      /* 50 % при 10 біт */
    }
    ledc_update_duty(BZ_MODE, BZ_CHANNEL);
}

static void next_step(void *arg)
{
    (void)arg;
    if (s_i >= s_n) {
        tone(0);
        return;
    }
    const buzzer_step_t st = s_steps[s_i++];
    tone(st.freq_hz);
    esp_timer_start_once(s_timer, (uint64_t)st.ms * 1000);
}

esp_err_t buzzer_init(void)
{
    const ledc_timer_config_t t = {
        .speed_mode = BZ_MODE, .timer_num = BZ_TIMER,
        .duty_resolution = LEDC_TIMER_10_BIT, .freq_hz = 2000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&t);
    if (err != ESP_OK) return err;
    const ledc_channel_config_t c = {
        .gpio_num = PIN_BUZZER, .speed_mode = BZ_MODE, .channel = BZ_CHANNEL,
        .timer_sel = BZ_TIMER, .duty = 0, .hpoint = 0,
    };
    err = ledc_channel_config(&c);
    if (err != ESP_OK) return err;
    const esp_timer_create_args_t a = { .callback = next_step, .name = "buzzer" };
    err = esp_timer_create(&a, &s_timer);
    if (err != ESP_OK) return err;
    s_ready = true;
    ESP_LOGI(TAG, "buzzer ready");
    return ESP_OK;
}

void buzzer_play(sound_t s)
{
    if (!s_ready) return;
    const buzzer_step_t *steps;
    int n = buzzer_pattern(s, &steps);
    if (n == 0) return;
    esp_timer_stop(s_timer);
    s_steps = steps;
    s_n = n;
    s_i = 0;
    next_step(NULL);
}

#include "ui_hw.h"

#include <stdio.h>
#include <string.h>

const char *ui_ring_name(ring_mode_t m)
{
    switch (m) {
    case RING_OFF:        return "OFF";
    case RING_STATIC:     return "STATIC";
    case RING_PROGRESS:   return "PROGRESS";
    case RING_BLINK:      return "BLINK";
    case RING_PULSE:      return "PULSE";
    case RING_BLINK_FAST: return "BLINK_FAST";
    case RING_BLINK_SLOW: return "BLINK_SLOW";
    default:              return "?";
    }
}

const char *ui_sound_name(sound_t s)
{
    switch (s) {
    case SOUND_NONE:       return "NONE";
    case SOUND_BEEP_SHORT: return "BEEP_SHORT";
    case SOUND_BEEP_ALERT: return "BEEP_ALERT";
    case SOUND_BEEP_DONE:  return "BEEP_DONE";
    case SOUND_BEEP_FAST:  return "BEEP_FAST";
    case SOUND_BEEP_SLOW:  return "BEEP_SLOW";
    default:               return "?";
    }
}

static void sink_out(ui_hw_log_t *st, const char *line)
{
    if (st->sink) st->sink(st->sink_ctx, line);
}

static void text_sink(void *ctx, const char *line)
{
    sink_out((ui_hw_log_t *)ctx, line);
}

static void log_ring(void *ctx, ring_mode_t mode, uint8_t r, uint8_t g, uint8_t b,
                     uint8_t value)
{
    ui_hw_log_t *st = ctx;
    char buf[96];
    if (st->ring_known && st->last_mode == mode && st->last_r == r &&
        st->last_g == g && st->last_b == b && st->last_value == value)
        return;
    /* прогрес міняється щосекунди: друкуємо лише при зміні режиму/кольору або
     * зміні прогресу на 10 пунктів і більше */
    if (st->ring_known && st->last_mode == mode && st->last_r == r &&
        st->last_g == g && st->last_b == b && mode == RING_PROGRESS &&
        (value / 10) == (st->last_value / 10) && value != 100)
        return;
    st->ring_known = true;
    st->last_mode = mode; st->last_r = r; st->last_g = g; st->last_b = b;
    st->last_value = value;
    snprintf(buf, sizeof buf, "ring: %s rgb=%u,%u,%u value=%u",
             ui_ring_name(mode), (unsigned)r, (unsigned)g, (unsigned)b, (unsigned)value);
    sink_out(st, buf);
}

static void log_sound(void *ctx, sound_t s)
{
    ui_hw_log_t *st = ctx;
    char buf[48];
    if (s == SOUND_NONE) return;
    snprintf(buf, sizeof buf, "sound: %s", ui_sound_name(s));
    sink_out(st, buf);
}

void ui_hw_log_init(ui_hw_t *hw, ui_hw_log_t *state, ui_log_sink_t sink, void *sink_ctx)
{
    memset(state, 0, sizeof *state);
    state->sink = sink;
    state->sink_ctx = sink_ctx;
    disp_text_init(&state->text, text_sink, state);
    hw->display = disp_text_ops(&state->text);
    hw->ctx     = state;
    hw->ring    = log_ring;
    hw->sound   = log_sound;
}

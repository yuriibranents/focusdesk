/*
 * ui_hw — «залізо» UI одним набором: екран + кільце + звук.
 * Кожен драйвер (A: дисплей C1, кільце C3, звук C4) реалізує свою частину;
 * поки їх нема, ui_hw_log_init() дає лог-версію, що друкує те саме текстом.
 *
 * ring/sound можуть бути NULL (немає такого пристрою).
 */
#ifndef UI_HW_H
#define UI_HW_H

#include "display.h"
#include "display_text.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    display_ops_t display;
    void *ctx;
    void (*ring)(void *ctx, ring_mode_t mode, uint8_t r, uint8_t g, uint8_t b,
                 uint8_t value);
    void (*sound)(void *ctx, sound_t s);
} ui_hw_t;

typedef void (*ui_log_sink_t)(void *ctx, const char *line);

typedef struct {
    disp_text_t   text;
    ui_log_sink_t sink;
    void         *sink_ctx;
    bool          ring_known;
    ring_mode_t   last_mode;
    uint8_t       last_r, last_g, last_b, last_value;
} ui_hw_log_t;

/* Лог-бекенд: екран рамкою, кільце й звук рядками "ring: ...", "sound: ...".
 * Кільце друкується лише коли змінилось (щоб не спамити щосекунди). */
void ui_hw_log_init(ui_hw_t *hw, ui_hw_log_t *state, ui_log_sink_t sink, void *sink_ctx);

const char *ui_ring_name(ring_mode_t m);
const char *ui_sound_name(sound_t s);

#ifdef __cplusplus
}
#endif
#endif

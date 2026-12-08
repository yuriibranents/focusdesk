#include "input_decode.h"

/* Перехід (prev<<2 | cur) -> -1/0/+1. Усі некоректні (подвійні) переходи = 0. */
static const int8_t k_tab[16] = {
    0, -1, +1, 0,
    +1, 0, 0, -1,
    -1, 0, 0, +1,
    0, +1, -1, 0,
};

void enc_dec_init(enc_dec_t *d, int a, int b)
{
    d->prev = (uint8_t)(((a ? 1 : 0) << 1) | (b ? 1 : 0));
    d->acc = 0;
}

int enc_dec_step(enc_dec_t *d, int a, int b)
{
    uint8_t cur = (uint8_t)(((a ? 1 : 0) << 1) | (b ? 1 : 0));
    if (cur == d->prev) return 0;
    d->acc = (int8_t)(d->acc + k_tab[(d->prev << 2) | cur]);
    d->prev = cur;
    /* KY-040: 4 переходи на клік; фіксуємо, коли дійшли до стану спокою (11) */
    if (cur == 3) {
        int r = 0;
        if (d->acc >= 2)  r = +1;
        if (d->acc <= -2) r = -1;
        d->acc = 0;
        return r;
    }
    return 0;
}

void btn_dec_init(btn_dec_t *b, uint8_t short_code)
{
    b->raw = false;
    b->stable = false;
    b->long_sent = false;
    b->raw_since_ms = 0;
    b->press_ms = 0;
    b->short_code = short_code;
}

uint8_t btn_dec_step(btn_dec_t *b, bool pressed, uint32_t now_ms)
{
    if (pressed != b->raw) {
        b->raw = pressed;
        b->raw_since_ms = now_ms;
    }
    if (b->raw != b->stable && (uint32_t)(now_ms - b->raw_since_ms) >= INPUT_DEBOUNCE_MS) {
        b->stable = b->raw;
        if (b->stable) {
            b->press_ms = now_ms;
            b->long_sent = false;
        } else if (!b->long_sent) {
            return b->short_code;
        }
        return INPUT_CODE_NONE;
    }
    if (b->stable && !b->long_sent && (uint32_t)(now_ms - b->press_ms) >= INPUT_LONG_MS) {
        b->long_sent = true;
        return INPUT_CODE_LONG;
    }
    return INPUT_CODE_NONE;
}

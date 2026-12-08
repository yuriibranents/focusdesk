/*
 * input_decode — чисті декодери вводу (без заліза, тестуються на ПК).
 *  - квадратурний декодер енкодера KY-040 (CLK/DT) -> один крок за клік;
 *  - кнопка: усунення брязкоту, коротке натискання / довге (утримання).
 */
#ifndef INPUT_DECODE_H
#define INPUT_DECODE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define INPUT_DEBOUNCE_MS   30u
#define INPUT_LONG_MS       1400u    /* утримання «Виконано»: ~1.3–1.5 с */

/* Коди для ui (збігаються з ui_input_t: NEXT=1, SELECT=2, LONG=3, ACTION=4). */
#define INPUT_CODE_NONE     0u
#define INPUT_CODE_NEXT     1u
#define INPUT_CODE_SELECT   2u
#define INPUT_CODE_LONG     3u
#define INPUT_CODE_ACTION   4u

typedef struct {
    uint8_t prev;     /* попередній стан (A<<1)|B */
    int8_t  acc;      /* накопичені чверть-кроки */
} enc_dec_t;

void   enc_dec_init(enc_dec_t *d, int a, int b);
/* Повертає +1 / -1 раз на повний клік, інакше 0. */
int    enc_dec_step(enc_dec_t *d, int a, int b);

typedef struct {
    bool     raw;          /* останнє сире значення */
    bool     stable;       /* усталений стан: true = натиснуто */
    bool     long_sent;
    uint32_t raw_since_ms; /* коли сире значення змінилось */
    uint32_t press_ms;     /* коли усталилось натискання */
    uint8_t  short_code;   /* що повертати за коротке натискання */
} btn_dec_t;

void    btn_dec_init(btn_dec_t *b, uint8_t short_code);
/* pressed: поточний рівень (true = натиснуто). Повертає код або INPUT_CODE_NONE.
 * Довге: один раз у момент, коли утримання сягнуло INPUT_LONG_MS.
 * Коротке: у момент відпускання, якщо довге не було. */
uint8_t btn_dec_step(btn_dec_t *b, bool pressed, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
#endif

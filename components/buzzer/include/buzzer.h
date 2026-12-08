/*
 * buzzer — пасивний зумер на LEDC PWM (PIN_BUZZER). Мелодії для sound_t.
 */
#ifndef BUZZER_H
#define BUZZER_H

#include "esp_err.h"
#include "focusdesk_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { uint16_t freq_hz; uint16_t ms; } buzzer_step_t;   /* freq 0 = пауза */

/* Мелодія для sound_t; повертає кількість кроків (0 для SOUND_NONE). */
int buzzer_pattern(sound_t s, const buzzer_step_t **out);

esp_err_t buzzer_init(void);
void      buzzer_play(sound_t s);          /* не блокує; нова мелодія перебиває стару */

#ifdef __cplusplus
}
#endif
#endif

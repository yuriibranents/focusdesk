/*
 * input — енкодер KY-040 і окрема кнопка (піни з board/pinmap.h).
 *   обертання енкодера            -> NEXT
 *   енкодер, коротко              -> SELECT
 *   енкодер або кнопка, ~1.4 с    -> LONG
 *   окрема кнопка, коротко        -> ACTION
 * Опитування кожну 1 мс таймером; події віддаються в callback (напр. app_ui_input).
 */
#ifndef INPUT_H
#define INPUT_H

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*input_cb_t)(uint8_t code);

esp_err_t input_init(input_cb_t cb);

#ifdef __cplusplus
}
#endif
#endif

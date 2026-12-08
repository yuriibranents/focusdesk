// ring: кільце WS2812. Кольори, анімації, обмеження яскравості. Завдання C3.
#pragma once
#include <stdint.h>
#include "esp_err.h"

#ifndef RING_LEDS
#define RING_LEDS 12                 // кількість діодів у вашому кільці
#endif
#ifndef RING_DEFAULT_BRIGHTNESS
#define RING_DEFAULT_BRIGHTNESS 48   // 0..255, обмеження струму (піки живлення)
#endif

typedef struct { uint8_t r, g, b; } ring_color_t;
#define RING_RED     ((ring_color_t){255, 0, 0})
#define RING_GREEN   ((ring_color_t){0, 255, 0})
#define RING_BLUE    ((ring_color_t){0, 0, 255})
#define RING_YELLOW  ((ring_color_t){255, 180, 0})
#define RING_ORANGE  ((ring_color_t){255, 90, 0})
#define RING_WHITE   ((ring_color_t){255, 255, 255})
#define RING_NEUTRAL ((ring_color_t){40, 70, 120})   // очікування (IDLE)

typedef enum {
    RING_MODE_OFF = 0,
    RING_MODE_SOLID,      // постійний колір
    RING_MODE_BLINK,      // мигання 2 Гц (задача DUE: червоний)
    RING_MODE_PULSE,      // плавне дихання (пауза, очікування)
    RING_MODE_SPINNER,    // біжить хвіст
    RING_MODE_PROGRESS,   // заповнення за відсотками (фокус-сесія)
} ring_mode_t;

esp_err_t ring_init(void);
void ring_set_mode(ring_mode_t mode, ring_color_t color);          // кроком 50 мс оновлюється сама
void ring_set_progress(uint8_t percent, ring_color_t color);       // режим PROGRESS
void ring_set_max_brightness(uint8_t brightness);                  // 0..255
void ring_off(void);

/*
 * display_text — текстовий бекенд екрана: кадр у вигляді рамки.
 * Працює і на хості (ui_demo, тести), і на платі (sink = ESP_LOGI).
 *
 *   +--------------------+
 *   |FocusDesk           |
 *   |       09:05        |  [big]
 *   +--------------------+
 */
#ifndef DISPLAY_TEXT_H
#define DISPLAY_TEXT_H

#include "display.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*disp_text_sink_t)(void *ctx, const char *line);

typedef struct {
    char             rows[DISP_ROWS][DISP_LINE_BYTES];
    disp_style_t     style[DISP_ROWS];
    disp_text_sink_t sink;
    void            *sink_ctx;
    uint32_t         frames;
} disp_text_t;

void disp_text_init(disp_text_t *t, disp_text_sink_t sink, void *sink_ctx);
display_ops_t disp_text_ops(disp_text_t *t);

#ifdef __cplusplus
}
#endif
#endif

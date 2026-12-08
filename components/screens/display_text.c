#include "display_text.h"

#include <stdio.h>
#include <string.h>

static void t_begin(void *ctx)
{
    disp_text_t *t = ctx;
    for (int i = 0; i < DISP_ROWS; i++) { t->rows[i][0] = '\0'; t->style[i] = DISP_STYLE_NORMAL; }
}

static void t_line(void *ctx, uint8_t row, const char *utf8, disp_style_t style)
{
    disp_text_t *t = ctx;
    if (row >= DISP_ROWS || !utf8) return;
    disp_utf8_fit(t->rows[row], sizeof t->rows[row], utf8, DISP_COLS);
    t->style[row] = style;
}

static void emit(disp_text_t *t, const char *s)
{
    if (t->sink) t->sink(t->sink_ctx, s);
}

static void t_end(void *ctx)
{
    disp_text_t *t = ctx;
    char buf[DISP_LINE_BYTES + 32];
    char border[DISP_COLS + 3];

    border[0] = '+';
    memset(border + 1, '-', DISP_COLS);
    border[DISP_COLS + 1] = '+';
    border[DISP_COLS + 2] = '\0';

    emit(t, border);
    for (int i = 0; i < DISP_ROWS; i++) {
        size_t cp  = disp_utf8_len(t->rows[i]);
        size_t pad = cp < DISP_COLS ? DISP_COLS - cp : 0;
        const char *tag = t->style[i] == DISP_STYLE_BIG    ? "  [big]"
                        : t->style[i] == DISP_STYLE_INVERT ? "  [inv]" : "";
        snprintf(buf, sizeof buf, "|%s%*s|%s", t->rows[i], (int)pad, "", tag);
        emit(t, buf);
    }
    emit(t, border);
    t->frames++;
}

void disp_text_init(disp_text_t *t, disp_text_sink_t sink, void *sink_ctx)
{
    memset(t, 0, sizeof *t);
    t->sink     = sink;
    t->sink_ctx = sink_ctx;
}

display_ops_t disp_text_ops(disp_text_t *t)
{
    display_ops_t o = { .ctx = t, .begin = t_begin, .line = t_line, .end = t_end };
    return o;
}

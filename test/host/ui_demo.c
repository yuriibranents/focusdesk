/*
 * ui_demo — показує всі екрани FocusDesk текстом, без плати і без дисплея (C2, C5).
 *
 * Це не вигаданий показ: справжні focus_session, task_scheduler і arbiter
 * (ті самі, що в Logic Task) отримують «натискання кнопок» і події, а їхні команди
 * ui_ctrl малює текстовим бекендом. Сценарій детермінований, тому вихід
 * порівнюється з еталоном: ui_demo --check ui_screens.expected
 *
 *   ui_demo                      вивести на екран
 *   ui_demo --check <файл>       порівняти з еталоном (код 0 = збігається)
 *   ui_demo --write <файл>       записати еталон
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arbiter.h"
#include "focus_session.h"
#include "task_scheduler.h"
#include "ui_core.h"

#define UTC_BASE 1800000000LL        /* 09:05 за умовним «місцевим» часом демо */

static uint32_t t_s;
static char    g_out[65536];
static size_t  g_len;

static void put(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void put(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(g_out + g_len, sizeof g_out - g_len, fmt, ap);
    va_end(ap);
    if (n > 0) g_len += (size_t)n;
    if (g_len >= sizeof g_out) { g_len = sizeof g_out - 1; }
}

static void sink(void *ctx, const char *line)
{
    (void)ctx;
    if (!strncmp(line, "ring:", 5) || !strncmp(line, "sound:", 6))
        put("t=%u  %s\n", (unsigned)t_s, line);       /* кільце й звук: в момент команди */
    else
        put("    %s\n", line);
}

static config_t        cfg;
static focus_session_t fs;
static task_scheduler_t ts;
static arbiter_t       arb;
static ui_hw_t         hw;
static ui_hw_log_t     hwlog;
static ui_ctrl_t       ui;
static ui_screen_t     last_shown = (ui_screen_t)-1;
static bool            force;
static bool            last_banner;


static void to_ui(const ui_cmd_t *c) { ui_ctrl_command(&ui, c); }

static void emit(const event_t *out)
{
    ui_cmd_t cmd;
    if (arb_handle_event(&arb, out, &cmd)) to_ui(&cmd);
}

/* Синхронізація арбітра з актуальним станом focus_session. */
static void sync_focus(void)
{
    arb_focus_t state = ARB_FOCUS_NONE;
    switch (fs_state(&fs)) {
    case FS_RUNNING:   state = ARB_FOCUS_RUNNING; break;
    case FS_PAUSED:    state = ARB_FOCUS_PAUSED; break;
    case FS_SUSPENDED: state = ARB_FOCUS_SUSPENDED; break;
    default: break;
    }
    const goal_t *goal = fs_goal(&fs);
    ui_cmd_t cmd;
    if (arb_sync_focus(&arb, state, goal ? goal->id : 0,
                       goal ? goal->title : NULL, fs.total_s,
                       fs_remaining_seconds(&fs), &cmd)) {
        to_ui(&cmd);
    }
}

static bool prepare_goal_start(const event_t *in)
{
    const schedule_t *s = ts_schedule(&ts);
    const goal_t *goal = NULL;

    for (uint8_t i = 0; i < s->goal_count; i++) {
        if (s->goals[i].id == in->id) {
            goal = &s->goals[i];
            break;
        }
    }

    if (!goal || goal->minutes == 0) return false;

    fs_state_t state = fs_state(&fs);

    if (state == FS_RUNNING ||
        state == FS_PAUSED ||
        state == FS_SUSPENDED) {
        const goal_t *current = fs_goal(&fs);

        return current && current->id == goal->id;
    }

    return fs_select_goal(&fs, goal);
}

/* Те саме, що handle_input у Logic Task (app_tasks.c). */
static void logic_input(const event_t *in)
{
    event_t out;
    if (in->type == EVT_FOCUS_START && in->id != 0 &&
        !prepare_goal_start(in)) {
        sync_focus();
        ui_cmd_t cmd;
        if (arb_current(&arb, &cmd)) to_ui(&cmd);
        return;
    }
    if (fs_handle_event(&fs, in, &out)) emit(&out);
    if (ts_handle_event(&ts, in, &out)) emit(&out);
    if (in->type == EVT_PRESENCE_BACK) {
        ui_cmd_t cmd;
        if (arb_handle_event(&arb, in, &cmd)) to_ui(&cmd);
    }
    sync_focus();
}

static void post(event_type_t type, int32_t value)
{
    event_t e; memset(&e, 0, sizeof e);
    e.type = type; e.value = value;
    logic_input(&e);
}

/* Вихідні події sitting_monitor (тут їх задаємо вручну) йдуть прямо в арбітр. */
static void arb_event(event_type_t type)
{
    event_t e; memset(&e, 0, sizeof e);
    e.type = type;
    emit(&e);
    force = true;
}

static void press(ui_input_t in, const char *what)
{
    event_t ev;
    put("t=%u  кнопка %s\n", (unsigned)t_s, what);
    if (ui_ctrl_input(&ui, in, &ev)) logic_input(&ev);
    force = true;
}

static void show(const char *what)
{
    if (!ui.dirty) return;
    put("t=%u  %s\n", (unsigned)t_s, what);
    ui_ctrl_render(&ui);
    last_shown = ui_ctrl_screen(&ui);
    force = false;
}

static void second(void)
{
    event_t out;
    ui_cmd_t cmd;
    fd_time_us_t now_us = (fd_time_us_t)(t_s + 1) * 1000000;

    if (fs_tick(&fs, 1, now_us, &out)) emit(&out);
    if (ts_tick(&ts, 1, UTC_BASE + (fd_unix_t)t_s, now_us, &out)) emit(&out);
    sync_focus();
    if (arb_tick(&arb, 1, &cmd)) to_ui(&cmd);
    ui_ctrl_tick(&ui, 1, 9 * 60 + 5);
    t_s++;
}

static bool is_banner(void)
{
    return ui.have_cmd && ui.cmd.screen == SCREEN_FOCUS && ui.cmd.value <= 0 &&
           ui.cmd.ring_value >= 100;
}

static void shown_if_changed(const char *what)
{
    if (!ui.dirty) return;
    if (is_banner() != last_banner) { last_banner = is_banner(); force = true; }
    if (force || ui_ctrl_screen(&ui) != last_shown || (t_s % 20) == 0)
        show(what);
}

static bool slurp(const char *path, char **buf)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    *buf = malloc((size_t)n + 1);
    size_t got = fread(*buf, 1, (size_t)n, f);
    (*buf)[got] = '\0';
    fclose(f);
    char *w = *buf;                                 /* CRLF -> LF (Windows) */
    for (char *r = *buf; *r; r++) if (*r != '\r') *w++ = *r;
    *w = '\0';
    return true;
}

int main(int argc, char **argv)
{
    cfg = fd_config_default();
    fs_init(&fs, &cfg);
    ts_init(&ts, &cfg);
    arb_init(&arb);
    ui_hw_log_init(&hw, &hwlog, sink, NULL);
    ui_ctrl_init(&ui, &hw);

    static schedule_t sc;
    memset(&sc, 0, sizeof sc);
    sc.schedule_version = 1;
    sc.goal_count = 2;
    sc.goals[0] = (goal_t){ 1, "Курсова", 1 };
    sc.goals[1] = (goal_t){ 2, "Лабораторна", 2 };
    sc.task_count = 1;
    sc.tasks[0].id = 1;
    sc.tasks[0].time_utc = UTC_BASE + 40;
    strncpy(sc.tasks[0].text, "Здати звіт", FD_TEXT_MAX - 1);
    event_t ev0;
    (void)ts_set_schedule(&ts, &sc, 0, &ev0);
    ui_ctrl_set_goals(&ui, ts_schedule(&ts)->goals, ts_schedule(&ts)->goal_count);

    ui_ctrl_tick(&ui, 0, 9 * 60 + 5);
    put("# FocusDesk: усі екрани (ui_demo)\n");
    show("старт: екран таймера");

    for (t_s = 0; t_s < 110; ) {
        switch (t_s) {
        case 2:  press(UI_IN_SELECT, "енкодер: відкрити список"); break;
        case 3:  press(UI_IN_NEXT,   "обертання: наступна ціль"); break;
        case 4:  press(UI_IN_SELECT, "енкодер: підтвердити «Лабораторна» (без старту)"); break;
        case 6:  press(UI_IN_SELECT, "енкодер: відкрити список"); break;
        case 7:  press(UI_IN_NEXT,   "обертання: по колу, знову «Курсова»"); break;
        case 8:  press(UI_IN_SELECT, "енкодер: підтвердити «Курсова» (без старту)"); break;
        case 10: press(UI_IN_ACTION, "окрема кнопка: старт «Курсова», 1 хв"); break;
        case 15: press(UI_IN_ACTION, "окрема кнопка: пауза"); break;
        case 19: press(UI_IN_ACTION, "окрема кнопка: далі"); break;
        case 22: post(EVT_PRESENCE_LOST, 0); force = true; break;
        case 28: post(EVT_PRESENCE_BACK, 0); force = true; break;
        case 42: press(UI_IN_SELECT, "енкодер, коротко: задача «бачу»"); break;
        case 85: arb_event(EVT_BREAK_DUE);     break;
        case 92: arb_event(EVT_ABSENCE_ALERT); break;
        case 96: post(EVT_PRESENCE_BACK, 0); force = true; break;
        case 100: {
            ui_cmd_t err; memset(&err, 0, sizeof err);
            err.screen = SCREEN_ERROR; err.ring_mode = RING_STATIC; err.r = 255;
            strcpy(err.text, "Радар мовчить");
            to_ui(&err);
            force = true;
            break; }
        default: break;
        }
        shown_if_changed("кадр");
        second();
    }
    shown_if_changed("кінець");

    put("# кадрів: %u\n", (unsigned)ui.renders);

    if (argc >= 3 && strcmp(argv[1], "--write") == 0) {
        FILE *f = fopen(argv[2], "wb");
        if (!f) { perror("write"); return 2; }
        fwrite(g_out, 1, g_len, f);
        fclose(f);
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "--check") == 0) {
        char *exp = NULL;
        if (!slurp(argv[2], &exp)) { fprintf(stderr, "cannot read %s\n", argv[2]); return 2; }
        int same = strcmp(exp, g_out) == 0;
        free(exp);
        if (!same) { fprintf(stderr, "ui_demo: вихід не збігається з %s\n", argv[2]); return 1; }
        printf("ui_demo: OK (збігається з еталоном)\n");
        return 0;
    }
    fputs(g_out, stdout);
    return 0;
}

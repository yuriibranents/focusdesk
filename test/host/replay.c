/*
 * replay: прогін сценарію подій через справжні автомати на ПК (B9).
 * Без ESP-IDF і без плати. Порядок обробки такий самий, як у Logic Task.
 *
 *   replay сценарій.txt [--csv] [--ui-all] [--check очікуване.txt]
 *
 * Формат сценарію (див. docs/replay.md):
 *   # коментар
 *   config <поле> <значення>         змінює налаштування (sit_threshold_min ...)
 *   goal <id> <хвилини> <назва>      ціль для розкладу
 *   task <id> <секунда> <текст>      задача, час = початок сценарію + секунда
 *   end <секунди>                    тривалість сценарію
 *   <t> back | lost | start | cancel
 *   <t> select <id цілі>
 *   <t> seen [id] | done [id]
 *   <t> schedule <версія>            прийняти розклад із goal/task вище
 *
 * Секунда t: спершу виконуються кроки на t, потім іде тік 1 с (час стає t+1).
 */
#include "event_generator.h"
#include "sitting_monitor.h"
#include "focus_session.h"
#include "task_scheduler.h"
#include "arbiter.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BASE_UTC 1800000000LL
#define MAX_STEPS 4096

/* ---------------- вивід у буфер ---------------- */
static char  *g_out;
static size_t g_len, g_cap;
static bool   g_csv, g_ui_all;

static void put(const char *fmt, ...)
{
    char tmp[512];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof tmp) n = (int)sizeof tmp - 1;
    if (g_len + (size_t)n + 1 > g_cap) {
        g_cap = (g_cap + (size_t)n + 1) * 2;
        g_out = realloc(g_out, g_cap);
        if (!g_out) { fprintf(stderr, "out of memory\n"); exit(2); }
    }
    memcpy(g_out + g_len, tmp, (size_t)n);
    g_len += (size_t)n;
    g_out[g_len] = '\0';
}

/* ---------------- назви ---------------- */
static const char *EVT_NAMES[EVT__COUNT] = {
    [EVT_NONE] = "NONE", [EVT_PRESENCE_LOST] = "PRESENCE_LOST",
    [EVT_PRESENCE_BACK] = "PRESENCE_BACK", [EVT_BREAK_DUE] = "BREAK_DUE",
    [EVT_BREAK_DONE] = "BREAK_DONE", [EVT_ABSENCE_ALERT] = "ABSENCE_ALERT",
    [EVT_FOCUS_START] = "FOCUS_START", [EVT_FOCUS_PAUSE] = "FOCUS_PAUSE",
    [EVT_FOCUS_RESUME] = "FOCUS_RESUME", [EVT_FOCUS_DONE] = "FOCUS_DONE",
    [EVT_FOCUS_SUSPENDED] = "FOCUS_SUSPENDED", [EVT_TASK_DUE] = "TASK_DUE",
    [EVT_TASK_SEEN] = "TASK_SEEN", [EVT_TASK_DONE] = "TASK_DONE",
    [EVT_SCHEDULE_UPDATED] = "SCHEDULE_UPDATED", [EVT_SYSTEM_ERROR] = "SYSTEM_ERROR",
    [EVT_TICK] = "TICK",
};
static const char *evt_name(event_type_t t)
{
    return (t >= 0 && t < EVT__COUNT && EVT_NAMES[t]) ? EVT_NAMES[t] : "?";
}
static const char *screen_name(ui_screen_t s)
{
    switch (s) {
    case SCREEN_IDLE: return "IDLE"; case SCREEN_GOAL_LIST: return "GOAL_LIST";
    case SCREEN_FOCUS: return "FOCUS"; case SCREEN_FOCUS_PAUSED: return "FOCUS_PAUSED";
    case SCREEN_BREAK: return "BREAK"; case SCREEN_TASK: return "TASK";
    case SCREEN_ERROR: return "ERROR"; case SCREEN_ABSENCE_ALERT: return "ABSENCE_ALERT";
    default: return "?";
    }
}
static const char *ring_name(ring_mode_t r)
{
    switch (r) {
    case RING_OFF: return "OFF"; case RING_STATIC: return "STATIC";
    case RING_PROGRESS: return "PROGRESS"; case RING_BLINK: return "BLINK";
    case RING_PULSE: return "PULSE"; case RING_BLINK_FAST: return "BLINK_FAST";
    case RING_BLINK_SLOW: return "BLINK_SLOW"; default: return "?";
    }
}
static const char *sound_name(sound_t s)
{
    switch (s) {
    case SOUND_NONE: return "NONE"; case SOUND_BEEP_SHORT: return "BEEP_SHORT";
    case SOUND_BEEP_ALERT: return "BEEP_ALERT"; case SOUND_BEEP_DONE: return "BEEP_DONE";
    case SOUND_BEEP_FAST: return "BEEP_FAST"; case SOUND_BEEP_SLOW: return "BEEP_SLOW";
    default: return "?";
    }
}

/* ---------------- стан симуляції ---------------- */
static uint32_t g_t;                         /* поточна секунда */
static config_t g_cfg;
static sitting_monitor_t g_sm;
static focus_session_t   g_fs;
static task_scheduler_t  g_ts;
static arbiter_t         g_arb;
static schedule_t        g_def;              /* goal/task зі сценарію */
static ui_cmd_t          g_last_ui;
static bool              g_have_ui;

static void print_ui(const ui_cmd_t *c)
{
    bool changed = !g_have_ui || c->screen != g_last_ui.screen ||
              c->ring_mode != g_last_ui.ring_mode || c->r != g_last_ui.r ||
              c->g != g_last_ui.g || c->b != g_last_ui.b ||
              strcmp(c->text, g_last_ui.text) != 0 || c->sound != SOUND_NONE;
    g_last_ui = *c; g_have_ui = true;
    if (!changed && !g_ui_all) return;
    if (g_csv)
        put("%u,UI,,,%d,\"%s\",%s,%s,%u,%u,%u,%s\n", (unsigned)g_t, (int)c->value, c->text,
            screen_name(c->screen), ring_name(c->ring_mode), c->r, c->g, c->b, sound_name(c->sound));
    else
        put("t=%u UI    screen=%s ring=%s rgb=%u,%u,%u rv=%u sound=%s value=%d text=\"%s\"\n",
            (unsigned)g_t, screen_name(c->screen), ring_name(c->ring_mode),
            c->r, c->g, c->b, c->ring_value, sound_name(c->sound), (int)c->value, c->text);
}

static void print_in(const char *what, int arg)
{
    if (g_csv) {
        if (arg >= 0) put("%u,IN,%s,%d,,,,,,,,\n", (unsigned)g_t, what, arg);
        else          put("%u,IN,%s,,,,,,,,,\n", (unsigned)g_t, what);
    }
    else if (arg >= 0) put("t=%u IN    %s %d\n", (unsigned)g_t, what, arg);
    else put("t=%u IN    %s\n", (unsigned)g_t, what);
}

static void ui_from_arb(bool changed, const ui_cmd_t *c)
{
    if (changed) print_ui(c);
}

static void emit(const event_t *out)
{
    if (g_csv)
        put("%u,EVENT,%s,%u,%d,\"%s\",,,,,,\n", (unsigned)g_t, evt_name(out->type),
            out->id, (int)out->value, out->text);
    else
        put("t=%u EVENT %s id=%u value=%d text=\"%s\"\n", (unsigned)g_t,
            evt_name(out->type), out->id, (int)out->value, out->text);
    ui_cmd_t cmd;
    ui_from_arb(arb_handle_event(&g_arb, out, &cmd), &cmd);
}

/* як handle_input у Logic Task */
static void handle_input(const event_t *in)
{
    event_t out;
    sm_handle_event(&g_sm, in);
    if (fs_handle_event(&g_fs, in, &out)) emit(&out);
    if (ts_handle_event(&g_ts, in, &out)) emit(&out);
    if (in->type == EVT_PRESENCE_BACK) {
        ui_cmd_t cmd;
        ui_from_arb(arb_handle_event(&g_arb, in, &cmd), &cmd);
    }
}

/* як handle_tick */
static void handle_tick(void)
{
    event_t out;
    fd_time_us_t now_us = (fd_time_us_t)g_t * 1000000;
    if (sm_tick(&g_sm, 1, now_us, &out)) emit(&out);
    if (fs_tick(&g_fs, 1, now_us, &out)) emit(&out);
    if (ts_tick(&g_ts, 1, BASE_UTC + g_t, now_us, &out)) emit(&out);
    ui_cmd_t cmd;
    ui_from_arb(arb_tick(&g_arb, 1, &cmd), &cmd);
}

static void do_step(const evg_step_t *s)
{
    event_t ev;
    fd_time_us_t now_us = (fd_time_us_t)g_t * 1000000;
    char name[32];
    switch (s->action) {
    case EVG_SELECT: {
        const goal_t *found = NULL;
        const schedule_t *sch = ts_schedule(&g_ts);
        for (unsigned i = 0; i < sch->goal_count; i++)
            if (sch->goals[i].id == s->arg) found = &sch->goals[i];
        print_in("select", (int)s->arg);
        if (!found || !fs_select_goal(&g_fs, found))
            put(g_csv ? "%u,REJECTED,select,%u,,,,,,,,\n" : "t=%u REJECTED select %u\n",
                (unsigned)g_t, (unsigned)s->arg);
        break; }
    case EVG_CANCEL:
        print_in("cancel", -1);
        if (!fs_cancel(&g_fs))
            put(g_csv ? "%u,REJECTED,cancel,,,,,,,,,\n" : "t=%u REJECTED cancel\n", (unsigned)g_t);
        break;
    case EVG_SCHEDULE: {
        schedule_t sch = g_def;
        sch.schedule_version = s->arg;
        print_in("schedule", (int)s->arg);
        fd_err_t e = ts_set_schedule(&g_ts, &sch, now_us, &ev);
        if (e == FD_OK) {
            ui_cmd_t cmd;
            const schedule_t *cur = ts_schedule(&g_ts);
            ui_from_arb(arb_sync_tasks(&g_arb, cur->tasks, cur->task_count, &cmd), &cmd);
            emit(&ev);
        } else {
            put(g_csv ? "%u,REJECTED,schedule,%u,,,,,,,,\n" : "t=%u REJECTED schedule %u (err=%d)\n",
                (unsigned)g_t, (unsigned)s->arg, (int)e);
        }
        break; }
    default:
        if (!evg_to_event(s, now_us, &ev)) return;
        snprintf(name, sizeof name, "%s", evg_action_name(s->action));
        if (s->arg) print_in(name, (int)s->arg); else print_in(name, -1);
        handle_input(&ev);
        break;
    }
}

/* ---------------- розбір сценарію ---------------- */
static evg_step_t g_steps[MAX_STEPS];
static size_t     g_nsteps;
static uint32_t   g_end;
static bool       g_end_set;

static bool set_config(const char *key, uint32_t v)
{
    struct { const char *k; uint32_t *p; } map[] = {
        {"sit_threshold_min", &g_cfg.sit_threshold_min},
        {"break_reset_min", &g_cfg.break_reset_min},
        {"absence_alert_min", &g_cfg.absence_alert_min},
        {"presence_lost_debounce_s", &g_cfg.presence_lost_debounce_s},
        {"presence_back_debounce_s", &g_cfg.presence_back_debounce_s},
        {"suspend_after_min", &g_cfg.suspend_after_min},
        {"task_repeat_s", &g_cfg.task_repeat_s},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (strcmp(map[i].k, key) == 0) { *map[i].p = v; return true; }
    return false;
}

static const char *rest(char *line, int skip_words)
{
    char *p = line;
    for (int i = 0; i < skip_words; i++) {
        while (*p == ' ' || *p == '\t') p++;
        while (*p && *p != ' ' && *p != '\t') p++;
    }
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

static bool parse_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return false; }
    char line[256];
    int ln = 0;
    g_cfg = fd_config_default();
    memset(&g_def, 0, sizeof g_def);
    while (fgets(line, sizeof line, f)) {
        ln++;
        char *c = strchr(line, '#'); if (c) *c = '\0';
        size_t L = strlen(line);
        while (L && (line[L-1] == '\n' || line[L-1] == '\r' || line[L-1] == ' ' || line[L-1] == '\t')) line[--L] = '\0';
        char *p = line; while (*p == ' ' || *p == '\t') p++;
        if (!*p) continue;
        char w1[32] = "", w2[32] = "";
        unsigned long a = 0, b = 0;
        int n1 = sscanf(p, "%31s", w1);
        if (n1 != 1) continue;

        if (strcmp(w1, "config") == 0) {
            if (sscanf(p, "%*s %31s %lu", w2, &a) != 2 || !set_config(w2, (uint32_t)a))
                { fprintf(stderr, "%s:%d: bad config\n", path, ln); return false; }
        } else if (strcmp(w1, "goal") == 0) {
            if (sscanf(p, "%*s %lu %lu", &a, &b) != 2 || g_def.goal_count >= FD_MAX_GOALS)
                { fprintf(stderr, "%s:%d: bad goal\n", path, ln); return false; }
            goal_t *g = &g_def.goals[g_def.goal_count++];
            g->id = (uint16_t)a; g->minutes = (uint16_t)b;
            snprintf(g->title, FD_TEXT_MAX, "%s", rest(p, 3));
        } else if (strcmp(w1, "task") == 0) {
            if (sscanf(p, "%*s %lu %lu", &a, &b) != 2 || g_def.task_count >= FD_MAX_TASKS)
                { fprintf(stderr, "%s:%d: bad task\n", path, ln); return false; }
            task_t *t = &g_def.tasks[g_def.task_count++];
            t->id = (uint16_t)a; t->time_utc = BASE_UTC + (fd_unix_t)b;
            snprintf(t->text, FD_TEXT_MAX, "%s", rest(p, 3));
        } else if (strcmp(w1, "end") == 0) {
            if (sscanf(p, "%*s %lu", &a) != 1) { fprintf(stderr, "%s:%d: bad end\n", path, ln); return false; }
            g_end = (uint32_t)a; g_end_set = true;
        } else {
            /* крок: <t> <дія> [арг] */
            char act[32]; unsigned long t = 0, arg = 0;
            int n = sscanf(p, "%lu %31s %lu", &t, act, &arg);
            if (n < 2 || g_nsteps >= MAX_STEPS) { fprintf(stderr, "%s:%d: bad step\n", path, ln); return false; }
            evg_action_t ac = EVG__COUNT;
            for (int k = 0; k < EVG__COUNT; k++)
                if (strcmp(act, evg_action_name((evg_action_t)k)) == 0) ac = (evg_action_t)k;
            if (ac == EVG__COUNT) { fprintf(stderr, "%s:%d: unknown action '%s'\n", path, ln, act); return false; }
            if ((ac == EVG_SELECT || ac == EVG_SCHEDULE) && n < 3)
                { fprintf(stderr, "%s:%d: '%s' needs an argument\n", path, ln, act); return false; }
            g_steps[g_nsteps].t_s = (uint32_t)t;
            g_steps[g_nsteps].action = ac;
            g_steps[g_nsteps].arg = n >= 3 ? (uint32_t)arg : 0;
            g_nsteps++;
        }
    }
    fclose(f);
    return true;
}

static int cmp_steps(const void *a, const void *b)
{
    const evg_step_t *x = a, *y = b;
    return (x->t_s > y->t_s) - (x->t_s < y->t_s);
}

static char *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 4096, n = 0; char *b = malloc(cap);
    size_t r;
    while ((r = fread(b + n, 1, cap - n - 1, f)) > 0) {
        n += r; if (n + 1 >= cap) { cap *= 2; b = realloc(b, cap); }
    }
    fclose(f); b[n] = '\0'; *len = n;
    return b;
}

int main(int argc, char **argv)
{
    const char *scen = NULL, *check = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--csv") == 0) g_csv = true;
        else if (strcmp(argv[i], "--ui-all") == 0) g_ui_all = true;
        else if (strcmp(argv[i], "--check") == 0 && i + 1 < argc) check = argv[++i];
        else if (!scen) scen = argv[i];
        else { fprintf(stderr, "unexpected argument %s\n", argv[i]); return 2; }
    }
    if (!scen) { fprintf(stderr, "usage: replay scenario.txt [--csv] [--ui-all] [--check expected.txt]\n"); return 2; }
    if (!parse_file(scen)) return 2;

    /* кроки впорядковуються за часом; для рівних t зберігається порядок файлу */
    for (size_t i = 1; i < g_nsteps; i++) {            /* стабільне сортування вставками */
        evg_step_t k = g_steps[i]; size_t j = i;
        while (j > 0 && cmp_steps(&g_steps[j - 1], &k) > 0) { g_steps[j] = g_steps[j - 1]; j--; }
        g_steps[j] = k;
    }
    if (!g_end_set) g_end = g_nsteps ? g_steps[g_nsteps - 1].t_s + 1 : 0;

    evg_t gen;
    if (!evg_init(&gen, g_steps, g_nsteps, 0)) { fprintf(stderr, "bad step order\n"); return 2; }

    sm_init(&g_sm, &g_cfg); fs_init(&g_fs, &g_cfg); ts_init(&g_ts, &g_cfg); arb_init(&g_arb);
    if (g_csv) put("t_s,kind,name,id,value,text,screen,ring,r,g,b,sound\n");

    for (g_t = 0; g_t <= g_end; g_t++) {
        evg_step_t s;
        while (evg_poll(&gen, g_t, &s)) do_step(&s);
        if (g_t < g_end) { g_t++; handle_tick(); g_t--; }
    }
    /* підсумок кінцевого стану */
    if (!g_csv)
        put("END t=%u sm=%s sit=%us fs=%s rem=%us tasks_due=%u\n", (unsigned)g_end,
            sm_state_name(sm_state(&g_sm)), (unsigned)sm_sit_seconds(&g_sm),
            fs_state_name(fs_state(&g_fs)), (unsigned)fs_remaining_seconds(&g_fs),
            (unsigned)ts_due_count(&g_ts));

    if (check) {
        size_t n = 0; char *exp = slurp(check, &n);
        if (!exp) { fprintf(stderr, "cannot open %s\n", check); return 2; }
        { size_t w = 0;                       /* CRLF із Windows не заважає порівнянню */
          for (size_t r = 0; r < n; r++) if (exp[r] != '\r') exp[w++] = exp[r];
          n = w; exp[n] = '\0'; }
        if (n == g_len && memcmp(exp, g_out, n) == 0) { free(exp); free(g_out); return 0; }
        /* перший рядок, що розходиться */
        size_t i = 0; int line = 1;
        while (i < n && i < g_len && exp[i] == g_out[i]) { if (exp[i] == '\n') line++; i++; }
        size_t es = i, as = i;
        while (es > 0 && exp[es - 1] != '\n') es--;
        while (as > 0 && g_out[as - 1] != '\n') as--;
        size_t ee = es, ae = as;
        while (ee < n && exp[ee] != '\n') ee++;
        while (ae < g_len && g_out[ae] != '\n') ae++;
        fprintf(stderr, "MISMATCH %s line %d\n  expected: %.*s\n  actual:   %.*s\n",
                scen, line, (int)(ee - es), exp + es, (int)(ae - as), g_out + as);
        free(exp); free(g_out);
        return 1;
    }
    fwrite(g_out, 1, g_len, stdout);
    free(g_out);
    return 0;
}

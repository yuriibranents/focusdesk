#include "event_generator.h"

#include <string.h>

bool evg_init(evg_t *g, const evg_step_t *steps, size_t count, uint32_t loop_s)
{
    if (!g || (!steps && count != 0)) return false;
    for (size_t i = 0; i < count; i++) {
        if (steps[i].action >= EVG__COUNT) return false;
        if (i > 0 && steps[i].t_s < steps[i - 1].t_s) return false;
        if (loop_s != 0 && steps[i].t_s >= loop_s) return false;
    }
    g->steps  = steps;
    g->count  = count;
    g->next   = 0;
    g->loop_s = loop_s;
    g->cycle  = 0;
    return true;
}

void evg_reset(evg_t *g)
{
    if (!g) return;
    g->next = 0;
    g->cycle = 0;
}

bool evg_poll(evg_t *g, uint32_t now_s, evg_step_t *out)
{
    if (!g || !out || g->count == 0) return false;

    if (g->next >= g->count) {
        if (g->loop_s == 0) return false;
        g->next = 0;                      /* новий цикл */
        g->cycle++;
    }
    const evg_step_t *s = &g->steps[g->next];
    uint64_t due = (uint64_t)g->cycle * g->loop_s + s->t_s;
    if (due > now_s) return false;

    out->t_s    = (uint32_t)due;
    out->action = s->action;
    out->arg    = s->arg;
    g->next++;
    return true;
}

bool evg_finished(const evg_t *g)
{
    return g && g->loop_s == 0 && g->next >= g->count;
}

const char *evg_action_name(evg_action_t a)
{
    switch (a) {
    case EVG_BACK:     return "back";
    case EVG_LOST:     return "lost";
    case EVG_SELECT:   return "select";
    case EVG_START:    return "start";
    case EVG_CANCEL:   return "cancel";
    case EVG_SEEN:     return "seen";
    case EVG_DONE:     return "done";
    case EVG_SCHEDULE: return "schedule";
    default:           return "?";
    }
}

bool evg_to_event(const evg_step_t *step, fd_time_us_t ts_us, event_t *out)
{
    if (!step || !out) return false;
    event_type_t t;
    switch (step->action) {
    case EVG_BACK:  t = EVT_PRESENCE_BACK; break;
    case EVG_LOST:  t = EVT_PRESENCE_LOST; break;
    case EVG_START: t = EVT_FOCUS_START;   break;
    case EVG_SEEN:  t = EVT_TASK_SEEN;     break;
    case EVG_DONE:  t = EVT_TASK_DONE;     break;
    default: return false;
    }
    memset(out, 0, sizeof *out);
    out->type  = t;
    out->ts_us = ts_us;
    if (t == EVT_TASK_SEEN || t == EVT_TASK_DONE) out->id = (uint16_t)step->arg;
    return true;
}

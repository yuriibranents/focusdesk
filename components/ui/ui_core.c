#include "ui_core.h"

#include <string.h>

void ui_ctrl_init(ui_ctrl_t *u, const ui_hw_t *hw)
{
    memset(u, 0, sizeof *u);
    u->hw = hw;
    u->clock_min = -1;
    u->dirty = true;
}

void ui_ctrl_set_goals(ui_ctrl_t *u, const goal_t *goals, uint8_t count)
{
    if (count > FD_MAX_GOALS) count = FD_MAX_GOALS;
    if (!goals) count = 0;

    bool     had  = u->goal_count > 0 && u->chosen < u->goal_count;
    uint16_t cid  = had ? u->goals[u->chosen].id : 0;

    if (count) memcpy(u->goals, goals, count * sizeof(goal_t));
    u->goal_count = count;

    u->chosen = 0;                                   /* за замовчуванням перша ціль */
    if (had) {
        for (uint8_t i = 0; i < count; i++)
            if (u->goals[i].id == cid) { u->chosen = i; break; }
    }
    u->selected = u->chosen;
    if (count == 0) u->list_open = false;
    u->dirty = true;
}

void ui_ctrl_command(ui_ctrl_t *u, const ui_cmd_t *cmd)
{
    if (!cmd) return;
    u->cmd = *cmd;
    u->have_cmd = true;
    if (cmd->screen != SCREEN_IDLE) { u->list_open = false; u->selected = u->chosen; }
    u->dirty = true;

    if (u->hw) {
        if (u->hw->ring)
            u->hw->ring(u->hw->ctx, cmd->ring_mode, cmd->r, cmd->g, cmd->b, cmd->ring_value);
        if (u->hw->sound && cmd->sound != SOUND_NONE)
            u->hw->sound(u->hw->ctx, cmd->sound);
    }
}

ui_screen_t ui_ctrl_screen(const ui_ctrl_t *u)
{
    if (!u->have_cmd) return u->list_open ? SCREEN_GOAL_LIST : SCREEN_IDLE;
    if (u->list_open && u->cmd.screen == SCREEN_IDLE) return SCREEN_GOAL_LIST;
    return u->cmd.screen;
}

static void fill_event(event_t *out, event_type_t type, uint16_t id)
{
    memset(out, 0, sizeof *out);
    out->type = type;
    out->id   = id;
}

bool ui_ctrl_input(ui_ctrl_t *u, ui_input_t in, event_t *out)
{
    if (in == UI_IN_NONE) return false;
    u->list_idle_s = 0;
    ui_screen_t scr = ui_ctrl_screen(u);

    switch (scr) {
    case SCREEN_IDLE:
        if (u->goal_count == 0) return false;
        if (in == UI_IN_SELECT) {                    /* енкодер: відкрити список */
            u->list_open = true;
            u->selected = u->chosen;
            u->dirty = true;
        } else if (in == UI_IN_ACTION && out) {      /* кнопка: старт підтвердженої цілі */
            const goal_t *g = &u->goals[u->chosen];
            fill_event(out, EVT_FOCUS_START, g->id);
            out->value = g->minutes;
            memcpy(out->text, g->title, sizeof out->text);
            out->text[sizeof out->text - 1] = '\0';
            return true;
        }
        return false;

    case SCREEN_GOAL_LIST:
        if (in == UI_IN_NEXT) {
            if (u->goal_count) u->selected = (uint8_t)((u->selected + 1) % u->goal_count);
            u->dirty = true;
        } else if (in == UI_IN_SELECT) {             /* підтвердити, назад на таймер */
            if (u->goal_count) u->chosen = u->selected;
            u->list_open = false;
            u->dirty = true;
        }
        return false;

    case SCREEN_FOCUS:
    case SCREEN_FOCUS_PAUSED:
        if (in == UI_IN_ACTION && out) {             /* кнопка: пауза / далі */
            fill_event(out, EVT_FOCUS_START, 0);
            return true;
        }
        return false;

    case SCREEN_TASK:
        if (!out) return false;
        if (in == UI_IN_SELECT || in == UI_IN_ACTION) {
            fill_event(out, EVT_TASK_SEEN, 0);       /* id = 0: найстаріша задача */
            return true;
        }
        if (in == UI_IN_LONG) {
            fill_event(out, EVT_TASK_DONE, 0);
            return true;
        }
        return false;

    default:
        return false;
    }
}

void ui_ctrl_tick(ui_ctrl_t *u, uint32_t dt_s, int16_t clock_min)
{
    if (clock_min != u->clock_min) {
        u->clock_min = clock_min;
        u->dirty = true;
    }
    if (u->list_open) {
        u->list_idle_s += dt_s;
        if (u->list_idle_s >= UI_LIST_TIMEOUT_S) {
            u->list_open = false;
            u->list_idle_s = 0;
            u->selected = u->chosen;                 /* без підтвердження вибір не змінюється */
            u->dirty = true;
        }
    }
}

bool ui_ctrl_render(ui_ctrl_t *u)
{
    if (!u->dirty || !u->hw) return false;
    ui_cmd_t eff;
    if (u->have_cmd) {
        eff = u->cmd;
    } else {
        memset(&eff, 0, sizeof eff);
        eff.screen = SCREEN_IDLE;
    }
    eff.screen = ui_ctrl_screen(u);

    screen_view_t v = {
        .goals = u->goals, .goal_count = u->goal_count,
        .selected = u->selected, .chosen = u->chosen, .clock_min = u->clock_min,
    };
    screen_render(&u->hw->display, &eff, &v);
    u->dirty = false;
    u->renders++;
    return true;
}

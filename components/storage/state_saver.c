#include "state_saver.h"

#include <string.h>

#define DEFAULT_MIN_GAP_S 5u
#define DEFAULT_RETRY_S   10u

void fd_saver_init(fd_saver_t *ss, const fd_kv_t *kv, const config_t *cfg)
{
    if (!ss) return;
    memset(ss, 0, sizeof(*ss));
    if (kv) ss->kv = *kv;
    config_t c = cfg ? *cfg : fd_config_default();
    ss->period_s  = c.nvs_save_period_s ? c.nvs_save_period_s : 30u;
    ss->min_gap_s = DEFAULT_MIN_GAP_S;
    ss->retry_s   = DEFAULT_RETRY_S;
}

/* ---------------- знімок і застосування ---------------- */

void fd_rt_capture(fd_rt_t *rt, const sitting_monitor_t *sm,
                   const focus_session_t *fs)
{
    memset(rt, 0, sizeof(*rt));
    rt->sm_state          = (uint8_t)sm->state;
    rt->break_was_due     = sm->break_was_due;
    rt->tracking_absence  = sm->tracking_absence;
    rt->alert_sent        = sm->alert_sent;
    rt->sit_s             = sm->sit_s;
    rt->away_s            = sm->away_s;
    rt->fs_state          = (uint8_t)fs->state;
    rt->goal              = fs->goal;
    rt->goal.title[FD_TEXT_MAX - 1] = '\0';
    rt->total_s           = fs->total_s;
    rt->remaining_s       = fs->remaining_s;
    rt->paused_s          = fs->paused_s;
}

void fd_rt_apply(const fd_rt_t *rt, sitting_monitor_t *sm, focus_session_t *fs)
{
    /* --- сидіння --- */
    switch ((sm_state_t)rt->sm_state) {
    case SM_SITTING:
    case SM_BREAK_DUE:
    case SM_AWAY:
        sm->state            = SM_AWAY;
        sm->sit_s            = rt->sit_s;
        sm->away_s           = 0;     /* тривалість простою невідома */
        sm->break_was_due    = (rt->sm_state == SM_BREAK_DUE) ||
                               (rt->sm_state == SM_AWAY && rt->break_was_due);
        sm->tracking_absence = true;
        sm->alert_sent       = false;
        break;
    case SM_ABSENT:
    default:
        break;                         /* чистий ABSENT після sm_init */
    }

    /* --- фокус-сесія --- */
    switch ((fs_state_t)rt->fs_state) {
    case FS_READY:
        fs->state = FS_READY;
        fs->goal = rt->goal;
        fs->total_s = rt->total_s;
        fs->remaining_s = rt->remaining_s;
        fs->paused_s = 0;
        fs->away_s = 0;
        break;
    case FS_RUNNING:
    case FS_PAUSED:
    case FS_SUSPENDED:
        if (rt->remaining_s == 0 || rt->total_s == 0) break;   /* нічого відновлювати */
        fs->state = (rt->fs_state == FS_SUSPENDED) ? FS_SUSPENDED : FS_PAUSED;
        fs->goal = rt->goal;
        fs->total_s = rt->total_s;
        fs->remaining_s = rt->remaining_s;
        fs->paused_s = rt->paused_s;
        fs->away_s = 0;
        break;
    case FS_IDLE:
    case FS_DONE:
    default:
        break;
    }
}

/* ---------------- відновлення ---------------- */

uint32_t fd_saver_restore(fd_saver_t *ss, sitting_monitor_t *sm,
                          focus_session_t *fs, task_scheduler_t *ts)
{
    uint32_t res = 0;
    if (!ss || !ss->kv.read) return 0;

    /* розклад */
    uint8_t *sc = ss->tmp_sc;
    size_t n = 0;
    fd_err_t e = ss->kv.read(ss->kv.ctx, FD_KEY_SCHEDULE, sc, FD_SC_MAX_BYTES, &n);
    if (e == FD_OK) {
        static schedule_t saved;                 /* ~1,2 КБ: не на стеку */
        if (fd_sched_decode(sc, n, &saved) == FD_OK &&
            ts_restore(ts, &saved) == FD_OK) {
            memcpy(ss->last_sc, sc, n);
            ss->last_sc_len = n;
            ss->have_sc = true;
            res |= FD_REST_SCHED;
        } else {
            res |= FD_REST_BAD;
        }
    } else if (e != FD_ERR_NOT_FOUND) {
        res |= FD_REST_BAD;
    }

    /* runtime */
    uint8_t *rb = ss->tmp_rt;
    n = 0;
    e = ss->kv.read(ss->kv.ctx, FD_KEY_RUNTIME, rb, FD_RT_MAX_BYTES, &n);
    if (e == FD_OK) {
        fd_rt_t rt;
        if (fd_rt_decode(rb, n, &rt) == FD_OK) {
            fd_rt_apply(&rt, sm, fs);
            memcpy(ss->last_rt, rb, n);
            ss->last_rt_len = n;
            ss->have_rt = true;
            res |= FD_REST_RT;
        } else {
            res |= FD_REST_BAD;
        }
    } else if (e != FD_ERR_NOT_FOUND) {
        res |= FD_REST_BAD;
    }

    /* «дискретний» стан для виявлення змін: після застосування */
    ss->last_sm_state = (uint8_t)sm->state;
    ss->last_fs_state = (uint8_t)fs->state;
    ss->last_goal_id  = fs->goal.id;
    ss->since_rt_s = 0;
    return res;
}

/* ---------------- запис ---------------- */

uint32_t fd_saver_tick(fd_saver_t *ss, uint32_t dt_s,
                       const sitting_monitor_t *sm, const focus_session_t *fs,
                       const task_scheduler_t *ts)
{
    uint32_t res = 0;
    if (!ss || !ss->kv.write || !sm || !fs || !ts || dt_s == 0) return 0;

    ss->since_rt_s += dt_s;
    ss->sched_wait_s = ss->sched_wait_s > dt_s ? ss->sched_wait_s - dt_s : 0;
    ss->rt_wait_s    = ss->rt_wait_s    > dt_s ? ss->rt_wait_s    - dt_s : 0;

    /* --- розклад: лише при зміні --- */
    if (ts_schedule_version(ts) != 0 && ss->sched_wait_s == 0) {
        uint8_t *sc = ss->tmp_sc;
        size_t n = fd_sched_encode(ts_schedule(ts), sc, FD_SC_MAX_BYTES);
        if (n != 0 && (!ss->have_sc || n != ss->last_sc_len ||
                       memcmp(sc, ss->last_sc, n) != 0)) {
            if (ss->kv.write(ss->kv.ctx, FD_KEY_SCHEDULE, sc, n) == FD_OK) {
                memcpy(ss->last_sc, sc, n);
                ss->last_sc_len = n;
                ss->have_sc = true;
                ss->writes_sched++;
                res |= FD_SAVE_SCHED;
            } else {
                ss->write_errors++;
                ss->sched_wait_s = ss->retry_s;
                res |= FD_SAVE_ERR;
            }
        }
    }

    /* --- runtime --- */
    fd_rt_t rt;
    fd_rt_capture(&rt, sm, fs);
    uint8_t *rb = ss->tmp_rt;
    size_t n = fd_rt_encode(&rt, rb, FD_RT_MAX_BYTES);
    if (n == 0 || ss->rt_wait_s != 0) return res;

    bool changed = !ss->have_rt || n != ss->last_rt_len ||
                   memcmp(rb, ss->last_rt, n) != 0;
    bool discrete = rt.sm_state != ss->last_sm_state ||
                    rt.fs_state != ss->last_fs_state ||
                    rt.goal.id  != ss->last_goal_id;
    bool want = false;
    if (changed && discrete && ss->since_rt_s >= ss->min_gap_s) want = true;
    if (changed && ss->since_rt_s >= ss->period_s) want = true;
    if (!want) return res;

    if (ss->kv.write(ss->kv.ctx, FD_KEY_RUNTIME, rb, n) == FD_OK) {
        memcpy(ss->last_rt, rb, n);
        ss->last_rt_len = n;
        ss->have_rt = true;
        ss->last_sm_state = rt.sm_state;
        ss->last_fs_state = rt.fs_state;
        ss->last_goal_id  = rt.goal.id;
        ss->since_rt_s = 0;
        ss->writes_rt++;
        res |= FD_SAVE_RT;
    } else {
        ss->write_errors++;
        ss->rt_wait_s = ss->retry_s;
        res |= FD_SAVE_ERR;
    }
    return res;
}

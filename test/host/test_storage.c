/* Host-тести storage (B8): кодек, політика запису, відновлення. Без ESP-IDF. */
#include "state_saver.h"
#include <stdio.h>
#include <string.h>

static int checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------- тестове сховище в пам'яті ---------- */
typedef struct { char key[16]; uint8_t data[FD_SC_MAX_BYTES]; size_t len; bool used; } slot_t;
typedef struct {
    slot_t slot[4];
    bool   fail_write;
    int    write_calls;
    fd_err_t read_error;     /* якщо != FD_OK, read повертає це */
} ram_kv_t;

static slot_t *find(ram_kv_t *m, const char *key, bool create)
{
    for (int i = 0; i < 4; i++)
        if (m->slot[i].used && strcmp(m->slot[i].key, key) == 0) return &m->slot[i];
    if (!create) return NULL;
    for (int i = 0; i < 4; i++)
        if (!m->slot[i].used) { m->slot[i].used = true; snprintf(m->slot[i].key, 16, "%s", key); return &m->slot[i]; }
    return NULL;
}
static fd_err_t ram_write(void *c, const char *key, const void *d, size_t n)
{
    ram_kv_t *m = c; m->write_calls++;
    if (m->fail_write) return FD_ERR_STORAGE;
    slot_t *s = find(m, key, true);
    if (!s || n > sizeof s->data) return FD_ERR_STORAGE;
    memcpy(s->data, d, n); s->len = n;
    return FD_OK;
}
static fd_err_t ram_read(void *c, const char *key, void *buf, size_t cap, size_t *out)
{
    ram_kv_t *m = c;
    if (m->read_error != FD_OK) return m->read_error;
    slot_t *s = find(m, key, false);
    if (!s) return FD_ERR_NOT_FOUND;
    if (s->len > cap) return FD_ERR_STORAGE;
    memcpy(buf, s->data, s->len); *out = s->len;
    return FD_OK;
}
static fd_kv_t kv_of(ram_kv_t *m)
{
    fd_kv_t k = { m, ram_write, ram_read };
    return k;
}

static event_t mk(event_type_t t, int32_t value)
{
    event_t e; memset(&e, 0, sizeof e);
    e.type = t; e.value = value;
    return e;
}

/* ---------- набір автоматів ---------- */
typedef struct {
    sitting_monitor_t sm;
    focus_session_t   fs;
    task_scheduler_t  ts;
} dev_t;

static void dev_init(dev_t *d)
{
    sm_init(&d->sm, NULL); fs_init(&d->fs, NULL); ts_init(&d->ts, NULL);
}
static void dev_ev(dev_t *d, event_type_t t)
{
    event_t in = mk(t, 0), out;
    sm_handle_event(&d->sm, &in);
    (void)fs_handle_event(&d->fs, &in, &out);
    (void)ts_handle_event(&d->ts, &in, &out);
}
/* n тіків по 1 с; повертає першу вихідну подію заданого типу (або EVT__COUNT) */
static int dev_ticks(dev_t *d, int n, event_type_t want, fd_unix_t utc)
{
    int hits = 0;
    for (int i = 0; i < n; i++) {
        event_t o;
        if (sm_tick(&d->sm, 1, 0, &o) && o.type == want) hits++;
        if (fs_tick(&d->fs, 1, 0, &o) && o.type == want) hits++;
        if (ts_tick(&d->ts, 1, utc, 0, &o) && o.type == want) hits++;
    }
    return hits;
}

/* перерахувати CRC у кінці блока */
static void fix_crc(uint8_t *b, size_t n)
{
    uint32_t c = fd_crc32(b, n - 4);
    b[n-4] = c; b[n-3] = c >> 8; b[n-2] = c >> 16; b[n-1] = c >> 24;
}

static schedule_t full_schedule(void)
{
    schedule_t s; memset(&s, 0, sizeof s);
    s.schedule_version = 0xFFFFFFF0u;
    s.goal_count = FD_MAX_GOALS; s.task_count = FD_MAX_TASKS;
    for (int i = 0; i < FD_MAX_GOALS; i++) {
        s.goals[i].id = (uint16_t)(100 + i); s.goals[i].minutes = (uint16_t)(5 * (i + 1));
        memset(s.goals[i].title, 'a' + i, FD_TEXT_MAX - 1);
    }
    for (int i = 0; i < FD_MAX_TASKS; i++) {
        s.tasks[i].id = (uint16_t)(i + 1);
        s.tasks[i].time_utc = 1800000000LL + 3600LL * i;
        s.tasks[i].tz_offset_min = (int16_t)(i % 2 ? -330 : 120);
        memset(s.tasks[i].text, 'A' + i, FD_TEXT_MAX - 1);
        s.tasks[i].status = (task_status_t)(i % 4);
    }
    return s;
}

static uint32_t g_seed;
static uint32_t rnd32(void) { g_seed = g_seed * 1664525u + 1013904223u; return g_seed; }
static uint8_t  rnd8(void)  { return (uint8_t)(rnd32() >> 24); }
static uint32_t rnd16(void) { return rnd32() >> 16; }

/* ====================== кодек ====================== */
static void test_codec(void)
{
    CHECK(fd_crc32("123456789", 9) == 0xCBF43926u);
    CHECK(fd_crc32("", 0) == 0u);

    fd_rt_t rt; memset(&rt, 0, sizeof rt);
    rt.sm_state = SM_BREAK_DUE; rt.break_was_due = true; rt.sit_s = 4000; rt.away_s = 17;
    rt.fs_state = FS_PAUSED; rt.goal.id = 7; rt.goal.minutes = 25;
    snprintf(rt.goal.title, FD_TEXT_MAX, "Глибока робота");
    rt.total_s = 1500; rt.remaining_s = 900; rt.paused_s = 33;
    uint8_t buf[FD_RT_MAX_BYTES];
    size_t n = fd_rt_encode(&rt, buf, sizeof buf);
    CHECK(n > 0 && n <= FD_RT_MAX_BYTES);
    fd_rt_t back;
    CHECK(fd_rt_decode(buf, n, &back) == FD_OK);
    CHECK(back.sm_state == SM_BREAK_DUE && back.break_was_due && !back.tracking_absence);
    CHECK(back.sit_s == 4000 && back.away_s == 17 && back.fs_state == FS_PAUSED);
    CHECK(back.goal.id == 7 && back.goal.minutes == 25 && strcmp(back.goal.title, rt.goal.title) == 0);
    CHECK(back.total_s == 1500 && back.remaining_s == 900 && back.paused_s == 33);
    CHECK(fd_rt_encode(&rt, buf, n - 1) == 0);          /* не вмістилось */
    CHECK(fd_rt_encode(NULL, buf, sizeof buf) == 0);

    /* будь-яка зміна одного байта або обрізання = відмова */
    int rejected = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t t[FD_RT_MAX_BYTES]; memcpy(t, buf, n); t[i] ^= 0x01;
        if (fd_rt_decode(t, n, &back) != FD_OK) rejected++;
    }
    CHECK(rejected == (int)n);
    for (size_t k = 0; k < n; k++) CHECK(fd_rt_decode(buf, k, &back) != FD_OK);
    { uint8_t t[FD_RT_MAX_BYTES + 1]; memcpy(t, buf, n); t[n] = 0;
      CHECK(fd_rt_decode(t, n + 1, &back) != FD_OK); }
    CHECK(fd_rt_decode(NULL, 0, &back) != FD_OK);
    CHECK(fd_rt_decode(buf, n, NULL) == FD_ERR_INVALID_ARG);

    /* змістовно хибні значення з правильним CRC */
    { fd_rt_t bad = rt; bad.sm_state = 9; uint8_t t[FD_RT_MAX_BYTES];
      size_t m = fd_rt_encode(&bad, t, sizeof t); CHECK(fd_rt_decode(t, m, &back) != FD_OK); }
    { fd_rt_t bad = rt; bad.fs_state = 9; uint8_t t[FD_RT_MAX_BYTES];
      size_t m = fd_rt_encode(&bad, t, sizeof t); CHECK(fd_rt_decode(t, m, &back) != FD_OK); }
    { fd_rt_t bad = rt; bad.remaining_s = bad.total_s + 1; uint8_t t[FD_RT_MAX_BYTES];
      size_t m = fd_rt_encode(&bad, t, sizeof t); CHECK(fd_rt_decode(t, m, &back) != FD_OK); }

    /* розклад: повний обсяг */
    schedule_t s = full_schedule();
    uint8_t sc[FD_SC_MAX_BYTES];
    size_t m = fd_sched_encode(&s, sc, sizeof sc);
    CHECK(m > 0 && m <= FD_SC_MAX_BYTES);
    schedule_t d;
    CHECK(fd_sched_decode(sc, m, &d) == FD_OK);
    CHECK(d.schedule_version == s.schedule_version && d.goal_count == 8 && d.task_count == 16);
    int same = 1;
    for (int i = 0; i < FD_MAX_GOALS; i++)
        same &= d.goals[i].id == s.goals[i].id && d.goals[i].minutes == s.goals[i].minutes &&
                strcmp(d.goals[i].title, s.goals[i].title) == 0;
    for (int i = 0; i < FD_MAX_TASKS; i++)
        same &= d.tasks[i].id == s.tasks[i].id && d.tasks[i].time_utc == s.tasks[i].time_utc &&
                d.tasks[i].tz_offset_min == s.tasks[i].tz_offset_min &&
                d.tasks[i].status == s.tasks[i].status &&
                strcmp(d.tasks[i].text, s.tasks[i].text) == 0;
    CHECK(same);
    CHECK(fd_sched_encode(&s, sc, m - 1) == 0);

    rejected = 0;
    for (size_t i = 0; i < m; i++) {
        uint8_t t[FD_SC_MAX_BYTES]; memcpy(t, sc, m); t[i] ^= 0x80;
        if (fd_sched_decode(t, m, &d) != FD_OK) rejected++;
    }
    CHECK(rejected == (int)m);
    for (size_t k = 0; k < m; k += 7) CHECK(fd_sched_decode(sc, k, &d) != FD_OK);

    /* порожній розклад */
    schedule_t e; memset(&e, 0, sizeof e); e.schedule_version = 1;
    size_t em = fd_sched_encode(&e, sc, sizeof sc);
    CHECK(em > 0 && fd_sched_decode(sc, em, &d) == FD_OK && d.task_count == 0);

    /* з правильним CRC, але хибним вмістом */
    { uint8_t t[FD_SC_MAX_BYTES]; memcpy(t, sc, 0);
      size_t k = fd_sched_encode(&s, t, sizeof t);
      t[8 + 4 + 1] = FD_MAX_TASKS + 1; fix_crc(t, k);          /* task_count завеликий */
      CHECK(fd_sched_decode(t, k, &d) != FD_OK);
      k = fd_sched_encode(&s, t, sizeof t);
      t[8 + 4] = FD_MAX_GOALS + 1; fix_crc(t, k);              /* goal_count завеликий */
      CHECK(fd_sched_decode(t, k, &d) != FD_OK);
      k = fd_sched_encode(&s, t, sizeof t);
      t[k - 4 - 1] = 9; fix_crc(t, k);                         /* статус задачі 9 */
      CHECK(fd_sched_decode(t, k, &d) != FD_OK);
      k = fd_sched_encode(&s, t, sizeof t);
      t[8 + 6 + 4 + FD_TEXT_MAX - 1] = 'x'; fix_crc(t, k);     /* рядок цілі без кінця */
      CHECK(fd_sched_decode(t, k, &d) != FD_OK); }
    CHECK(fd_sched_encode(NULL, sc, sizeof sc) == 0);
    { schedule_t bad = s; bad.task_count = FD_MAX_TASKS + 1;
      CHECK(fd_sched_encode(&bad, sc, sizeof sc) == 0); }
}

/* ====================== фазз ====================== */
static void test_fuzz(void)
{
    #define RND() rnd8()
    g_seed = 987654321u;
    schedule_t s = full_schedule(), d;
    uint8_t sc[FD_SC_MAX_BYTES], rb[FD_RT_MAX_BYTES];
    size_t m = fd_sched_encode(&s, sc, sizeof sc);
    fd_rt_t rt; memset(&rt, 0, sizeof rt); rt.total_s = 100; rt.remaining_s = 50;
    size_t rn = fd_rt_encode(&rt, rb, sizeof rb);
    int sane = 1, accepted = 0;
    for (int i = 0; i < 20000; i++) {
        uint8_t t[FD_SC_MAX_BYTES]; memcpy(t, sc, m);
        int muts = 1 + RND() % 4;
        for (int k = 0; k < muts; k++) { size_t pos = 8 + RND() % (m - 12); t[pos] = RND(); }
        fix_crc(t, m);                                  /* дійти до перевірок змісту */
        if (fd_sched_decode(t, m, &d) == FD_OK) {
            accepted++;
            sane &= d.goal_count <= FD_MAX_GOALS && d.task_count <= FD_MAX_TASKS;
            for (int g = 0; g < d.goal_count; g++) sane &= d.goals[g].title[FD_TEXT_MAX-1] == 0;
            for (int q = 0; q < d.task_count; q++)
                sane &= d.tasks[q].text[FD_TEXT_MAX-1] == 0 && d.tasks[q].status <= TASK_DONE;
        }
        uint8_t u[FD_RT_MAX_BYTES]; memcpy(u, rb, rn);
        { size_t pos = 8 + RND() % (rn - 12); u[pos] = RND(); } fix_crc(u, rn);
        fd_rt_t o;
        if (fd_rt_decode(u, rn, &o) == FD_OK)
            sane &= o.sm_state <= 3 && o.fs_state <= 5 && o.remaining_s <= o.total_s &&
                    o.goal.title[FD_TEXT_MAX-1] == 0;
        /* повністю випадкові байти */
        uint8_t r[64]; for (int k = 0; k < 64; k++) r[k] = RND();
        (void)fd_rt_decode(r, sizeof r, &o); (void)fd_sched_decode(r, sizeof r, &d);
    }
    CHECK(sane);
    CHECK(accepted > 0);        /* фазз справді доходив до розбору змісту */
}

/* ====================== відновлення ====================== */
static void test_restore_sitting(void)
{
    ram_kv_t kvs; memset(&kvs, 0, sizeof kvs);
    fd_saver_t ss; fd_kv_t kv = kv_of(&kvs);
    static dev_t a, b;

    /* людина сидить 100 с, стан зберігається */
    dev_init(&a); fd_saver_init(&ss, &kv, NULL);
    dev_ev(&a, EVT_PRESENCE_BACK);
    dev_ticks(&a, 100, EVT__COUNT, -1);
    CHECK(sm_state(&a.sm) == SM_SITTING && sm_sit_seconds(&a.sm) == 100);
    for (int i = 0; i < 40; i++) (void)fd_saver_tick(&ss, 1, &a.sm, &a.fs, &a.ts);
    CHECK(ss.writes_rt >= 1);
    /* актуальний знімок для чистоти перевірки */
    ram_kv_t k2; memset(&k2, 0, sizeof k2);
    fd_rt_t rt; fd_rt_capture(&rt, &a.sm, &a.fs);
    uint8_t buf[FD_RT_MAX_BYTES]; size_t n = fd_rt_encode(&rt, buf, sizeof buf);
    ram_write(&k2, FD_KEY_RUNTIME, buf, n);

    /* «перезапуск» */
    dev_init(&b); fd_kv_t kv2 = kv_of(&k2); fd_saver_t s2; fd_saver_init(&s2, &kv2, NULL);
    uint32_t r = fd_saver_restore(&s2, &b.sm, &b.fs, &b.ts);
    CHECK(r == FD_REST_RT);
    CHECK(sm_state(&b.sm) == SM_AWAY && sm_sit_seconds(&b.sm) == sm_sit_seconds(&a.sm));
    dev_ev(&b, EVT_PRESENCE_BACK);                       /* людина на місці */
    CHECK(sm_state(&b.sm) == SM_SITTING && sm_sit_seconds(&b.sm) == sm_sit_seconds(&a.sm));
    dev_ticks(&b, 10, EVT__COUNT, -1);
    CHECK(sm_sit_seconds(&b.sm) == sm_sit_seconds(&a.sm) + 10);

    /* перезапуск, людина не повернулась >= break_reset: перерва зарахована */
    dev_init(&b); fd_saver_init(&s2, &kv2, NULL);
    (void)fd_saver_restore(&s2, &b.sm, &b.fs, &b.ts);
    int done = dev_ticks(&b, 601, EVT_BREAK_DONE, -1);
    CHECK(done == 1 && sm_state(&b.sm) == SM_ABSENT && sm_sit_seconds(&b.sm) == 0);

    /* BREAK_DUE зберігається, подія повторно не видається */
    dev_init(&a); dev_ev(&a, EVT_PRESENCE_BACK);
    CHECK(dev_ticks(&a, 3600, EVT_BREAK_DUE, -1) == 1 && sm_state(&a.sm) == SM_BREAK_DUE);
    fd_rt_capture(&rt, &a.sm, &a.fs); n = fd_rt_encode(&rt, buf, sizeof buf);
    memset(&k2, 0, sizeof k2); ram_write(&k2, FD_KEY_RUNTIME, buf, n);
    dev_init(&b); fd_saver_init(&s2, &kv2, NULL);
    (void)fd_saver_restore(&s2, &b.sm, &b.fs, &b.ts);
    dev_ev(&b, EVT_PRESENCE_BACK);
    CHECK(sm_state(&b.sm) == SM_BREAK_DUE);
    CHECK(dev_ticks(&b, 600, EVT_BREAK_DUE, -1) == 0);

    /* ABSENT лишається ABSENT */
    dev_init(&a);
    fd_rt_capture(&rt, &a.sm, &a.fs); n = fd_rt_encode(&rt, buf, sizeof buf);
    memset(&k2, 0, sizeof k2); ram_write(&k2, FD_KEY_RUNTIME, buf, n);
    dev_init(&b); fd_saver_init(&s2, &kv2, NULL);
    CHECK(fd_saver_restore(&s2, &b.sm, &b.fs, &b.ts) == FD_REST_RT);
    CHECK(sm_state(&b.sm) == SM_ABSENT && !b.sm.tracking_absence);
}

static void test_restore_focus(void)
{
    static dev_t a, b;
    ram_kv_t kvs; fd_kv_t kv = kv_of(&kvs); fd_saver_t ss;
    goal_t g; memset(&g, 0, sizeof g); g.id = 3; g.minutes = 25;
    snprintf(g.title, FD_TEXT_MAX, "Deep work");
    uint8_t buf[FD_RT_MAX_BYTES]; fd_rt_t rt; size_t n;

    /* RUNNING -> після перезапуску PAUSED з тим самим залишком */
    dev_init(&a);
    CHECK(fs_select_goal(&a.fs, &g));
    dev_ev(&a, EVT_FOCUS_START);
    dev_ticks(&a, 100, EVT__COUNT, -1);
    CHECK(fs_state(&a.fs) == FS_RUNNING && fs_remaining_seconds(&a.fs) == 1400);
    fd_rt_capture(&rt, &a.sm, &a.fs); n = fd_rt_encode(&rt, buf, sizeof buf);
    memset(&kvs, 0, sizeof kvs); ram_write(&kvs, FD_KEY_RUNTIME, buf, n);
    dev_init(&b); fd_saver_init(&ss, &kv, NULL);
    CHECK(fd_saver_restore(&ss, &b.sm, &b.fs, &b.ts) == FD_REST_RT);
    CHECK(fs_state(&b.fs) == FS_PAUSED && fs_remaining_seconds(&b.fs) == 1400);
    CHECK(fs_goal(&b.fs)->id == 3 && strcmp(fs_goal(&b.fs)->title, "Deep work") == 0);
    {   event_t in = mk(EVT_PRESENCE_BACK, 0), out;
        CHECK(fs_handle_event(&b.fs, &in, &out) && out.type == EVT_FOCUS_RESUME && out.value == 1400);
        CHECK(fs_state(&b.fs) == FS_RUNNING); }
    dev_ticks(&b, 60, EVT__COUNT, -1);
    CHECK(fs_remaining_seconds(&b.fs) == 1340);

    /* PAUSED -> PAUSED -> SUSPENDED після 10 хв відсутності */
    dev_init(&b); fd_saver_init(&ss, &kv, NULL);
    (void)fd_saver_restore(&ss, &b.sm, &b.fs, &b.ts);
    CHECK(dev_ticks(&b, 600, EVT_FOCUS_SUSPENDED, -1) == 1 && fs_state(&b.fs) == FS_SUSPENDED);

    /* SUSPENDED зберігається, кнопка поновлює */
    fd_rt_capture(&rt, &b.sm, &b.fs); n = fd_rt_encode(&rt, buf, sizeof buf);
    memset(&kvs, 0, sizeof kvs); ram_write(&kvs, FD_KEY_RUNTIME, buf, n);
    dev_init(&a); fd_saver_init(&ss, &kv, NULL);
    (void)fd_saver_restore(&ss, &a.sm, &a.fs, &a.ts);
    CHECK(fs_state(&a.fs) == FS_SUSPENDED);
    {   event_t in = mk(EVT_FOCUS_START, 0), out;
        CHECK(fs_handle_event(&a.fs, &in, &out) && out.type == EVT_FOCUS_RESUME); }

    /* READY лишається READY, і кнопка запускає сесію */
    dev_init(&a); CHECK(fs_select_goal(&a.fs, &g));
    fd_rt_capture(&rt, &a.sm, &a.fs); n = fd_rt_encode(&rt, buf, sizeof buf);
    memset(&kvs, 0, sizeof kvs); ram_write(&kvs, FD_KEY_RUNTIME, buf, n);
    dev_init(&b); fd_saver_init(&ss, &kv, NULL);
    (void)fd_saver_restore(&ss, &b.sm, &b.fs, &b.ts);
    CHECK(fs_state(&b.fs) == FS_READY && fs_goal(&b.fs)->id == 3);
    {   event_t in = mk(EVT_FOCUS_START, 0), out;
        CHECK(fs_handle_event(&b.fs, &in, &out) && out.type == EVT_FOCUS_START && out.value == 25); }

    /* IDLE і DONE -> IDLE */
    dev_init(&a);
    memset(&rt, 0, sizeof rt); rt.fs_state = FS_DONE; rt.total_s = 60; rt.remaining_s = 0;
    n = fd_rt_encode(&rt, buf, sizeof buf);
    memset(&kvs, 0, sizeof kvs); ram_write(&kvs, FD_KEY_RUNTIME, buf, n);
    fd_saver_init(&ss, &kv, NULL);
    (void)fd_saver_restore(&ss, &a.sm, &a.fs, &a.ts);
    CHECK(fs_state(&a.fs) == FS_IDLE);
    /* RUNNING із нульовим залишком нічого не відновлює */
    memset(&rt, 0, sizeof rt); rt.fs_state = FS_RUNNING; rt.total_s = 60; rt.remaining_s = 0;
    n = fd_rt_encode(&rt, buf, sizeof buf);
    memset(&kvs, 0, sizeof kvs); ram_write(&kvs, FD_KEY_RUNTIME, buf, n);
    dev_init(&a); fd_saver_init(&ss, &kv, NULL);
    (void)fd_saver_restore(&ss, &a.sm, &a.fs, &a.ts);
    CHECK(fs_state(&a.fs) == FS_IDLE);
}

static schedule_t demo_sched(uint32_t ver)
{
    schedule_t s; memset(&s, 0, sizeof s);
    s.schedule_version = ver; s.goal_count = 1; s.task_count = 3;
    s.goals[0].id = 1; s.goals[0].minutes = 25; snprintf(s.goals[0].title, FD_TEXT_MAX, "Goal");
    for (int i = 0; i < 3; i++) {
        s.tasks[i].id = (uint16_t)(i + 1);
        s.tasks[i].time_utc = 1000 + 10 * i;
        snprintf(s.tasks[i].text, FD_TEXT_MAX, "Task %d", i + 1);
    }
    return s;
}

static void test_restore_tasks(void)
{
    static dev_t a, b;
    ram_kv_t kvs; memset(&kvs, 0, sizeof kvs);
    fd_kv_t kv = kv_of(&kvs); fd_saver_t ss; fd_saver_init(&ss, &kv, NULL);

    dev_init(&a);
    schedule_t s = demo_sched(5);
    event_t out;
    CHECK(ts_set_schedule(&a.ts, &s, 0, &out) == FD_OK);
    /* усі три настали: по одній події на тік */
    CHECK(dev_ticks(&a, 5, EVT_TASK_DUE, 2000) == 3);
    {   event_t in = mk(EVT_TASK_SEEN, 0); in.id = 2;
        CHECK(ts_handle_event(&a.ts, &in, &out)); }
    {   event_t in = mk(EVT_TASK_DONE, 0); in.id = 3;
        CHECK(ts_handle_event(&a.ts, &in, &out)); }
    CHECK(ts_find(&a.ts, 1)->status == TASK_DUE);
    CHECK(ts_find(&a.ts, 2)->status == TASK_SEEN);
    CHECK(ts_find(&a.ts, 3)->status == TASK_DONE);

    uint32_t r = fd_saver_tick(&ss, 1, &a.sm, &a.fs, &a.ts);
    CHECK((r & FD_SAVE_SCHED) != 0);

    /* перезапуск */
    dev_init(&b); fd_saver_t s2; fd_saver_init(&s2, &kv, NULL);
    r = fd_saver_restore(&s2, &b.sm, &b.fs, &b.ts);
    CHECK((r & FD_REST_SCHED) && !(r & FD_REST_BAD));
    CHECK(ts_schedule_version(&b.ts) == 5);
    CHECK(ts_find(&b.ts, 1)->status == TASK_DUE);
    CHECK(ts_find(&b.ts, 2)->status == TASK_SEEN);
    CHECK(ts_find(&b.ts, 3)->status == TASK_DONE);
    CHECK(strcmp(ts_find(&b.ts, 2)->text, "Task 2") == 0);
    /* незакрите нагадування видається знову, SEEN і DONE мовчать */
    event_t o;
    CHECK(ts_tick(&b.ts, 1, 2000, 0, &o) && o.type == EVT_TASK_DUE && o.id == 1);
    CHECK(!ts_tick(&b.ts, 1, 2000, 0, &o) || o.id == 1);
    /* старий розклад більше не приймається */
    schedule_t old = demo_sched(5);
    CHECK(ts_set_schedule(&b.ts, &old, 0, &o) == FD_ERR_STATE);
    schedule_t nw = demo_sched(6);
    CHECK(ts_set_schedule(&b.ts, &nw, 0, &o) == FD_OK);
}

/* ====================== політика запису ====================== */
static void test_policy(void)
{
    static dev_t d;
    ram_kv_t kvs; fd_kv_t kv = kv_of(&kvs); fd_saver_t ss;

    /* спокій: ABSENT + IDLE без розкладу */
    memset(&kvs, 0, sizeof kvs); dev_init(&d); fd_saver_init(&ss, &kv, NULL);
    for (int t = 0; t < 29; t++) CHECK(fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts) == 0);
    CHECK(kvs.write_calls == 0);
    uint32_t r = fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts);     /* t = 30: початковий запис */
    CHECK(r == FD_SAVE_RT && kvs.write_calls == 1);
    for (int t = 0; t < 600; t++) CHECK(fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts) == 0);
    CHECK(kvs.write_calls == 1);

    /* сидіння 100 с: перехід станів на 5-й секунді, далі раз на 30 с */
    memset(&kvs, 0, sizeof kvs); dev_init(&d); fd_saver_init(&ss, &kv, NULL);
    dev_ev(&d, EVT_PRESENCE_BACK);
    int writes_at[8], nw = 0;
    for (int t = 1; t <= 100; t++) {
        dev_ticks(&d, 1, EVT__COUNT, -1);
        if (fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts) & FD_SAVE_RT) { if (nw < 8) writes_at[nw] = t; nw++; }
    }
    CHECK(nw == 4);
    CHECK(writes_at[0] == 5 && writes_at[1] == 35 && writes_at[2] == 65 && writes_at[3] == 95);

    /* швидке миготіння станів: не частіше ніж раз на min_gap_s */
    memset(&kvs, 0, sizeof kvs); dev_init(&d); fd_saver_init(&ss, &kv, NULL);
    for (int t = 0; t < 120; t++) {
        dev_ev(&d, (t % 2) ? EVT_PRESENCE_LOST : EVT_PRESENCE_BACK);
        dev_ticks(&d, 1, EVT__COUNT, -1);
        (void)fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts);
    }
    CHECK(kvs.write_calls <= 120 / 5 + 1);

    /* розклад пишеться при зміні, і лише тоді */
    memset(&kvs, 0, sizeof kvs); dev_init(&d); fd_saver_init(&ss, &kv, NULL);
    schedule_t s = demo_sched(1); event_t o;
    CHECK(ts_set_schedule(&d.ts, &s, 0, &o) == FD_OK);
    r = fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts);
    CHECK(r & FD_SAVE_SCHED);
    for (int t = 0; t < 20; t++) CHECK(!(fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts) & FD_SAVE_SCHED));
    CHECK(ss.writes_sched == 1);
    dev_ticks(&d, 1, EVT_TASK_DUE, 5000);                           /* перша задача -> DUE */
    r = fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts);
    CHECK(r & FD_SAVE_SCHED);
    CHECK(ss.writes_sched == 2);
    {   event_t in = mk(EVT_TASK_SEEN, 0); (void)ts_handle_event(&d.ts, &in, &o); }
    CHECK(fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts) & FD_SAVE_SCHED);
    CHECK(ss.writes_sched == 3);

    /* збій запису: повтор не раніше retry_s, без довбання */
    memset(&kvs, 0, sizeof kvs); dev_init(&d); fd_saver_init(&ss, &kv, NULL);
    kvs.fail_write = true;
    s = demo_sched(2); CHECK(ts_set_schedule(&d.ts, &s, 0, &o) == FD_OK);
    r = fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts);
    CHECK((r & FD_SAVE_ERR) && !(r & FD_SAVE_SCHED) && ss.write_errors == 1);
    int calls = kvs.write_calls;
    for (int t = 0; t < 9; t++) (void)fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts);
    CHECK(kvs.write_calls == calls);                                 /* пауза */
    (void)fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts);
    CHECK(kvs.write_calls == calls + 1);                             /* повтор */
    kvs.fail_write = false;
    for (int t = 0; t < 12; t++) (void)fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts);
    CHECK(ss.writes_sched == 1);                                     /* нарешті записано */
    CHECK(find(&kvs, FD_KEY_SCHEDULE, false) != NULL);

    /* після відновлення сам перезапуск записів не викликає */
    dev_init(&d); fd_saver_t s2; fd_saver_init(&s2, &kv, NULL);
    CHECK((fd_saver_restore(&s2, &d.sm, &d.fs, &d.ts) & FD_REST_SCHED) != 0);
    kvs.write_calls = 0;
    for (int t = 0; t < 29; t++) (void)fd_saver_tick(&s2, 1, &d.sm, &d.fs, &d.ts);
    CHECK(kvs.write_calls == 0);

    /* великий dt і порожні аргументи */
    CHECK(fd_saver_tick(NULL, 1, &d.sm, &d.fs, &d.ts) == 0);
    CHECK(fd_saver_tick(&s2, 0, &d.sm, &d.fs, &d.ts) == 0);
    CHECK(fd_saver_tick(&s2, 1, NULL, &d.fs, &d.ts) == 0);
}

static void test_corrupt(void)
{
    static dev_t d, a;
    ram_kv_t kvs; fd_kv_t kv = kv_of(&kvs); fd_saver_t ss;

    /* порожнє сховище: чистий старт без «пошкоджено» */
    memset(&kvs, 0, sizeof kvs); dev_init(&d); fd_saver_init(&ss, &kv, NULL);
    CHECK(fd_saver_restore(&ss, &d.sm, &d.fs, &d.ts) == 0);
    CHECK(sm_state(&d.sm) == SM_ABSENT && fs_state(&d.fs) == FS_IDLE && ts_schedule_version(&d.ts) == 0);

    /* пошкоджені блоки: ігноруються, пристрій стартує чисто */
    dev_init(&a); dev_ev(&a, EVT_PRESENCE_BACK); dev_ticks(&a, 50, EVT__COUNT, -1);
    schedule_t s = demo_sched(3); event_t o;
    CHECK(ts_set_schedule(&a.ts, &s, 0, &o) == FD_OK);
    memset(&kvs, 0, sizeof kvs); fd_saver_init(&ss, &kv, NULL);
    for (int t = 0; t < 40; t++) (void)fd_saver_tick(&ss, 1, &a.sm, &a.fs, &a.ts);
    CHECK(find(&kvs, FD_KEY_RUNTIME, false) && find(&kvs, FD_KEY_SCHEDULE, false));
    find(&kvs, FD_KEY_RUNTIME, false)->data[12] ^= 0x55;
    find(&kvs, FD_KEY_SCHEDULE, false)->data[20] ^= 0x55;
    dev_init(&d); fd_saver_init(&ss, &kv, NULL);
    uint32_t r = fd_saver_restore(&ss, &d.sm, &d.fs, &d.ts);
    CHECK((r & FD_REST_BAD) && !(r & FD_REST_RT) && !(r & FD_REST_SCHED));
    CHECK(sm_state(&d.sm) == SM_ABSENT && ts_schedule_version(&d.ts) == 0);
    /* і після цього нормально працює далі й перезаписує коректні дані */
    CHECK(ts_set_schedule(&d.ts, &s, 0, &o) == FD_OK);
    CHECK(fd_saver_tick(&ss, 1, &d.sm, &d.fs, &d.ts) & FD_SAVE_SCHED);

    /* збій читання NVS */
    memset(&kvs, 0, sizeof kvs); kvs.read_error = FD_ERR_STORAGE;
    dev_init(&d); fd_saver_init(&ss, &kv, NULL);
    r = fd_saver_restore(&ss, &d.sm, &d.fs, &d.ts);
    CHECK((r & FD_REST_BAD) && sm_state(&d.sm) == SM_ABSENT);
    CHECK(fd_saver_restore(NULL, &d.sm, &d.fs, &d.ts) == 0);
}

/* ====================== випадкові «перезапуски» ====================== */
static void test_random_reboots(void)
{
    static dev_t d;
    #define R() rnd16()
    g_seed = 2468013579u;
    ram_kv_t kvs; memset(&kvs, 0, sizeof kvs);
    fd_kv_t kv = kv_of(&kvs); fd_saver_t ss;
    dev_init(&d); fd_saver_init(&ss, &kv, NULL);
    goal_t g; memset(&g, 0, sizeof g); g.id = 1; g.minutes = 3; snprintf(g.title, FD_TEXT_MAX, "G");
    schedule_t s = demo_sched(1); event_t o;
    (void)ts_set_schedule(&d.ts, &s, 0, &o);
    int sane = 1, reboots = 0;
    fd_unix_t utc = 900;

    for (int step = 0; step < 60000; step++) {
        switch (R() % 12) {
        case 0: dev_ev(&d, EVT_PRESENCE_BACK); break;
        case 1: dev_ev(&d, EVT_PRESENCE_LOST); break;
        case 2: (void)fs_select_goal(&d.fs, &g); break;
        case 3: dev_ev(&d, EVT_FOCUS_START); break;
        case 4: { event_t in = mk(EVT_TASK_SEEN, 0); (void)ts_handle_event(&d.ts, &in, &o); } break;
        case 5: { event_t in = mk(EVT_TASK_DONE, 0); (void)ts_handle_event(&d.ts, &in, &o); } break;
        case 6: if (R() % 50 == 0) { schedule_t n2 = demo_sched(ts_schedule_version(&d.ts) + 1);
                    (void)ts_set_schedule(&d.ts, &n2, 0, &o); } break;
        default: break;
        }
        uint32_t dt = 1 + R() % 20;
        utc += dt;
        for (uint32_t i = 0; i < dt; i++) (void)dev_ticks(&d, 1, EVT__COUNT, utc);
        (void)fd_saver_tick(&ss, dt, &d.sm, &d.fs, &d.ts);

        if (R() % 40 == 0) {                         /* «перезапуск» */
            uint32_t ver = ts_schedule_version(&d.ts);
            dev_init(&d); fd_saver_init(&ss, &kv, NULL);
            uint32_t r = fd_saver_restore(&ss, &d.sm, &d.fs, &d.ts);
            reboots++;
            sane &= !(r & FD_REST_BAD);
            sane &= ts_schedule_version(&d.ts) == ver || ts_schedule_version(&d.ts) <= ver;
        }
        sane &= (int)d.sm.state >= 0 && (int)d.sm.state <= 3 && (int)d.fs.state <= 5;
        sane &= d.fs.remaining_s <= d.fs.total_s;
    }
    CHECK(sane);
    CHECK(reboots > 100);
    CHECK(ss.write_errors == 0);
}

int main(void)
{
    test_codec();
    test_fuzz();
    test_restore_sitting();
    test_restore_focus();
    test_restore_tasks();
    test_policy();
    test_corrupt();
    test_random_reboots();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}

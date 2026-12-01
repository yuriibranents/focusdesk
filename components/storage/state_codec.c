#include "state_codec.h"

#include <string.h>

#define RT_MAGIC  0x54524446u    /* "FDRT" */
#define SC_MAGIC  0x43534446u    /* "FDSC" */
#define FMT_VER   1u

/* ---------------- CRC32 (IEEE 802.3, побітово) ---------------- */

uint32_t fd_crc32(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ---------------- записувач / читач із перевіркою меж ---------------- */

typedef struct { uint8_t *b; size_t cap, n; bool ok; } wr_t;
typedef struct { const uint8_t *b; size_t len, n; bool ok; } rd_t;

static void w_u8(wr_t *w, uint8_t v)
{
    if (w->n + 1 > w->cap) { w->ok = false; return; }
    w->b[w->n++] = v;
}
static void w_u16(wr_t *w, uint16_t v) { w_u8(w, v & 0xFF); w_u8(w, v >> 8); }
static void w_u32(wr_t *w, uint32_t v) { w_u16(w, v & 0xFFFF); w_u16(w, v >> 16); }
static void w_u64(wr_t *w, uint64_t v) { w_u32(w, (uint32_t)v); w_u32(w, (uint32_t)(v >> 32)); }
static void w_str(wr_t *w, const char *s)
{
    /* рівно FD_TEXT_MAX байт, останній завжди 0 */
    size_t i = 0;
    for (; i + 1 < FD_TEXT_MAX && s[i] != '\0'; i++) w_u8(w, (uint8_t)s[i]);
    for (; i < FD_TEXT_MAX; i++) w_u8(w, 0);
}

static uint8_t r_u8(rd_t *r)
{
    if (r->n + 1 > r->len) { r->ok = false; return 0; }
    return r->b[r->n++];
}
static uint16_t r_u16(rd_t *r) { uint16_t a = r_u8(r); return (uint16_t)(a | (r_u8(r) << 8)); }
static uint32_t r_u32(rd_t *r) { uint32_t a = r_u16(r); return a | ((uint32_t)r_u16(r) << 16); }
static uint64_t r_u64(rd_t *r) { uint64_t a = r_u32(r); return a | ((uint64_t)r_u32(r) << 32); }
static void r_str(rd_t *r, char *dst)
{
    if (r->n + FD_TEXT_MAX > r->len) { r->ok = false; dst[0] = '\0'; return; }
    memcpy(dst, r->b + r->n, FD_TEXT_MAX);
    r->n += FD_TEXT_MAX;
    if (dst[FD_TEXT_MAX - 1] != '\0') r->ok = false;   /* рядок без кінця */
}

/* Заголовок: магія, версія, 0, довжина вмісту (u16). Далі вміст і CRC. */
#define HDR_BYTES 8u

static size_t finish(wr_t *w)
{
    if (!w->ok) return 0;
    size_t payload = w->n - HDR_BYTES;
    w->b[6] = (uint8_t)(payload & 0xFF);
    w->b[7] = (uint8_t)(payload >> 8);
    uint32_t crc = fd_crc32(w->b, w->n);
    w_u32(w, crc);
    return w->ok ? w->n : 0;
}

static void start(wr_t *w, uint8_t *buf, size_t cap, uint32_t magic)
{
    w->b = buf; w->cap = cap; w->n = 0; w->ok = (buf != NULL);
    w_u32(w, magic);
    w_u8(w, FMT_VER);
    w_u8(w, 0);
    w_u16(w, 0);            /* довжина вмісту: допишемо в finish */
}

/* Перевірка обгортки; payload/payload_len — вміст. */
static fd_err_t check_wrapper(const uint8_t *buf, size_t len, uint32_t magic,
                              const uint8_t **payload, size_t *payload_len)
{
    if (!buf || len < HDR_BYTES + 4u) return FD_ERR_STORAGE;
    rd_t r = { buf, len, 0, true };
    if (r_u32(&r) != magic) return FD_ERR_STORAGE;
    if (r_u8(&r) != FMT_VER) return FD_ERR_STORAGE;
    (void)r_u8(&r);
    size_t plen = r_u16(&r);
    if (HDR_BYTES + plen + 4u != len) return FD_ERR_STORAGE;
    rd_t c = { buf, len, len - 4u, true };
    if (r_u32(&c) != fd_crc32(buf, len - 4u)) return FD_ERR_STORAGE;
    *payload = buf + HDR_BYTES;
    *payload_len = plen;
    return FD_OK;
}

/* ---------------- runtime ---------------- */

size_t fd_rt_encode(const fd_rt_t *rt, uint8_t *buf, size_t cap)
{
    if (!rt || !buf) return 0;
    wr_t w; start(&w, buf, cap, RT_MAGIC);
    w_u8(&w, rt->sm_state);
    w_u8(&w, rt->break_was_due ? 1 : 0);
    w_u8(&w, rt->tracking_absence ? 1 : 0);
    w_u8(&w, rt->alert_sent ? 1 : 0);
    w_u32(&w, rt->sit_s);
    w_u32(&w, rt->away_s);
    w_u8(&w, rt->fs_state);
    w_u16(&w, rt->goal.id);
    w_u16(&w, rt->goal.minutes);
    w_str(&w, rt->goal.title);
    w_u32(&w, rt->total_s);
    w_u32(&w, rt->remaining_s);
    w_u32(&w, rt->paused_s);
    return finish(&w);
}

fd_err_t fd_rt_decode(const uint8_t *buf, size_t len, fd_rt_t *out)
{
    const uint8_t *p; size_t plen;
    if (!out) return FD_ERR_INVALID_ARG;
    fd_err_t e = check_wrapper(buf, len, RT_MAGIC, &p, &plen);
    if (e != FD_OK) return e;

    rd_t r = { p, plen, 0, true };
    fd_rt_t t; memset(&t, 0, sizeof t);
    t.sm_state         = r_u8(&r);
    uint8_t a = r_u8(&r), b = r_u8(&r), c = r_u8(&r);
    t.sit_s            = r_u32(&r);
    t.away_s           = r_u32(&r);
    t.fs_state         = r_u8(&r);
    t.goal.id          = r_u16(&r);
    t.goal.minutes     = r_u16(&r);
    r_str(&r, t.goal.title);
    t.total_s          = r_u32(&r);
    t.remaining_s      = r_u32(&r);
    t.paused_s         = r_u32(&r);
    if (!r.ok || r.n != plen) return FD_ERR_STORAGE;
    if (a > 1 || b > 1 || c > 1) return FD_ERR_STORAGE;
    t.break_was_due = a; t.tracking_absence = b; t.alert_sent = c;
    if (t.sm_state > 3 || t.fs_state > 5) return FD_ERR_STORAGE;   /* sm_state_t, fs_state_t */
    if (t.remaining_s > t.total_s) return FD_ERR_STORAGE;
    *out = t;
    return FD_OK;
}

/* ---------------- розклад ---------------- */

size_t fd_sched_encode(const schedule_t *s, uint8_t *buf, size_t cap)
{
    if (!s || !buf) return 0;
    if (s->goal_count > FD_MAX_GOALS || s->task_count > FD_MAX_TASKS) return 0;
    wr_t w; start(&w, buf, cap, SC_MAGIC);
    w_u32(&w, s->schedule_version);
    w_u8(&w, s->goal_count);
    w_u8(&w, s->task_count);
    for (unsigned i = 0; i < s->goal_count; i++) {
        w_u16(&w, s->goals[i].id);
        w_u16(&w, s->goals[i].minutes);
        w_str(&w, s->goals[i].title);
    }
    for (unsigned i = 0; i < s->task_count; i++) {
        w_u16(&w, s->tasks[i].id);
        w_u64(&w, (uint64_t)s->tasks[i].time_utc);
        w_u16(&w, (uint16_t)s->tasks[i].tz_offset_min);
        w_str(&w, s->tasks[i].text);
        w_u8(&w, (uint8_t)s->tasks[i].status);
    }
    return finish(&w);
}

fd_err_t fd_sched_decode(const uint8_t *buf, size_t len, schedule_t *out)
{
    const uint8_t *p; size_t plen;
    if (!out) return FD_ERR_INVALID_ARG;
    fd_err_t e = check_wrapper(buf, len, SC_MAGIC, &p, &plen);
    if (e != FD_OK) return e;

    rd_t r = { p, plen, 0, true };
    static schedule_t t;       /* ~1,2 КБ: не на стеку; виклик лише з Logic Task */
    memset(&t, 0, sizeof t);
    t.schedule_version = r_u32(&r);
    t.goal_count = r_u8(&r);
    t.task_count = r_u8(&r);
    if (!r.ok || t.goal_count > FD_MAX_GOALS || t.task_count > FD_MAX_TASKS)
        return FD_ERR_STORAGE;
    for (unsigned i = 0; i < t.goal_count && r.ok; i++) {
        t.goals[i].id      = r_u16(&r);
        t.goals[i].minutes = r_u16(&r);
        r_str(&r, t.goals[i].title);
    }
    for (unsigned i = 0; i < t.task_count && r.ok; i++) {
        t.tasks[i].id            = r_u16(&r);
        t.tasks[i].time_utc      = (fd_unix_t)r_u64(&r);
        t.tasks[i].tz_offset_min = (int16_t)r_u16(&r);
        r_str(&r, t.tasks[i].text);
        uint8_t st = r_u8(&r);
        if (st > (uint8_t)TASK_DONE) r.ok = false;
        t.tasks[i].status = (task_status_t)st;
    }
    if (!r.ok || r.n != plen) return FD_ERR_STORAGE;
    *out = t;
    return FD_OK;
}

/* Host-тести event_generator (без ESP-IDF). */
#include "event_generator.h"
#include <stdio.h>
#include <string.h>

static int checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int drain(evg_t *g, uint32_t now, evg_step_t *buf, int max)
{
    int n = 0;
    while (n < max && evg_poll(g, now, &buf[n])) n++;
    return n;
}

int main(void)
{
    static const evg_step_t steps[] = {
        {3, EVG_BACK, 0}, {3, EVG_SELECT, 7}, {10, EVG_LOST, 0}, {10, EVG_SEEN, 5}, {25, EVG_DONE, 0},
    };
    evg_t g; evg_step_t o[8];

    /* без повтору: кроки віддаються за часом і по порядку */
    CHECK(evg_init(&g, steps, 5, 0));
    CHECK(!evg_finished(&g));
    CHECK(drain(&g, 0, o, 8) == 0);
    CHECK(drain(&g, 2, o, 8) == 0);
    CHECK(drain(&g, 3, o, 8) == 2);
    CHECK(o[0].action == EVG_BACK && o[1].action == EVG_SELECT && o[1].arg == 7 && o[0].t_s == 3);
    CHECK(drain(&g, 9, o, 8) == 0);
    CHECK(drain(&g, 10, o, 8) == 2 && o[0].action == EVG_LOST && o[1].action == EVG_SEEN && o[1].arg == 5);
    CHECK(!evg_finished(&g));
    CHECK(drain(&g, 1000000, o, 8) == 1 && o[0].action == EVG_DONE && o[0].t_s == 25);
    CHECK(evg_finished(&g));
    CHECK(drain(&g, 2000000, o, 8) == 0);

    /* великий стрибок часу віддає все накопичене по порядку */
    evg_reset(&g);
    CHECK(!evg_finished(&g));
    CHECK(drain(&g, 100, o, 8) == 5);
    CHECK(o[0].t_s == 3 && o[4].t_s == 25);

    /* повтор по колу */
    static const evg_step_t loop[] = { {3, EVG_BACK, 0}, {23, EVG_LOST, 0} };
    CHECK(evg_init(&g, loop, 2, 40));
    int backs = 0, losts = 0; uint32_t last_t = 0; bool ordered = true;
    for (uint32_t now = 0; now < 400; now++) {
        evg_step_t s;
        while (evg_poll(&g, now, &s)) {
            if (s.action == EVG_BACK) backs++; else losts++;
            if (s.t_s < last_t || s.t_s > now) ordered = false;
            last_t = s.t_s;
        }
    }
    CHECK(backs == 10 && losts == 10);          /* 400 с / 40 с */
    CHECK(ordered && !evg_finished(&g));
    evg_reset(&g);
    CHECK(drain(&g, 3, o, 8) == 1 && o[0].t_s == 3);
    CHECK(drain(&g, 63, o, 8) == 3);            /* 23, 43, 63 */
    CHECK(o[0].t_s == 23 && o[1].t_s == 43 && o[2].t_s == 63);

    /* некоректні сценарії */
    static const evg_step_t unordered[] = { {5, EVG_BACK, 0}, {4, EVG_LOST, 0} };
    CHECK(!evg_init(&g, unordered, 2, 0));
    CHECK(!evg_init(&g, loop, 2, 20));          /* крок 23 за межею періоду 20 */
    static const evg_step_t badact[] = { {1, (evg_action_t)99, 0} };
    CHECK(!evg_init(&g, badact, 1, 0));
    CHECK(!evg_init(NULL, loop, 2, 0));
    CHECK(!evg_init(&g, NULL, 2, 0));
    CHECK(evg_init(&g, NULL, 0, 0));            /* порожній сценарій дозволений */
    CHECK(!evg_poll(&g, 100, &o[0]));
    CHECK(evg_finished(&g));
    CHECK(!evg_poll(NULL, 1, &o[0]) && !evg_poll(&g, 1, NULL));
    evg_reset(NULL);
    CHECK(!evg_finished(NULL));

    /* перетворення на події */
    event_t ev;
    evg_step_t s = { 0, EVG_BACK, 0 };
    CHECK(evg_to_event(&s, 5000000, &ev) && ev.type == EVT_PRESENCE_BACK && ev.ts_us == 5000000);
    s.action = EVG_LOST;  CHECK(evg_to_event(&s, 0, &ev) && ev.type == EVT_PRESENCE_LOST);
    s.action = EVG_START; CHECK(evg_to_event(&s, 0, &ev) && ev.type == EVT_FOCUS_START);
    s.action = EVG_SEEN; s.arg = 9; CHECK(evg_to_event(&s, 0, &ev) && ev.type == EVT_TASK_SEEN && ev.id == 9);
    s.action = EVG_DONE; s.arg = 0; CHECK(evg_to_event(&s, 0, &ev) && ev.type == EVT_TASK_DONE && ev.id == 0);
    s.action = EVG_SELECT;   CHECK(!evg_to_event(&s, 0, &ev));
    s.action = EVG_CANCEL;   CHECK(!evg_to_event(&s, 0, &ev));
    s.action = EVG_SCHEDULE; CHECK(!evg_to_event(&s, 0, &ev));
    CHECK(!evg_to_event(NULL, 0, &ev) && !evg_to_event(&s, 0, NULL));

    for (int a = 0; a < EVG__COUNT; a++)
        CHECK(strcmp(evg_action_name((evg_action_t)a), "?") != 0);
    CHECK(strcmp(evg_action_name(EVG__COUNT), "?") == 0);

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}

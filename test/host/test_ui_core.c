/* Тести screens + ui_core (C2, C5). Без заліза: текстовий бекенд у буфер. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_core.h"

static int g_checks, g_fail;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static char g_buf[8192];
static void sink(void *ctx, const char *line)
{
    (void)ctx;
    size_t n = strlen(g_buf);
    snprintf(g_buf + n, sizeof g_buf - n, "%s\n", line);
}

static ui_hw_t g_hw;
static ui_hw_log_t g_log;
static ui_ctrl_t u;

static void setup(void)
{
    g_buf[0] = '\0';
    ui_hw_log_init(&g_hw, &g_log, sink, NULL);
    ui_ctrl_init(&u, &g_hw);
}

static bool has(const char *s) { return strstr(g_buf, s) != NULL; }

/* Кожен рядок кадру між '|' має рівно DISP_COLS символів. */
static bool frame_widths_ok(void)
{
    bool ok = true;
    int rows = 0;
    for (char *p = g_buf; *p; ) {
        char *e = strchr(p, '\n');
        if (!e) break;
        if (*p == '|') {
            char line[256];
            size_t len = (size_t)(e - p);
            if (len >= sizeof line) len = sizeof line - 1;
            memcpy(line, p, len); line[len] = '\0';
            char *close = strchr(line + 1, '|');
            if (!close) { ok = false; }
            else {
                *close = '\0';
                if (disp_utf8_len(line + 1) != DISP_COLS) ok = false;
                rows++;
            }
        }
        p = e + 1;
    }
    return ok && rows > 0 && rows % DISP_ROWS == 0;
}

static ui_cmd_t mk(ui_screen_t s, const char *text, int32_t value)
{
    ui_cmd_t c; memset(&c, 0, sizeof c);
    c.screen = s; c.value = value;
    strncpy(c.text, text, FD_TEXT_MAX - 1);
    return c;
}

static void test_utf8(void)
{
    char o[64];
    CHECK(disp_utf8_len("") == 0);
    CHECK(disp_utf8_len("abc") == 3);
    CHECK(disp_utf8_len("Повернись!") == 10);
    CHECK(disp_utf8_fit(o, sizeof o, "Повернись!", 4) == 4);
    CHECK(strcmp(o, "Пове") == 0);
    CHECK(disp_utf8_fit(o, sizeof o, "abc", 10) == 3 && strcmp(o, "abc") == 0);
    /* буфер замалий: символ не ріжеться навпіл */
    char small[6];
    disp_utf8_fit(small, sizeof small, "ПриВіт", 6);
    CHECK(strcmp(small, "Пр") == 0);
    CHECK(disp_utf8_fit(NULL, 0, "x", 1) == 0);
    CHECK(disp_utf8_fit(o, sizeof o, NULL, 3) == 0 && o[0] == '\0');
}

static void test_screens(void)
{
    goal_t goals[2] = { {1, "Курсова", 25}, {2, "Лекція з фізики", 50} };
    ui_cmd_t c;

    /* екран таймера до старту: назва цілі й тривалість у хвилинах */
    setup();
    ui_ctrl_set_goals(&u, goals, 2);
    CHECK(ui_ctrl_render(&u));
    CHECK(has("Курсова") && has("25:00") && has("25 хв") && has("OK: цілі") && has("КН: старт"));
    CHECK(frame_widths_ok());

    /* підтверджена ціль: друга */
    setup();
    ui_ctrl_set_goals(&u, goals, 2);
    u.chosen = 1;
    ui_ctrl_render(&u);
    CHECK(has("Лекція з фізики") && has("50:00") && has("50 хв") && !has("Курсова"));
    CHECK(frame_widths_ok());

    setup();
    ui_ctrl_tick(&u, 1, -1);
    ui_ctrl_render(&u);
    CHECK(has("FocusDesk") && has("--:--") && has("Цілей немає"));
    CHECK(frame_widths_ok());

    setup();
    c = mk(SCREEN_FOCUS, "Курсова", 754); c.ring_mode = RING_PROGRESS; c.ring_value = 50;
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(has("12:34") && has("Курсова") && has("[########........]") && has("Фокус"));
    CHECK(frame_widths_ok());

    setup();
    c = mk(SCREEN_FOCUS, "Курсова", 0); c.ring_value = 100; c.ring_mode = RING_PULSE;
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(has("Готово!") && has("Сесію завершено") && has("[################]"));
    CHECK(frame_widths_ok());

    setup();
    c = mk(SCREEN_FOCUS_PAUSED, "Курсова", 61);
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(has("01:01") && has("Пауза"));
    CHECK(frame_widths_ok());

    setup();
    c = mk(SCREEN_BREAK, "Час на перерву", 0);
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(has("Час на перерву") && has("[inv]") && has("розімнись"));
    CHECK(frame_widths_ok());

    setup();
    c = mk(SCREEN_TASK, "Здати звіт", 1);
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(has("Задача") && !has("ще") && has("Здати звіт") && has("OK-бачу"));
    CHECK(frame_widths_ok());

    setup();
    c = mk(SCREEN_TASK, "Здати звіт", 3);
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(has("Задача (ще 2)"));

    setup();
    c = mk(SCREEN_ERROR, "Радар мовчить", 0);
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(has("Помилка") && has("Радар мовчить"));
    CHECK(frame_widths_ok());

    setup();
    c = mk(SCREEN_ABSENCE_ALERT, "Повернись!", 0);
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(has("Повернись!") && has("до роботи"));
    CHECK(frame_widths_ok());

    /* довгий текст обрізається до ширини екрана */
    setup();
    c = mk(SCREEN_TASK, "Дуже довга назва задачі яка не влізе", 1);
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(frame_widths_ok());

    /* невідомий екран: не падає, малює IDLE */
    setup();
    c = mk((ui_screen_t)99, "", 0);
    ui_ctrl_command(&u, &c); ui_ctrl_render(&u);
    CHECK(has("FocusDesk"));
}

static void test_input(void)
{
    goal_t goals[3] = { {7, "Курсова", 25}, {8, "Лекція", 50}, {9, "Лабка", 90} };
    event_t ev;
    ui_cmd_t c;

    /* таймер без цілей: кнопки нічого не роблять */
    setup();
    CHECK(!ui_ctrl_input(&u, UI_IN_SELECT, &ev));
    CHECK(!ui_ctrl_input(&u, UI_IN_ACTION, &ev));
    CHECK(ui_ctrl_screen(&u) == SCREEN_IDLE);

    /* таймер: обертання й довге нічого не роблять, енкодер відкриває список */
    setup();
    ui_ctrl_set_goals(&u, goals, 3);
    CHECK(u.chosen == 0);
    CHECK(!ui_ctrl_input(&u, UI_IN_NEXT, &ev) && ui_ctrl_screen(&u) == SCREEN_IDLE);
    CHECK(!ui_ctrl_input(&u, UI_IN_LONG, &ev) && ui_ctrl_screen(&u) == SCREEN_IDLE);
    CHECK(!ui_ctrl_input(&u, UI_IN_SELECT, &ev));
    CHECK(ui_ctrl_screen(&u) == SCREEN_GOAL_LIST && u.selected == 0);

    /* у списку: обертання рухає вибір по колу, окрема кнопка й довге ігноруються */
    CHECK(!ui_ctrl_input(&u, UI_IN_NEXT, &ev) && u.selected == 1);
    CHECK(!ui_ctrl_input(&u, UI_IN_NEXT, &ev) && u.selected == 2);
    CHECK(!ui_ctrl_input(&u, UI_IN_NEXT, &ev) && u.selected == 0);      /* по колу */
    CHECK(!ui_ctrl_input(&u, UI_IN_ACTION, &ev) && ui_ctrl_screen(&u) == SCREEN_GOAL_LIST);
    CHECK(!ui_ctrl_input(&u, UI_IN_LONG, &ev) && ui_ctrl_screen(&u) == SCREEN_GOAL_LIST);

    /* підтвердження: назад на таймер, події немає (автозапуску нема), ціль змінилась */
    ui_ctrl_input(&u, UI_IN_NEXT, &ev);
    CHECK(!ui_ctrl_input(&u, UI_IN_SELECT, &ev));
    CHECK(ui_ctrl_screen(&u) == SCREEN_IDLE && u.chosen == 1);
    g_buf[0] = '\0';
    ui_ctrl_render(&u);
    CHECK(has("Лекція") && has("50:00") && has("50 хв"));

    /* окрема кнопка на таймері: старт підтвердженої цілі */
    CHECK(ui_ctrl_input(&u, UI_IN_ACTION, &ev));
    CHECK(ev.type == EVT_FOCUS_START && ev.id == 8 && ev.value == 50);
    CHECK(strcmp(ev.text, "Лекція") == 0);
    CHECK(!ui_ctrl_input(&u, UI_IN_ACTION, NULL));

    /* повторне відкриття списку починається з підтвердженої цілі */
    ui_ctrl_input(&u, UI_IN_SELECT, &ev);
    CHECK(u.selected == 1);

    /* таймаут списку: без підтвердження ціль не змінюється */
    ui_ctrl_input(&u, UI_IN_NEXT, &ev);
    CHECK(u.selected == 2);
    ui_ctrl_tick(&u, UI_LIST_TIMEOUT_S - 1, 0);
    CHECK(ui_ctrl_screen(&u) == SCREEN_GOAL_LIST);
    ui_ctrl_tick(&u, 1, 0);
    CHECK(ui_ctrl_screen(&u) == SCREEN_IDLE && u.chosen == 1 && u.selected == 1);

    /* натискання скидає таймер списку */
    ui_ctrl_input(&u, UI_IN_SELECT, &ev);
    ui_ctrl_tick(&u, 10, 0);
    ui_ctrl_input(&u, UI_IN_NEXT, &ev);
    ui_ctrl_tick(&u, 10, 0);
    CHECK(ui_ctrl_screen(&u) == SCREEN_GOAL_LIST);

    /* команда арбітра не-IDLE закриває список без зміни вибору */
    c = mk(SCREEN_BREAK, "Час на перерву", 0);
    ui_ctrl_command(&u, &c);
    CHECK(ui_ctrl_screen(&u) == SCREEN_BREAK && u.selected == u.chosen);
    CHECK(!ui_ctrl_input(&u, UI_IN_SELECT, &ev));                        /* BREAK: кнопки не діють */
    CHECK(!ui_ctrl_input(&u, UI_IN_ACTION, &ev));
    CHECK(!ui_ctrl_input(&u, UI_IN_LONG, &ev));

    /* IDLE-команда від арбітра не закриває відкритий список */
    c = mk(SCREEN_IDLE, "", 0);
    ui_ctrl_command(&u, &c);
    ui_ctrl_input(&u, UI_IN_SELECT, &ev);
    CHECK(ui_ctrl_screen(&u) == SCREEN_GOAL_LIST);
    ui_ctrl_command(&u, &c);
    CHECK(ui_ctrl_screen(&u) == SCREEN_GOAL_LIST);

    /* FOCUS і пауза: окрема кнопка = пауза/далі (id 0), решта ігнорується */
    ui_screen_t run[] = { SCREEN_FOCUS, SCREEN_FOCUS_PAUSED };
    for (size_t i = 0; i < sizeof run / sizeof run[0]; i++) {
        c = mk(run[i], "x", 5);
        ui_ctrl_command(&u, &c);
        CHECK(ui_ctrl_input(&u, UI_IN_ACTION, &ev));
        CHECK(ev.type == EVT_FOCUS_START && ev.id == 0);
        CHECK(!ui_ctrl_input(&u, UI_IN_ACTION, NULL));
        CHECK(!ui_ctrl_input(&u, UI_IN_SELECT, &ev));
        CHECK(!ui_ctrl_input(&u, UI_IN_LONG, &ev));
        CHECK(!ui_ctrl_input(&u, UI_IN_NEXT, &ev));
    }

    /* TASK: коротке = «бачу», утримання = «виконано». */
    c = mk(SCREEN_TASK, "Здати звіт", 1);
    c.task_id = 42;
    ui_ctrl_command(&u, &c);

    CHECK(ui_ctrl_input(&u, UI_IN_SELECT, &ev)
          && ev.type == EVT_TASK_SEEN && ev.id == 42);

    CHECK(ui_ctrl_input(&u, UI_IN_ACTION, &ev)
          && ev.type == EVT_TASK_SEEN && ev.id == 42);

    CHECK(ui_ctrl_input(&u, UI_IN_LONG, &ev)
          && ev.type == EVT_TASK_DONE && ev.id == 42);

    CHECK(!ui_ctrl_input(&u, UI_IN_NEXT, &ev));
    CHECK(!ui_ctrl_input(&u, UI_IN_NONE, &ev));
    CHECK(!ui_ctrl_input(&u, UI_IN_SELECT, NULL));

    /* Без коректного ID події задачі не створюються. */
    c.task_id = 0;
    ui_ctrl_command(&u, &c);

    CHECK(!ui_ctrl_input(&u, UI_IN_SELECT, &ev));
    CHECK(!ui_ctrl_input(&u, UI_IN_ACTION, &ev));
    CHECK(!ui_ctrl_input(&u, UI_IN_LONG, &ev));

    /* ABSENCE/ERROR: кнопки ігноруються */
    ui_screen_t ignored[] = { SCREEN_ABSENCE_ALERT, SCREEN_ERROR };
    for (size_t i = 0; i < sizeof ignored / sizeof ignored[0]; i++) {
        c = mk(ignored[i], "x", 5);
        ui_ctrl_command(&u, &c);
        CHECK(!ui_ctrl_input(&u, UI_IN_SELECT, &ev));
        CHECK(!ui_ctrl_input(&u, UI_IN_ACTION, &ev));
        CHECK(!ui_ctrl_input(&u, UI_IN_LONG, &ev));
        CHECK(!ui_ctrl_input(&u, UI_IN_NEXT, &ev));
    }
}

/* Оновлення розкладу не збиває підтверджену ціль (за id). */
static void test_chosen_survives_schedule(void)
{
    goal_t a[3] = { {7, "A", 25}, {8, "B", 50}, {9, "C", 90} };
    goal_t b[3] = { {9, "C", 90}, {8, "B", 50}, {10, "D", 5} };
    goal_t c2[1] = { {10, "D", 5} };
    event_t ev;
    setup();
    ui_ctrl_set_goals(&u, a, 3);
    ui_ctrl_input(&u, UI_IN_SELECT, &ev);
    ui_ctrl_input(&u, UI_IN_NEXT, &ev);
    ui_ctrl_input(&u, UI_IN_SELECT, &ev);                /* підтверджено B */
    CHECK(u.goals[u.chosen].id == 8);
    ui_ctrl_set_goals(&u, b, 3);                         /* порядок змінився */
    CHECK(u.goals[u.chosen].id == 8 && u.selected == u.chosen);
    ui_ctrl_set_goals(&u, c2, 1);                        /* підтверджена ціль зникла */
    CHECK(u.chosen == 0 && u.goals[u.chosen].id == 10);
}

static void test_goal_window(void)
{
    goal_t goals[FD_MAX_GOALS];
    event_t ev;
    for (int i = 0; i < FD_MAX_GOALS; i++) {
        goals[i].id = (uint16_t)(10 + i);
        snprintf(goals[i].title, sizeof goals[i].title, "Ціль%d", i);
        goals[i].minutes = (uint16_t)(5 * (i + 1));
    }
    setup();
    ui_ctrl_set_goals(&u, goals, FD_MAX_GOALS);
    ui_ctrl_input(&u, UI_IN_SELECT, &ev);               /* відкрити */
    for (int i = 0; i < 5; i++) ui_ctrl_input(&u, UI_IN_NEXT, &ev);
    CHECK(u.selected == 5);
    g_buf[0] = '\0';
    ui_ctrl_render(&u);
    /* вікно з трьох: цілі 3,4,5; вибрана остання */
    CHECK(has(" Ціль3") && has(" Ціль4") && has(">Ціль5") && !has("Ціль0"));
    CHECK(frame_widths_ok());

    /* оновлення розкладу: виділення за межами скидається, список закривається при 0 */
    ui_ctrl_set_goals(&u, goals, 2);
    CHECK(u.selected == 0);
    ui_ctrl_set_goals(&u, goals, 0);
    CHECK(!u.list_open && ui_ctrl_screen(&u) == SCREEN_IDLE);
    ui_ctrl_set_goals(&u, NULL, 5);
    CHECK(u.goal_count == 0);
    ui_ctrl_set_goals(&u, goals, 200);
    CHECK(u.goal_count == FD_MAX_GOALS);
}

static void test_ring_sound(void)
{
    ui_cmd_t c;
    setup();
    c = mk(SCREEN_FOCUS, "Курсова", 600);
    c.ring_mode = RING_PROGRESS; c.r = 0; c.g = 200; c.b = 80; c.ring_value = 3;
    ui_ctrl_command(&u, &c);
    CHECK(has("ring: PROGRESS rgb=0,200,80 value=3"));

    /* майже та сама команда (прогрес 3 -> 4): кільце не спамить */
    g_buf[0] = '\0';
    c.ring_value = 4;
    ui_ctrl_command(&u, &c);
    CHECK(!has("ring:"));
    c.ring_value = 12;                                  /* інша десятка: друкуємо */
    ui_ctrl_command(&u, &c);
    CHECK(has("ring: PROGRESS rgb=0,200,80 value=12"));

    /* звук: лише коли не NONE, і при кожній команді з ним */
    g_buf[0] = '\0';
    c.sound = SOUND_BEEP_DONE;
    ui_ctrl_command(&u, &c);
    CHECK(has("sound: BEEP_DONE"));
    g_buf[0] = '\0';
    c.sound = SOUND_NONE;
    ui_ctrl_command(&u, &c);
    CHECK(!has("sound:"));

    /* render без змін нічого не друкує */
    ui_ctrl_render(&u);
    g_buf[0] = '\0';
    CHECK(!ui_ctrl_render(&u) && g_buf[0] == '\0');

    /* hw без кільця/звуку й NULL-hw не падають */
    ui_hw_t bare = g_hw; bare.ring = NULL; bare.sound = NULL;
    ui_ctrl_t u2; ui_ctrl_init(&u2, &bare);
    c.sound = SOUND_BEEP_ALERT;
    ui_ctrl_command(&u2, &c);
    CHECK(ui_ctrl_render(&u2));
    ui_ctrl_t u3; ui_ctrl_init(&u3, NULL);
    ui_ctrl_command(&u3, &c);
    CHECK(!ui_ctrl_render(&u3));
    ui_ctrl_command(&u3, NULL);
    screen_render(NULL, &c, NULL);
    screen_render(&g_hw.display, NULL, NULL);

    CHECK(strcmp(ui_ring_name(RING_BLINK_FAST), "BLINK_FAST") == 0);
    CHECK(strcmp(ui_ring_name((ring_mode_t)99), "?") == 0);
    CHECK(strcmp(ui_sound_name(SOUND_BEEP_SLOW), "BEEP_SLOW") == 0);
}

static void test_clock_redraw(void)
{
    setup();
    ui_ctrl_tick(&u, 1, 100);
    CHECK(ui_ctrl_render(&u));
    ui_ctrl_tick(&u, 1, 100);
    CHECK(!ui_ctrl_render(&u));             /* та сама хвилина: без перемальовування */
    ui_ctrl_tick(&u, 1, 101);
    CHECK(ui_ctrl_render(&u));
}

int main(void)
{
    test_utf8();
    test_screens();
    test_input();
    test_chosen_survives_schedule();
    test_goal_window();
    test_ring_sound();
    test_clock_redraw();
    printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
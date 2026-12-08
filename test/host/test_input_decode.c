/* Тести декодерів вводу: енкодер, кнопка, мелодії зумера. */
#include <stdio.h>
#include <string.h>
#include "input_decode.h"
#include "buzzer.h"

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int run_enc(enc_dec_t *d, const int *seq, int n)
{
    int sum = 0;
    for (int i = 0; i < n; i++) sum += enc_dec_step(d, (seq[i] >> 1) & 1, seq[i] & 1);
    return sum;
}

static void test_encoder(void)
{
    enc_dec_t d;
    enc_dec_init(&d, 1, 1);
    const int cw[]  = {1, 0, 2, 3};          /* 11->01->00->10->11 */
    const int ccw[] = {2, 0, 1, 3};
    CHECK(run_enc(&d, cw, 4) == +1);
    CHECK(run_enc(&d, cw, 4) == +1);
    CHECK(run_enc(&d, ccw, 4) == -1);
    /* три кліки за годинниковою = +3 */
    int s = 0;
    for (int i = 0; i < 3; i++) s += run_enc(&d, cw, 4);
    CHECK(s == 3);
    /* брязкіт: туди-сюди без повного кліка не рахується */
    const int bounce[] = {1, 3, 1, 3};
    CHECK(run_enc(&d, bounce, 4) == 0);
    /* повторення того ж стану нічого не дає */
    CHECK(enc_dec_step(&d, 1, 1) == 0);
    /* пропущений перехід (подвійна зміна біт) не дає хибного кліку */
    const int skip[] = {0, 3};
    CHECK(run_enc(&d, skip, 2) == 0);
}

static void test_button_short(void)
{
    btn_dec_t b;
    btn_dec_init(&b, INPUT_CODE_SELECT);
    uint32_t t = 1000;
    CHECK(btn_dec_step(&b, false, t) == 0);
    /* натискання з брязкотом: 1,0,1 за 10 мс -> усталюється лише після 30 мс */
    CHECK(btn_dec_step(&b, true, t += 1) == 0);
    CHECK(btn_dec_step(&b, false, t += 3) == 0);
    CHECK(btn_dec_step(&b, true, t += 3) == 0);
    for (int i = 0; i < 40; i++) CHECK(btn_dec_step(&b, true, t += 1) == 0);
    /* відпускання через ~100 мс -> SELECT один раз */
    int got = 0;
    for (int i = 0; i < 60; i++) {
        uint8_t c = btn_dec_step(&b, false, t += 1);
        if (c) { CHECK(c == INPUT_CODE_SELECT); got++; }
    }
    CHECK(got == 1);
}

static void test_button_long(void)
{
    btn_dec_t b;
    btn_dec_init(&b, INPUT_CODE_SELECT);
    uint32_t t = 5000;
    int longs = 0, shorts = 0;
    for (int i = 0; i < 1500; i++) {           /* тримаємо 1.5 с */
        uint8_t c = btn_dec_step(&b, true, t += 1);
        if (c == INPUT_CODE_LONG) longs++;
        if (c == INPUT_CODE_SELECT) shorts++;
    }
    CHECK(longs == 1);
    for (int i = 0; i < 100; i++) {            /* відпускання не дає ще й SELECT */
        uint8_t c = btn_dec_step(&b, false, t += 1);
        if (c == INPUT_CODE_SELECT) shorts++;
        if (c == INPUT_CODE_LONG) longs++;
    }
    CHECK(longs == 1);
    CHECK(shorts == 0);
    /* після цього нове коротке натискання знову працює */
    for (int i = 0; i < 100; i++) (void)btn_dec_step(&b, true, t += 1);
    int got = 0;
    for (int i = 0; i < 100; i++) if (btn_dec_step(&b, false, t += 1) == INPUT_CODE_SELECT) got++;
    CHECK(got == 1);
}

static void test_long_threshold(void)
{
    /* утримання менше 1.3 с: це коротке натискання, а не «Виконано» */
    btn_dec_t b;
    btn_dec_init(&b, INPUT_CODE_ACTION);
    uint32_t t = 100;
    int longs = 0, got = 0;
    for (int i = 0; i < 1250; i++)
        if (btn_dec_step(&b, true, t += 1) == INPUT_CODE_LONG) longs++;
    for (int i = 0; i < 100; i++)
        if (btn_dec_step(&b, false, t += 1) == INPUT_CODE_ACTION) got++;
    CHECK(longs == 0 && got == 1);

    /* довге вмикається не раніше ~1.3 с і не пізніше ~1.5 с від натискання */
    btn_dec_init(&b, INPUT_CODE_SELECT);
    t = 100;
    uint32_t pressed_at = 0, long_at = 0;
    for (int i = 0; i < 2000; i++) {
        uint8_t c = btn_dec_step(&b, true, t += 1);
        if (i == 0) pressed_at = t;
        if (c == INPUT_CODE_LONG && !long_at) long_at = t;
    }
    CHECK(long_at - pressed_at >= 1300 && long_at - pressed_at <= 1500);
    CHECK(INPUT_CODE_ACTION == 4 && INPUT_CODE_LONG == 3);
}

static void test_patterns(void)
{
    const buzzer_step_t *p;
    CHECK(buzzer_pattern(SOUND_NONE, &p) == 0);
    sound_t all[] = { SOUND_BEEP_SHORT, SOUND_BEEP_ALERT, SOUND_BEEP_DONE, SOUND_BEEP_FAST, SOUND_BEEP_SLOW };
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) {
        int n = buzzer_pattern(all[i], &p);
        CHECK(n > 0 && p != NULL);
        unsigned total = 0;
        for (int k = 0; k < n; k++) {
            CHECK(p[k].ms > 0);
            CHECK(p[k].freq_hz == 0 || (p[k].freq_hz >= 500 && p[k].freq_hz <= 5000));
            total += p[k].ms;
        }
        CHECK(total <= 1000);                  /* жодна мелодія не довша за секунду */
    }
}

int main(void)
{
    test_encoder();
    test_button_short();
    test_button_long();
    test_long_threshold();
    test_patterns();
    if (g_fail) { printf("FAILED %d/%d\n", g_fail, g_n); return 1; }
    printf("OK: %d checks\n", g_n);
    return 0;
}

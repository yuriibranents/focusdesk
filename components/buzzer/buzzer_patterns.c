#include "buzzer.h"

static const buzzer_step_t P_SHORT[] = { {2000, 80} };
static const buzzer_step_t P_ALERT[] = { {2500, 150}, {0, 100}, {2500, 150}, {0, 100}, {2500, 150} };
static const buzzer_step_t P_DONE[]  = { {1500, 120}, {0, 40}, {2000, 120}, {0, 40}, {2500, 250} };
static const buzzer_step_t P_FAST[]  = { {2200, 60}, {0, 60}, {2200, 60} };
static const buzzer_step_t P_SLOW[]  = { {1000, 300} };

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

int buzzer_pattern(sound_t s, const buzzer_step_t **out)
{
    switch (s) {
    case SOUND_BEEP_SHORT: *out = P_SHORT; return N(P_SHORT);
    case SOUND_BEEP_ALERT: *out = P_ALERT; return N(P_ALERT);
    case SOUND_BEEP_DONE:  *out = P_DONE;  return N(P_DONE);
    case SOUND_BEEP_FAST:  *out = P_FAST;  return N(P_FAST);
    case SOUND_BEEP_SLOW:  *out = P_SLOW;  return N(P_SLOW);
    default: *out = 0; return 0;
    }
}

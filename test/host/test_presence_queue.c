
#include <stdio.h>
#include "event_bus.h"
#include "presence_filter.h"

int main(void)
{
    presence_filter_t pf;
    config_t cfg = fd_config_default();

    cfg.presence_back_debounce_s = 10;

    pf_init(&pf, &cfg, 3000, 0);

    if (event_bus_init() != FD_OK) {
        printf("FAIL: event bus init\n");
        return 1;
    }

    /* Заповнюємо чергу. */
    for (int i = 0; i < FD_Q_EVENTS_LEN; i++) {
        event_t e = {
            .type = EVT_TICK,
            .value = i
        };

        if (event_bus_post(&e, 0) != FD_OK) {
            printf("FAIL: queue fill\n");
            return 1;
        }
    }

    printf("Queue filled: %d/%d\n",
           FD_Q_EVENTS_LEN, FD_Q_EVENTS_LEN);

    /* Імітуємо повернення користувача. */
    event_t ev = {0};
    bool generated = false;

    for (uint32_t t = 100; t <= 10100; t += 100) {
        if (pf_sample(&pf, true, t, &ev)) {
            generated = true;
            break;
        }
    }

    if (!generated || ev.type != EVT_PRESENCE_BACK) {
        printf("FAIL: BACK not generated\n");
        return 1;
    }

    printf("PRESENCE_BACK generated\n");

    /* Поточна поведінка відправника. */
    fd_err_t result = event_bus_post(&ev, 0);

    if (result != FD_ERR_QUEUE_FULL) {
        printf("FAIL: expected full queue\n");
        return 1;
    }

    printf("PRESENCE_BACK rejected: queue full\n");

    /* Logic Task звільняє чергу. */
    event_t received;

    while (event_bus_receive(&received, 0) == FD_OK) {
    }

    printf("Queue drained\n");

    /* Користувач залишається присутнім. */
    for (uint32_t t = 10200; t <= 20100; t += 100) {
        if (pf_sample(&pf, true, t, &ev)) {
            (void)event_bus_post(&ev, 0);
        }
    }

    bool back_received = false;

    while (event_bus_receive(&received, 0) == FD_OK) {
        if (received.type == EVT_PRESENCE_BACK) {
            back_received = true;
        }
    }

    printf("Filter presence: %s\n",
           pf_present(&pf) ? "true" : "false");

    printf("BACK received: %s\n",
           back_received ? "yes" : "no");

    event_bus_deinit();

    if (!back_received) {
        printf("FAIL: PRESENCE_BACK permanently lost\n");
        return 1;
    }

    printf("PASS: PRESENCE_BACK delivered\n");
    return 0;
}

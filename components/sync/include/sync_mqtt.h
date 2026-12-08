#ifndef SYNC_MQTT_H
#define SYNC_MQTT_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "focusdesk_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SYNC_MQTT_SCHEDULE_QUEUE_LEN 2
#define SYNC_MQTT_ACK_QUEUE_LEN 8
#define SYNC_MQTT_EVENT_QUEUE_LEN 32

/* Initialize MQTT client and queues. */
esp_err_t sync_mqtt_init(void);

/* Process MQTT synchronization in Sync Task. */
void sync_mqtt_poll(void);

/* Check MQTT connection state. */
bool sync_mqtt_is_connected(void);

/* Receive a validated schedule in Logic Task. */
bool sync_mqtt_receive_schedule(
    schedule_t *out
);

/* Queue acknowledgment after schedule application. */
fd_err_t sync_mqtt_queue_ack(
    uint32_t version
);

/* Queue an outgoing event without blocking Logic Task. */
fd_err_t sync_mqtt_queue_event(
    const event_t *event,
    fd_unix_t utc,
    uint32_t paused_s
);

/* Update the current applied schedule version. */
void sync_mqtt_set_schedule_version(
    uint32_t version
);

#ifdef __cplusplus
}
#endif

#endif /* SYNC_MQTT_H */